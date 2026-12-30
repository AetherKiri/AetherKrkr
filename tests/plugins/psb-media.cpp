#include <catch2/catch_test_macros.hpp>

#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "LayerCompletionCoordinates.h"
#include "PimgCompositeBounds.h"
#include "psbfile/PSBMedia.h"
#include "psbfile/PSBFile.h"

namespace {
    std::vector<uint8_t> makeWebPHeader(const size_t encodedSize) {
        std::vector<uint8_t> encoded(encodedSize, 0xa5);
        REQUIRE(encoded.size() >= 15);
        memcpy(encoded.data(), "RIFF", 4);
        memcpy(encoded.data() + 8, "WEBPVP8", 7);
        return encoded;
    }
}

TEST_CASE("PSB media preserves small WebP images before raw-pixel fallback") {
    SECTION("quick-menu previous-choice normal state") {
        const auto encoded = makeWebPHeader(24 * 25);
        CHECK(PSB::detail::IsSupportedImageHeader(encoded));
    }

    SECTION("chapter-number separator") {
        const auto encoded = makeWebPHeader(112);
        CHECK(encoded.size() > 9 * 3 * 4);
        CHECK(PSB::detail::IsSupportedImageHeader(encoded));
    }
}

TEST_CASE("PSB media resolves authored motion slices by family and order") {
    PSB::PSBMedia media;
    media.addMotionSliceSet(
        "motion/mono_loop.mtn",
        {"motion/mono_loop.mtn/1.tlg", "motion/mono_loop.mtn/2.tlg"},
        1280, 720);

    std::string resolved;
    REQUIRE(media.resolveMotionSliceStorage("mono_truss.tlg", resolved));
    CHECK(resolved == "motion/mono_loop.mtn/1.tlg");
    REQUIRE(media.resolveMotionSliceStorage("mono_frame.tlg", resolved));
    CHECK(resolved == "motion/mono_loop.mtn/2.tlg");

    // Resolution is stable for repeated calls and does not turn unrelated
    // bare files into motion aliases.
    REQUIRE(media.resolveMotionSliceStorage("mono_truss.tlg", resolved));
    CHECK(resolved == "motion/mono_loop.mtn/1.tlg");
    int canvasWidth = 0;
    int canvasHeight = 0;
    REQUIRE(media.getMotionSliceCanvasSize(
        "psb://motion/mono_loop.mtn/1.tlg", canvasWidth, canvasHeight));
    CHECK(canvasWidth == 1280);
    CHECK(canvasHeight == 720);
    CHECK_FALSE(media.resolveMotionSliceStorage("other.png", resolved));
}

TEST_CASE("PIMG composites normalize selected layers to their own bounds") {
    using TVPLayerInternal::ComputePimgCompositeBounds;
    using TVPLayerInternal::PimgCompositeBounds;

    SECTION("chapter ribbon") {
        PimgCompositeBounds bounds{};
        REQUIRE(ComputePimgCompositeBounds({{0, 55, 415, 88}}, bounds));
        CHECK(bounds.left == 0);
        CHECK(bounds.top == 55);
        CHECK(bounds.width == 415);
        CHECK(bounds.height == 88);
        CHECK(55 - bounds.top == 0);
    }

    SECTION("chapter label") {
        PimgCompositeBounds bounds{};
        REQUIRE(ComputePimgCompositeBounds({{60, 80, 197, 31}}, bounds));
        CHECK(bounds.left == 60);
        CHECK(bounds.top == 80);
        CHECK(bounds.width == 197);
        CHECK(bounds.height == 31);
        CHECK(60 - bounds.left == 0);
        CHECK(80 - bounds.top == 0);
    }

    SECTION("multiple selected layers retain relative placement") {
        PimgCompositeBounds bounds{};
        REQUIRE(ComputePimgCompositeBounds(
            {{60, 80, 197, 31}, {269, 80, 19, 31}}, bounds));
        CHECK(bounds.left == 60);
        CHECK(bounds.top == 80);
        CHECK(bounds.width == 228);
        CHECK(bounds.height == 31);
        CHECK(269 - bounds.left == 209);
    }
}

TEST_CASE("GPU offscreen completion keeps a layer-local destination") {
    using TVPLayerInternal::ResolveGpuCompletionCoordinates;

    SECTION("chapter layer cache") {
        const auto coordinates = ResolveGpuCompletionCoordinates(
            0, 0, 420, 88, 0, 55, true);
        CHECK(coordinates.parentLeft == 0);
        CHECK(coordinates.parentTop == 55);
        CHECK(coordinates.parentRight == 420);
        CHECK(coordinates.parentBottom == 143);
        CHECK(coordinates.destinationX == 0);
        CHECK(coordinates.destinationY == 0);
    }

    SECTION("window completion retains parent coordinates") {
        const auto coordinates = ResolveGpuCompletionCoordinates(
            0, 0, 420, 88, 0, 55, false);
        CHECK(coordinates.parentTop == 55);
        CHECK(coordinates.parentBottom == 143);
        CHECK(coordinates.destinationX == 0);
        CHECK(coordinates.destinationY == 55);
    }

    SECTION("dirty offscreen region retains its local offset") {
        const auto coordinates = ResolveGpuCompletionCoordinates(
            12, 7, 100, 40, 30, 55, true);
        CHECK(coordinates.parentLeft == 42);
        CHECK(coordinates.parentTop == 62);
        CHECK(coordinates.destinationX == 12);
        CHECK(coordinates.destinationY == 7);
    }
}

