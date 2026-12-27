#include <catch2/catch_test_macros.hpp>
#include <memory>

#include "EngineLoop.h"
#include "EventIntf.h"
#include "GodotRenderManager.h"
#include "HostViewport.h"
#include "HostWindow.h"
#include "HostScriptLoop.h"
#include "LayerImpl.h"
#include "ScriptMgnIntf.h"
#include "StorageIntf.h"
#include "SysInitIntf.h"
#include "SysInitImpl.h"
#include "SystemControl.h"
#include "SystemIntf.h"
#include "WindowIntf.h"
#include "WindowImpl.h"
#include "tvpgl.h"

extern tTJS *TVPScriptEngine;
extern "C" bool TVPHostCopyLatestFrameRGBA(void *, size_t, uint32_t *, uint32_t *,
                                            uint32_t *, uint64_t *);
extern "C" void TVPHostSetSurfaceSize(uint32_t width, uint32_t height);
extern "C" void TVPHostSetPreferGpuFrame(bool enabled);

namespace {
class WindowRuntime {
public:
    WindowRuntime() {
        TVPTerminated = false;
        TVPInitTVPGL();
        TVPSetCurrentDirectory(TJS_W("file://./"));
        TVPSetCommandLine(TJS_W("renderer"), TJS_W("software"));
        TVPProjectDir = TJS_W("file://./");
        system_control_ = std::make_unique<tTVPSystemControl>();
        TVPSystemControl = system_control_.get();
        TVPScriptEngine = new tTJS();
        auto *global = TVPScriptEngine->GetGlobalNoAddRef();
        auto *klass = TVPCreateNativeClass_Window();
        tTJSVariant value(klass);
        global->PropSet(TJS_MEMBERENSURE, TJS_W("Window"), nullptr,
                        &value, global);
        klass->Release();
        run(TJS_W(
            "class InputWindow extends Window {\n"
            "  var downs = 0, moves = 0, ups = 0, wheels = 0;\n"
            "  var keys = 0, releases = 0, presses = 0;\n"
            "  function InputWindow() { super.Window(); }\n"
            "  function onMouseDown(x, y, button, shift) { downs++; }\n"
            "  function onMouseMove(x, y, shift) { moves++; }\n"
            "  function onMouseUp(x, y, button, shift) { ups++; }\n"
            "  function onMouseWheel(shift, delta, x, y) { wheels++; }\n"
            "  function onKeyDown(key, shift) { keys++; }\n"
            "  function onKeyUp(key, shift) { releases++; }\n"
            "  function onKeyPress(key) { presses++; }\n"
            "}\n"
            "var main = new InputWindow();\n"
            "var setup = new InputWindow();\n"));
        loop_ = EngineLoop::CreateInstance();
        loop_->ResetPointerState();
    }

