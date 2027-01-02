#include <catch2/catch_test_macros.hpp>
#include <algorithm>
#include <filesystem>
#include <memory>

#include "LayerImpl.h"
#include "ScriptMgnIntf.h"
#include "StorageIntf.h"
#include "SysInitIntf.h"
#include "SystemControl.h"
#include "WindowIntf.h"
#include "tvpgl.h"
#include "motionplayer/D3DAdaptor.h"

extern tTJS *TVPScriptEngine;

namespace {
class ImageRuntime {
public:
    ImageRuntime() {
        TVPInitTVPGL();
        TVPSetCurrentDirectory(TJS_W("file://./"));
        TVPSetCommandLine(TJS_W("renderer"), TJS_W("software"));
        TVPProjectDir = TJS_W("file://./");
        control = std::make_unique<tTVPSystemControl>();
        TVPSystemControl = control.get();
        TVPScriptEngine = new tTJS();
        auto *global = TVPScriptEngine->GetGlobalNoAddRef();
        for(const auto &entry : {
                std::make_pair(TJS_W("Window"), TVPCreateNativeClass_Window()),
                std::make_pair(TJS_W("Layer"), TVPCreateNativeClass_Layer())}) {
            tTJSVariant value(entry.second);
            global->PropSet(TJS_MEMBERENSURE, entry.first, nullptr, &value, global);
            entry.second->Release();
        }
        run(TJS_W(
            "var window = new Window(), primary = new Layer(window, null);\n"
            "var pool = new Layer(window, primary);\n"
            "pool.name = 'AffineSource情報プール用'; pool.visible = false;\n"
            "var source = new Layer(window, pool);\n"
            "source.visible = false; source.setSize(64, 32);\n"
            "source.setImageSize(64, 32); source.fillRect(0, 0, 64, 32, 0x123456);\n"
            "var target = new Layer(window, primary);\n"
            "target.name = 'picture'; target.visible = true; target.setSize(64, 32);\n"
            "target.setImageSize(64, 32); target.fillRect(0, 0, 64, 32, 0);\n"));
    }
    ~ImageRuntime() {
        run(TJS_W("invalidate target; invalidate source; invalidate pool;"
                  "invalidate primary; invalidate window;"));
        TVPScriptEngine->Release();
        TVPScriptEngine = nullptr;
        TVPSystemControl = nullptr;
        TVPSystemControlAlive = false;
    }
    void run(const tjs_char *script) { TVPScriptEngine->ExecScript(script); }
    tjs_int value(const tjs_char *expression) {
        tTJSVariant result;
        TVPScriptEngine->EvalExpression(expression, &result);
        return result.AsInteger();
    }
    tTJSVariant object(const tjs_char *expression) {
        tTJSVariant result;
        TVPScriptEngine->EvalExpression(expression, &result);
        return result;
    }
private:
    std::unique_ptr<tTVPSystemControl> control;
};
} // namespace

TEST_CASE("diff image probes resolve the base image after a motion",
          "[layer][image][diff]") {
    ImageRuntime runtime;
    struct Files {
        std::filesystem::path stem = std::filesystem::temp_directory_path() /
            TVPExtractStorageName(TVPGetTemporaryName()).AsStdString();
        ~Files() {
            std::error_code error;
            for(auto suffix : {".tlg", ".png", ".dref"})
                std::filesystem::remove(stem.string() + suffix, error);
        }
    } files;
    auto *global = TVPScriptEngine->GetGlobalNoAddRef();
    const ttstr base(files.stem.generic_string());
    tTJSVariant stem{base};
    global->PropSet(TJS_MEMBERENSURE, TJS_W("stem"), nullptr, &stem, global);
    runtime.run(TJS_W(
        "var probe = stem + '.png', opts = %[storage: stem, diff: stem];"));
    auto write = [&](const tjs_char *suffix, const void *data, tjs_uint size) {
        std::unique_ptr<tTJSBinaryStream> out(
            TVPCreateStream(base + suffix, TJS_BS_WRITE));
        REQUIRE(out);
        out->WriteBuffer(data, size);
    };
    // Two #123456 pixels in a raw TLG5 block, stored as B-G, G, R-G.
    const unsigned char tlg[] = {
        'T', 'L', 'G', '5', '.', '0', 0, 'r', 'a', 'w', 0x1a, 3,
        2, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0, 21, 0, 0, 0,
        1, 2, 0, 0, 0, 0x22, 0,
        1, 2, 0, 0, 0, 0x34, 0,
        1, 2, 0, 0, 0, 0xde, 0,
    };
    write(TJS_W(".tlg"), tlg, sizeof(tlg));
    SECTION("a missing standalone PNG without a diff reference stays missing") {
        CHECK_THROWS(runtime.run(
            TJS_W("target.loadImages(probe, 0x1fffffff, opts);")));
    }
    const auto path = "psb://pack.dpak/" + files.stem.filename().string() + ".tlg\r\n";
    write(TJS_W(".dref"), path.data(), static_cast<tjs_uint>(path.size()));
    SECTION("the PNG is only a synthetic name") {
        runtime.run(TJS_W("target.loadImages(probe, 0x1fffffff, opts);"));
        CHECK(runtime.value(TJS_W("target.imageWidth")) == 2);
        CHECK(runtime.value(TJS_W("target.getMainPixel(1, 0)")) == 0x123456);
    }
    SECTION("a real PNG takes precedence") {
        runtime.run(TJS_W(
            "source.fillRect(0,0,64,32,0x654321);"
            "source.saveLayerImage(probe, 'png');"
            "target.loadImages(probe, 0x1fffffff, opts);"));
        CHECK(runtime.value(TJS_W("target.getMainPixel(1, 1)")) == 0x654321);
    }
    SECTION("ordinary requests and unrelated diffs keep missing-file errors") {
        CHECK_THROWS(runtime.run(TJS_W("target.loadImages(probe);")));
        CHECK_THROWS(runtime.run(TJS_W(
            "opts.diff = 'overlay'; target.loadImages(probe, 0x1fffffff, opts);")));
    }
}