namespace {
    // A one-member PSB v2. The name trie spells "1.tlg", whose chunk
    // contains one byte. No interpreter, decoder or game data is needed.
    std::vector<uint8_t> makeImagePack() {
        std::vector<uint8_t> bytes(40);
        std::memcpy(bytes.data(), "PSB", 4);
        bytes[4] = 2;
        auto mark = [&](size_t field) {
            auto pos = static_cast<uint32_t>(bytes.size());
            std::memcpy(bytes.data() + field, &pos, sizeof(pos));
        };
        auto array = [&](const std::vector<uint8_t> &items) {
            bytes.insert(bytes.end(), {0x0d, uint8_t(items.size()), 0x0d});
            bytes.insert(bytes.end(), items.begin(), items.end());
        };
        mark(8);
        mark(12);
        array(std::vector<uint8_t>(128));
        std::vector<uint8_t> nodes(128);
        nodes[1] = 'g';
        nodes['g'] = 'l';
        nodes['l'] = 't';
        nodes['t'] = '.';
        nodes['.'] = '1';
        array(nodes);
        array({1});
        mark(16);
        array({});
        mark(20);
        mark(24);
        array({0});
        mark(28);
        array({1});
        mark(32);
        bytes.push_back(42);
        mark(36);
        bytes.push_back(0x21);
        array({0});
        array({0});
        bytes.insert(bytes.end(), {0x19, 0});
        return bytes;
    }
}

TEST_CASE("PSB media indexes explicit packs and keeps real image companions") {
    PSB::PSBMedia media;
    const auto bytes = makeImagePack();
    PSB::PSBFile pack;
    REQUIRE(pack.loadPSBData(bytes.data(), bytes.size(), TJS_W("panel.pimg")));
    REQUIRE(pack.getType() == PSB::PSBType::Pimg);
    media.registerPimg("Panel.PIMG", pack);
    REQUIRE(media.CheckExistentStorage(TJS_W("panel.pimg/1.tlg")));
    CHECK(media.canSkipImageCompanions("panel.pimg/1.tlg"));
    CHECK_FALSE(media.canSkipImageCompanions("unknown.pimg/1.tlg"));
    CHECK_FALSE(media.CheckExistentStorage(TJS_W("panel.pimg/1_m.png")));
    const auto image = std::make_shared<PSB::PSBResource>();
    SECTION("mask in a different format") {
        media.add("panel.pimg/1_m.PNG", image);
        CHECK(media.CheckExistentStorage(TJS_W("panel.pimg/1_m.png")));
    }
    SECTION("province in a different format") {
        media.add("panel.pimg/1_p.bmp", image);
        CHECK(media.CheckExistentStorage(TJS_W("panel.pimg/1_p.bmp")));
    }
    CHECK_FALSE(media.canSkipImageCompanions("panel.pimg/1.tlg"));
    media.removeByPrefix("panel.pimg");
    CHECK_FALSE(media.CheckExistentStorage(TJS_W("1.tlg")));
    CHECK_FALSE(media.canSkipImageCompanions("panel.pimg/1.tlg"));
}

TEST_CASE("PSB media bounds compact packs and keeps evicted paths unambiguous") {
    PSB::PSBMedia media;
    media.setCacheBudget(128, 256u << 20);
    auto image = std::make_shared<PSB::PSBResource>();
    image->data = {42};
    media.add("first.pimg/button.tlg", image);
    for(int i = 0; i < 800; ++i)
        media.add("panel.pimg/" + std::to_string(i) + ".tlg", image);
    REQUIRE(media.getCacheStats().entryCount == 801);
    for(int i = 800; i < 2100; ++i)
        media.add("panel.pimg/" + std::to_string(i) + ".tlg", image);
    CHECK(media.getCacheStats().entryCount == 2048);
    CHECK(media.CheckExistentStorage(TJS_W("first.pimg/button.tlg")));
    media.add("second.pimg/button.tlg", image);
    CHECK_FALSE(media.CheckExistentStorage(TJS_W("button.tlg")));
    media.removeByPrefix("first.pimg");
    CHECK(media.CheckExistentStorage(TJS_W("button.tlg")));
    auto large = std::make_shared<PSB::PSBResource>();
    large->data.resize(8u << 20);
    media.add("large.pimg/page.tlg", large);
    CHECK(media.getCacheStats().entryCount == 128);
    media.clear();
    CHECK_FALSE(media.CheckExistentStorage(TJS_W("button.tlg")));
    CHECK(media.getCacheStats().entryCount == 0);
}

TEST_CASE("PSB media serves a requested chunk even when every slot is pinned") {
    struct PackFile {
        std::filesystem::path path = std::filesystem::temp_directory_path() /
            ("psb-cache-" + std::to_string(std::chrono::steady_clock::now()
                                               .time_since_epoch().count()) + ".pimg");
        ~PackFile() {
            std::error_code ignored;
            std::filesystem::remove(path, ignored);
        }
    } pack;
    const auto bytes = makeImagePack();
    {
        std::ofstream out(pack.path, std::ios::binary);
        out.write(reinterpret_cast<const char *>(bytes.data()), bytes.size());
        REQUIRE(out.good());
    }

    PSB::PSBMedia media;
    media.setCacheBudget(128, 256u << 20);
    auto pinned = std::make_shared<PSB::PSBResource>();
    pinned->data.resize(65537);
    for(int i = 0; i < 128; ++i)
        media.add("window.pimg/" + std::to_string(i) + ".png", pinned);
    const ttstr key(pack.path.string() + "/1.tlg");
    REQUIRE(media.CheckExistentStorage(key));
    REQUIRE(media.getCacheStats().entryCount == 128);
    for(int i = 0; i < 2; ++i) {
        std::unique_ptr<tTJSBinaryStream> stream(media.Open(key, TJS_BS_READ));
        REQUIRE(stream);
        CHECK(stream->GetSize() == 1);
        CHECK(stream->ReadI8LE() == 42);
        CHECK(media.getCacheStats().entryCount == 128);
    }
}