    ~WindowRuntime() {
        TVPStopHostScriptLoop();
        TVPHostEnableLayeredWindows(false);
        run(TJS_W("invalidate setup; invalidate main;"));
        loop_->ResetPointerState();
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
    bool queue(uint32_t type, int x = 200, int y = 100, int button = 0) {
        EngineInputEvent event;
        event.type = type;
        event.x = x;
        event.y = y;
        event.button = button;
        event.delta_y = 1;
        event.key_code = 65;
        event.unicode_codepoint = 0x4e2d;
        return loop_->HandleInputEvent(event);
    }
    void deliver() {
        TVPDeliverAllEvents();
        loop_->CompleteInputFrame();
    }
    bool send(uint32_t type, int x = 200, int y = 100) {
        const bool delivered = queue(type, x, y);
        deliver();
        return delivered;
    }

private:
    std::unique_ptr<tTVPSystemControl> system_control_;
    EngineLoop *loop_ = nullptr;
};
} // namespace

TEST_CASE("host input reaches the visible startup window", "[input][window]") {
    WindowRuntime runtime;
    runtime.run(TJS_W("main.visible = false; setup.visible = true;"));
    for(uint32_t type = kEngineInputPointerDown; type <= kEngineInputBack; ++type)
        REQUIRE(runtime.send(type));
    CHECK(runtime.value(TJS_W("setup.downs")) == 1);
    CHECK(runtime.value(TJS_W("setup.moves")) == 1);
    CHECK(runtime.value(TJS_W("setup.ups")) == 1);
    CHECK(runtime.value(TJS_W("setup.wheels")) == 1);
    CHECK(runtime.value(TJS_W("setup.keys")) == 2);
    CHECK(runtime.value(TJS_W("setup.releases")) == 1);
    CHECK(runtime.value(TJS_W("setup.presses")) == 1);
    CHECK(runtime.value(TJS_W("main.downs + main.keys + main.presses")) == 0);
}

TEST_CASE("mouse handlers observe button state in delivery order", "[input][window]") {
    WindowRuntime runtime;
    auto *global = TVPScriptEngine->GetGlobalNoAddRef();
    auto *system = TVPCreateNativeClass_System();
    tTJSVariant value(system);
    global->PropSet(TJS_MEMBERENSURE, TJS_W("System"), nullptr, &value, global);
    system->Release();
    runtime.run(TJS_W(
        "var events = [];"
        "function buttons() { return System.getKeyState(1) + 2 * System.getKeyState(2); }"
        "class ButtonWindow extends Window {"
        "  function ButtonWindow() { super.Window(); }"
        "  function onMouseDown(x,y,b,s) { events.add('down' + buttons()); }"
        "  function onClick(x,y) { events.add('click' + buttons()); }"
        "  function onMouseUp(x,y,b,s) { events.add('up' + buttons()); }"
        "}"
        "main.visible = false; invalidate setup; setup = new ButtonWindow();"
        "setup.visible = true;"));

    SECTION("a click sees the press and its mouse-up sees the release") {
        REQUIRE(runtime.send(kEngineInputPointerDown));
        REQUIRE(runtime.send(kEngineInputPointerUp));
        CHECK(runtime.value(TJS_W("events.join(',') == 'down1,click1,up0'")));
    }
    SECTION("queued clicks preserve other held buttons and a subsequent press") {
        REQUIRE(runtime.queue(kEngineInputPointerDown, 100, 100));
        REQUIRE(runtime.queue(kEngineInputPointerDown, 100, 100, 1));
        REQUIRE(runtime.queue(kEngineInputPointerUp, 100, 100));
        REQUIRE(runtime.queue(kEngineInputPointerDown, 200, 100));
        REQUIRE(runtime.queue(kEngineInputPointerUp, 200, 100));
        REQUIRE(runtime.queue(kEngineInputPointerUp, 200, 100, 1));
        runtime.deliver();
        CHECK(runtime.value(TJS_W(
            "events.join(',') == 'down1,down3,click3,up2,down3,click3,up2,up0'")));
    }
    SECTION("a release preserves a press that the script has not queried") {
        REQUIRE(runtime.queue(kEngineInputPointerDown, 200, 100, 2));
        REQUIRE(runtime.queue(kEngineInputPointerUp, 200, 100, 2));
        runtime.deliver();
        CHECK(runtime.value(TJS_W("System.getKeyState(4, false)")) == 1);
        CHECK(runtime.value(TJS_W("System.getKeyState(4, false)")) == 0);
        CHECK(runtime.value(TJS_W("System.getKeyState(4)")) == 0);
    }
    CHECK(runtime.value(TJS_W("buttons()")) == 0);
}

TEST_CASE("host input follows window visibility and foreground changes",
          "[input][window]") {
    WindowRuntime runtime;
    SECTION("a hidden secondary window yields to the main window") {
        runtime.run(TJS_W("main.visible = true; setup.visible = false;"));
    }
    SECTION("a closed startup window yields to the main window") {
        runtime.run(TJS_W("invalidate setup; main.visible = true;"));
    }
    SECTION("bringing the main window forward changes the input target") {
        runtime.run(TJS_W(
            "main.visible = setup.visible = true; main.bringToFront();"));
    }
    REQUIRE(runtime.send(kEngineInputKeyDown));
    CHECK(runtime.value(TJS_W("main.keys")) == 1);
    if(runtime.value(TJS_W("isvalid setup")))
        CHECK(runtime.value(TJS_W("setup.keys")) == 0);
}

TEST_CASE("host input is unavailable when every window is hidden",
          "[input][window]") {
    WindowRuntime runtime;
    runtime.run(TJS_W("main.visible = setup.visible = false;"));
    CHECK_FALSE(runtime.send(kEngineInputKeyDown));
    CHECK(runtime.value(TJS_W("main.keys + setup.keys")) == 0);
    runtime.run(TJS_W("main.visible = true; setup.visible = true;"));
    REQUIRE(runtime.send(kEngineInputKeyDown));
    CHECK(runtime.value(TJS_W("setup.keys")) == 1);
}

TEST_CASE("host presentation fits both wide and tall surfaces",
          "[render][window]") {
    CHECK(TVPGetHostViewport(1024, 768, 1920, 1080) ==
          tTVPRect(240, 0, 1680, 1080));
    CHECK(TVPGetHostViewport(1920, 1080, 1024, 768) ==
          tTVPRect(0, 96, 1024, 672));
    CHECK(TVPGetHostViewport(1280, 720, 1920, 1080) ==
          tTVPRect(0, 0, 1920, 1080));
    CHECK(TVPGetHostViewport(1024, 768, 0, 1080).is_empty());
}

TEST_CASE("host raw frames map pointer input through the fitted viewport",
          "[input][render][window]") {
    WindowRuntime runtime;
    auto *global = TVPScriptEngine->GetGlobalNoAddRef();
    auto *klass = TVPCreateNativeClass_Layer();
    tTJSVariant value(klass);
    global->PropSet(TJS_MEMBERENSURE, TJS_W("Layer"), nullptr, &value, global);
    klass->Release();
    runtime.run(TJS_W(
        "setup.visible = false; main.visible = true;\n"
        "var mouseX = -1, mouseY = -1;\n"
        "class Surface extends Layer {\n"
        "  function Surface(w) { super.Layer(w, null); }\n"
        "  function onMouseMove(x, y, shift) { mouseX = x; mouseY = y; }\n"
        "}\n"
        "var primary = new Surface(main);\n"
        "primary.setSize(1024, 768); primary.visible = true;\n"
        "primary.hitThreshold = 0;\n"));
    TVPHostSetPreferGpuFrame(false);
    TVPHostSetSurfaceSize(1920, 1080);
    GodotTexture2D texture(nullptr, 0, 1024, 768, TVPTextureFormat::RGBA);
    auto *window = TVPGetHostWindow();
    REQUIRE(window != nullptr);
    REQUIRE(window->GetForm() != nullptr);
    window->GetForm()->UpdateDrawBuffer(&texture);
    REQUIRE(runtime.send(kEngineInputPointerMove, 240, 0));
    CHECK(runtime.value(TJS_W("mouseX")) == 0);
    CHECK(runtime.value(TJS_W("mouseY")) == 0);
    REQUIRE(runtime.send(kEngineInputPointerMove, 1320, 810));
    CHECK(runtime.value(TJS_W("mouseX")) == 768);
    CHECK(runtime.value(TJS_W("mouseY")) == 576);
    // A live host resize changes the input rectangle with the next frame.
    TVPHostSetSurfaceSize(1024, 1024);
    window->GetForm()->UpdateDrawBuffer(&texture);
    REQUIRE(runtime.send(kEngineInputPointerMove, 256, 320));
    CHECK(runtime.value(TJS_W("mouseX")) == 256);
    CHECK(runtime.value(TJS_W("mouseY")) == 192);
    runtime.run(TJS_W("invalidate primary;"));
    TVPHostSetSurfaceSize(1920, 1080);
}

TEST_CASE("modal windows wait for script input and preserve arbitrary results",
          "[input][window][modal]") {
    WindowRuntime runtime;
    runtime.run(TJS_W(
        "invalidate setup; main.visible = true;"
        "class Prompt extends Window {"
        "  var result = -1, allow = false;"
        "  function Prompt() { super.Window(); visible = false; }"
        "  function onCloseQuery() { super.onCloseQuery(allow); }"
        "  function onKeyDown(key, shift) { result = key; close(); }"
        "}"
        "setup = new Prompt(); var answer = -2;"));
    auto *parent = TVPGetHostWindow();
    auto step = [] {
        TVPScriptEngine->ExecScript(TJS_W(
            "setup.showModal(); answer = setup.result;"));
    };
    TVPRunHostScriptStep(step);
    REQUIRE(TVPGetHostWindow() != parent);
    CHECK(runtime.value(TJS_W("answer")) == -2);
    runtime.run(TJS_W("main.bringToFront();"));
    REQUIRE(runtime.queue(kEngineInputKeyDown));
    TVPRunHostScriptStep(step);
    CHECK(runtime.value(TJS_W("answer")) == -2);
    CHECK(runtime.value(TJS_W("setup.result")) == 65);
    CHECK(runtime.value(TJS_W("main.keys")) == 0);
    runtime.run(TJS_W("setup.allow = true;"));
    REQUIRE(runtime.queue(kEngineInputKeyDown));
    TVPRunHostScriptStep(step);
    CHECK(runtime.value(TJS_W("answer")) == 65);
    CHECK(TVPGetHostWindow() == parent);
    CHECK(runtime.value(TJS_W("setup.visible")) == 0);

    runtime.run(TJS_W("answer = -3; setup.result = 42;"));
    TVPRunHostScriptStep(step);
    CHECK(runtime.value(TJS_W("answer")) == -3);
    runtime.run(TJS_W("setup.visible = false;"));
    TVPRunHostScriptStep(step);
    CHECK(runtime.value(TJS_W("answer")) == 42);
    CHECK(TVPGetHostWindow() == parent);
}

TEST_CASE("nested modals restore their caller and unwind on teardown",
          "[input][window][modal]") {
    WindowRuntime runtime;
    runtime.run(TJS_W(
        "invalidate setup; main.visible = true; var depth = 0;"
        "class Outer extends Window {"
        "  function Outer() { super.Window(); visible = false; }"
        "  function onKeyDown(key, shift) {"
        "    depth = 2; child.showModal(); depth = 1;"
        "  }"
        "}"
        "setup = new Outer(); var child = new InputWindow();"
        "child.visible = false;"));
    auto *parent = TVPGetHostWindow();
    auto step = [] {
        TVPScriptEngine->ExecScript(TJS_W(
            "depth = 1; setup.showModal(); depth = 0;"));
    };
    TVPRunHostScriptStep(step);
    auto *outer = TVPGetHostWindow();
    REQUIRE(outer != parent);
    REQUIRE(runtime.queue(kEngineInputKeyDown));
    TVPRunHostScriptStep(step);
    REQUIRE(TVPGetHostWindow() != outer);
    REQUIRE(runtime.value(TJS_W("depth")) == 2);
    SECTION("invalidating the top window resumes only its caller") {
        runtime.run(TJS_W("invalidate child;"));
        TVPRunHostScriptStep(step);
        CHECK(TVPGetHostWindow() == outer);
        CHECK(runtime.value(TJS_W("depth")) == 1);
        runtime.run(TJS_W("setup.visible = false;"));
        TVPRunHostScriptStep(step);
        CHECK(runtime.value(TJS_W("depth")) == 0);
    }
    SECTION("teardown does not accept the pending dialog") {
        TVPStopHostScriptLoop();
        CHECK(runtime.value(TJS_W("depth")) != 0);
        runtime.run(TJS_W("invalidate child;"));
    }
    CHECK(TVPGetHostWindow() == parent);
}

TEST_CASE("modal layers use parent coordinates on a letterboxed host",
          "[input][render][window][modal]") {
    WindowRuntime runtime;
    auto *global = TVPScriptEngine->GetGlobalNoAddRef();
    auto *klass = TVPCreateNativeClass_Layer();
    tTJSVariant value(klass);
    global->PropSet(TJS_MEMBERENSURE, TJS_W("Layer"), nullptr, &value, global);
    klass->Release();
    TVPHostSetPreferGpuFrame(false);
    TVPHostSetSurfaceSize(1920, 1080);
    runtime.run(TJS_W(
        "setup.visible = false; main.visible = true;"
        "var clickedX = -1, clickedY = -1;"
        "class Surface extends Layer {"
        "  function Surface(w, x, y) {"
        "    super.Layer(w,null); setSize(x,y); setImageSize(x,y);"
        "    hitThreshold = 0; visible = true;"
        "  }"
        "  function onMouseDown(x,y,b,s) { clickedX = x; clickedY = y; }"
        "}"
        "var scene = new Surface(main, 800, 600);"
        "var prompt = new Surface(setup, 400, 200);"));
    auto step = [] { TVPScriptEngine->ExecScript(TJS_W("setup.showModal();")); };
    TVPRunHostScriptStep(step);
    REQUIRE(runtime.queue(kEngineInputPointerDown, 780, 450));
    TVPRunHostScriptStep(step);
    CHECK(runtime.value(TJS_W("clickedX")) == 100);
    CHECK(runtime.value(TJS_W("clickedY")) == 50);
    CHECK(runtime.value(TJS_W("main.downs")) == 0);
    runtime.run(TJS_W("setup.visible = false;"));
    TVPRunHostScriptStep(step);
    runtime.run(TJS_W("invalidate prompt; invalidate scene;"));
}

TEST_CASE("layered modal corners expose the scene without changing script pixels",
          "[render][window][modal]") {
    WindowRuntime runtime;
    auto *global = TVPScriptEngine->GetGlobalNoAddRef();
    auto *klass = TVPCreateNativeClass_Layer();
    tTJSVariant value(klass);
    global->PropSet(TJS_MEMBERENSURE, TJS_W("Layer"), nullptr, &value, global);
    klass->Release();
    TVPHostSetPreferGpuFrame(false);
    TVPHostEnableLayeredWindows(true);
    runtime.run(TJS_W(
        "setup.visible = false; main.visible = true;"
        "function panel(win, parent, w, h, color) {"
        "  var l = new Layer(win, parent);"
        "  l.setSize(w,h); l.setImageSize(w,h);"
        "  if(parent !== null) l.type = 2;"
        "  l.fillRect(0,0,w,h,color); l.visible = true; return l;"
        "}"
        "var scene = panel(main,null,128,96,0xff002244);"
        "var client = panel(setup,null,64,48,0xffeeeeee);"
        "client.setMaskPixel(0,0,0);"
        "var content = panel(setup,client,64,48,0);"
        "content.fillRect(4,4,56,40,0xff995533);"));
    auto step = [] { TVPScriptEngine->ExecScript(TJS_W("setup.showModal();")); };
    TVPRunHostScriptStep(step);
    std::vector<uint32_t> pixels(128*96);
    uint32_t width = 0, height = 0;
    REQUIRE(TVPHostCopyLatestFrameRGBA(pixels.data(), pixels.size()*4, &width,
                                       &height, nullptr, nullptr));
    REQUIRE(width == 128);
    REQUIRE(height == 96);
    CHECK(pixels[24*128+32] == pixels[0]);
    CHECK(pixels[71*128+95] == pixels[0]);
    CHECK(pixels[48*128+64] != pixels[0]);
    const auto oldBackground = pixels[0];
    const auto oldContent = pixels[48*128+64];
    runtime.run(TJS_W("scene.fillRect(0,0,128,96,0xff885500);"));
    TVPRunHostScriptStep(step);
    REQUIRE(TVPHostCopyLatestFrameRGBA(pixels.data(), pixels.size()*4, &width,
                                       &height, nullptr, nullptr));
    CHECK(pixels[0] != oldBackground);
    CHECK(pixels[24*128+32] == pixels[0]);
    CHECK(pixels[48*128+64] == oldContent);
    CHECK(runtime.value(TJS_W("client.getMainPixel(0,0)")) == 0xeeeeee);
    runtime.run(TJS_W("setup.visible = false;"));
    TVPRunHostScriptStep(step);
    runtime.run(TJS_W("invalidate content; invalidate client; invalidate scene;"));
}