TEST_CASE("image assignment preserves reusable hidden affine sources",
          "[layer][image][assignment]") {
    ImageRuntime runtime;
    runtime.run(TJS_W("target.assignImages(source);"));
    CHECK(runtime.value(TJS_W("target.getMainPixel(0, 0)")) == 0x123456);
    CHECK(runtime.value(TJS_W("source.getMainPixel(0, 0)")) == 0x123456);

    // A PSD face update changes a small region of the retained base image.
    runtime.run(TJS_W("source.fillRect(20, 8, 8, 8, 0xabcdef);"));
    CHECK(runtime.value(TJS_W("target.getMainPixel(20, 8)")) == 0x123456);
    runtime.run(TJS_W("target.assignImages(source);"));
    CHECK(runtime.value(TJS_W("target.getMainPixel(0, 0)")) == 0x123456);
    CHECK(runtime.value(TJS_W("target.getMainPixel(20, 8)")) == 0xabcdef);

    // Re-entering a menu can request the same source without repainting it.
    runtime.run(TJS_W("target.fillRect(0, 0, 64, 32, 0); target.assignImages(source);"));
    CHECK(runtime.value(TJS_W("target.getMainPixel(0, 0)")) == 0x123456);
    CHECK(runtime.value(TJS_W("target.getMainPixel(20, 8)")) == 0xabcdef);
}

TEST_CASE("a completed motion capture authorizes exactly one image hand-off",
          "[layer][image][assignment][motion]") {
    ImageRuntime runtime;
    motion::D3DAdaptor adaptor;
    auto source = runtime.object(TJS_W("source"));
    SECTION("capture the rendered layer") {
        adaptor.setRenderedLayer(source.AsObjectNoAddRef());
    }
    SECTION("capture a CPU motion buffer") {
        adaptor.setSize(64, 32);
        // The capture buffer stores RGBA bytes; script colours are 0xRRGGBB.
        std::fill_n(reinterpret_cast<tjs_uint32 *>(adaptor.getBuffer()),
                    64 * 32, 0xff563412);
    }
    tTJSVariant *params[] = {&source};
    REQUIRE(adaptor.captureCanvas(nullptr, 1, params, nullptr) == TJS_S_OK);
    runtime.run(TJS_W(
        "target.setSize(32, 32); target.setImageSize(32, 32);"
        "target.assignImages(source);"));
    CHECK(runtime.value(TJS_W("target.getMainPixel(0, 0)")) == 0x123456);
    CHECK(runtime.value(TJS_W("source.getMainPixel(0, 0)")) == 0);
    CHECK(runtime.value(TJS_W("target.width")) == 64);
    CHECK(runtime.value(TJS_W("target.height")) == 32);

    // The returned buffer is ordinary image storage until captured again.
    runtime.run(TJS_W(
        "source.fillRect(0, 0, 32, 32, 0xabcdef);"
        "target.assignImages(source);"));
    CHECK(runtime.value(TJS_W("target.getMainPixel(0, 0)")) == 0xabcdef);
    CHECK(runtime.value(TJS_W("source.getMainPixel(0, 0)")) == 0xabcdef);
}

TEST_CASE("an empty motion capture cannot authorize an image hand-off",
          "[layer][image][assignment][motion]") {
    ImageRuntime runtime;
    motion::D3DAdaptor adaptor;
    auto source = runtime.object(TJS_W("source"));
    tTJSVariant *params[] = {&source};
    REQUIRE(adaptor.captureCanvas(nullptr, 1, params, nullptr) == TJS_S_OK);
    runtime.run(TJS_W("target.assignImages(source);"));
    CHECK(runtime.value(TJS_W("target.getMainPixel(0, 0)")) == 0x123456);
    CHECK(runtime.value(TJS_W("source.getMainPixel(0, 0)")) == 0x123456);
}

