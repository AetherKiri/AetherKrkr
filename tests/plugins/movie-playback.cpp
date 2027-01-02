#include <catch2/catch_test_macros.hpp>

#include "tjsCommHead.h"
#include "combase.h"
#include "StorageImpl.h"
#include "UtilStreams.h"
#include "movie/ffmpeg/VideoPlayer.h"
#include "movie/ffmpeg/AudioDevice.h"

#include <atomic>
#include <chrono>
#include <string>
#include <thread>

namespace {
using namespace std::chrono_literals;

class QueuedRenderer : public KRMovie::CBaseRenderer {
public:
    int WaitForBuffer(volatile std::atomic_bool &, int) override { return 1; }
    int AddVideoPicture(KRMovie::DVDVideoPicture &, int) override {
        ++pending;
        ++decoded;
        return 1;
    }
    int GetPendingPictures() override { return pending.load(); }
    void Flush() override { pending = 0; }

    std::atomic<int> pending{0}, decoded{0};
};

template <class Predicate>
bool WaitUntil(Predicate done) {
    const auto deadline = std::chrono::steady_clock::now() + 3s;
    while(!done() && std::chrono::steady_clock::now() < deadline)
        std::this_thread::sleep_for(2ms);
    return done();
}
} // namespace

TEST_CASE("Movie gain survives a missing or recreated output stream", "[movie][volume]") {
    KRMovie::CDVDAudio audio(nullptr);
    CHECK(audio.GetVolume() == 1.0f);
    audio.SetVolume(0.25f);
    CHECK(audio.GetVolume() == 0.25f);
    audio.Destroy();
    CHECK(audio.GetVolume() == 0.25f);
    audio.SetVolume(0.0f);
    CHECK(audio.GetVolume() == 0.0f);
}

TEST_CASE("Movie EOF waits for presentation on every pass", "[movie][playback]") {
    // The entire stream fits in the demux queue. Hold the pictures past
    // their timestamps to simulate a game whose update tick was delayed.
    constexpr int frames = 12;
    std::string clip = "YUV4MPEG2 W16 H16 F30:1 Ip A1:1 C420jpeg\n";
    for(int i = 0; i < frames; ++i) {
        clip += "FRAME\n";
        clip.append(16 * 16 * 3 / 2, static_cast<char>(16 + i));
    }

    QueuedRenderer renderer;
    std::atomic<int> ended{0}, looped{0};
    KRMovie::BasePlayer player(&renderer);
    player.SetCallback([&](KRMovieEvent event, void *) {
        if(event == KRMovieEvent::Ended)
            ++ended;
        if(event == KRMovieEvent::Looped)
            ++looped;
    });
    auto *stream = TVPCreateIStream(new tTVPMemoryStream(clip.data(), clip.size()));
    const bool opened = player.OpenFromStream(
        stream, TJS_W("loop.y4m"), TJS_W(".y4m"), clip.size());
    stream->Release();
    REQUIRE(opened);
    SECTION("ordinary playback waits for the consumer and stops once") {
        player.Play();
        REQUIRE(WaitUntil([&] { return renderer.decoded >= frames; }));
        std::this_thread::sleep_for(450ms);
        REQUIRE(ended == 0);
        REQUIRE(renderer.pending == frames);
        renderer.pending = 0;
        REQUIRE(WaitUntil([&] { return ended == 1; }));
        REQUIRE(looped == 0);
    }
    SECTION("a whole-file loop restarts and can be turned off mid-pass") {
        player.SetLoopSegement(0, -1);
        player.Play();
        for(int pass = 1; pass <= 3; ++pass) {
            REQUIRE(WaitUntil([&] { return renderer.decoded >= frames * pass; }));
            REQUIRE(renderer.pending == frames);
            REQUIRE(ended == 0);
            REQUIRE(looped == pass - 1);
            if(pass == 3)
                player.SetLoopSegement(-1, -1);
            renderer.pending = 0;
        }
        REQUIRE(WaitUntil([&] { return ended == 1; }));
        REQUIRE(looped == 2);
    }
    SECTION("pause and seek cancel the old drain") {
        player.Play();
        REQUIRE(WaitUntil([&] { return renderer.decoded >= frames; }));
        player.Pause();
        player.SynchronizeDemuxer();
        player.SeekTime(0);
        player.Play();
        REQUIRE(WaitUntil([&] { return renderer.decoded >= frames * 2; }));
        REQUIRE(ended == 0);
        renderer.pending = 0;
        REQUIRE(WaitUntil([&] { return ended == 1; }));
        REQUIRE(looped == 0);
    }
}