TEST_CASE("a transparent edit keeps its caret legible on dark artwork",
          "[layer][edit][contrast]") {
    ImageRuntime runtime;
    runtime.run(TJS_W(
        "primary.setSize(128,64); primary.setImageSize(128,64);"
        "primary.fillRect(0,0,128,64,0xffffffff);"
        "primary.fillRect(32,16,64,32,0xff1e1c29);"
        "target.setPos(32,16); target.type = 2; target.useAttention = true;"
        "target.fillRect(0,0,64,32,0);"
        "var caret = new Layer(window,target); caret.type = 2;"
        "caret.setSize(2,18); caret.setImageSize(2,18);"));
    tjs_int expected = 0;
    SECTION("black ink over dark parent artwork") {
        expected = 0xffffff;
    }
    SECTION("opaque edit background") {
        runtime.run(TJS_W("target.fillRect(0,0,64,32,0xffffffff);"));
    }
    SECTION("light parent artwork") {
        runtime.run(TJS_W("primary.fillRect(32,16,64,32,0xffffffff);"));
    }
    SECTION("non-edit layers") {
        runtime.run(TJS_W("target.useAttention = false;"));
    }
    SECTION("custom caret color") {
        expected = 0x3399ff;
    }
    runtime.run(expected == 0x3399ff
                    ? TJS_W("caret.colorRect(0,0,2,18,0x3399ff);")
                    : TJS_W("caret.colorRect(0,0,2,18,0);"));
    CHECK(runtime.value(TJS_W("caret.getMainPixel(1,1)")) == expected);
    runtime.run(TJS_W("invalidate caret;"));
}

TEST_CASE("a crossfade follows incoming pixels painted after its first frame",
          "[layer][image][transition]") {
    ImageRuntime runtime;
    runtime.run(TJS_W(
        "primary.setSize(64, 32); primary.setImageSize(64, 32);"
        "var frame = new Layer(window, pool);"
        "frame.setSize(64, 32); frame.setImageSize(64, 32);"
        "target.type = 1; source.type = 2;"
        "target.fillRect(0, 0, 64, 32, 0xffff0000);"
        "source.fillRect(0, 0, 64, 32, 0);"));
    SECTION("the incoming layer is painted directly") {
        runtime.run(TJS_W("var page = source;"));
    }
    SECTION("a child of the incoming layer is painted") {
        runtime.run(TJS_W(
            "var page = new Layer(window, source);"
            "page.setSize(64, 32); page.setImageSize(64, 32);"
            "page.type = 2; page.fillRect(0, 0, 64, 32, 0); page.visible = true;"));
    }
    runtime.run(TJS_W(
        "var tick = 0;"
        "target.beginTransition('crossfade', true, source,"
        "    %['time' => 100, 'selfupdate' => true,"
        "      'callback' => function() { return tick; }]);"
        "frame.piledCopy(0, 0, primary, 0, 0, 64, 32);"));
    CHECK(runtime.value(TJS_W("frame.getMainPixel(0, 0)")) == 0xff0000);

    // The midpoint must blend the red outgoing page with the newly painted
    // green page, not the transparent pixels present at beginTransition.
    runtime.run(TJS_W(
        "tick = 50; page.fillRect(0, 0, 64, 32, 0xff00ff00);"
        "frame.piledCopy(0, 0, primary, 0, 0, 64, 32);"));
    const auto middle = runtime.value(TJS_W("frame.getMainPixel(0, 0)"));
    // Fixed-point blending and an extra child composite can each round down.
    const auto check_channel = [](int actual, int expected) {
        CHECK(actual >= expected - 3);
        CHECK(actual <= expected + 3);
    };
    check_channel((middle >> 16) & 255, 128);
    check_channel((middle >> 8) & 255, 128);

    // A partial repaint must leave the rest of the incoming page intact.
    runtime.run(TJS_W(
        "tick = 75;"
        "page.fillRect(0, 0, 32, 32, 0xff0000ff);"
        "frame.piledCopy(0, 0, primary, 0, 0, 64, 32);"));
    const auto left = runtime.value(TJS_W("frame.getMainPixel(0, 0)"));
    const auto right = runtime.value(TJS_W("frame.getMainPixel(48, 0)"));
    CHECK((left & 0xff00) == 0);
    check_channel(left & 255, 191);
    CHECK((right & 255) == 0);
    check_channel((right >> 8) & 255, 191);
    // Keep the clock fixed. The outgoing page can also animate while
    // the incoming page is still being composed.
    runtime.run(TJS_W(
        "target.fillRect(0, 0, 64, 32, 0xffffffff);"
        "frame.piledCopy(0, 0, primary, 0, 0, 64, 32);"));
    const auto live = runtime.value(TJS_W("frame.getMainPixel(0, 0)"));
    check_channel((live >> 8) & 255, 64);
    check_channel(live & 255, 255);
    runtime.run(TJS_W("target.stopTransition(); invalidate frame;"));
}
