#include <catch2/catch_test_macros.hpp>
#include <memory>
#include <string>

#include "AccessibilityTree.h"
#include "LayerImpl.h"
#include "LayerManager.h"
#include "ScriptMgnIntf.h"
#include "StorageIntf.h"
#include "SysInitIntf.h"
#include "SystemControl.h"
#include "WindowIntf.h"
#include "tvpgl.h"

extern tTJS *TVPScriptEngine;

TEST_CASE("accessibility snapshots describe the live layer subtree",
          "[accessibility][layer]") {
    TVPInitTVPGL();
    TVPSetCurrentDirectory(TJS_W("file://./"));
    TVPSetCommandLine(TJS_W("renderer"), TJS_W("software"));
    TVPProjectDir = TJS_W("file://./");
    auto system_control = std::make_unique<tTVPSystemControl>();
    TVPSystemControl = system_control.get();
    TVPScriptEngine = new tTJS();
    auto *global = TVPScriptEngine->GetGlobalNoAddRef();
    auto install = [global](const tjs_char *name, iTJSDispatch2 *klass) {
        tTJSVariant value(klass);
        global->PropSet(TJS_MEMBERENSURE, name, nullptr, &value, global);
        klass->Release();
    };
    install(TJS_W("Window"), TVPCreateNativeClass_Window());
    install(TJS_W("Layer"), TVPCreateNativeClass_Layer());
    TVPScriptEngine->ExecScript(TJS_W(
        "var window = new Window();\n"
        "var primary = new Layer(window, null); primary.setSize(320, 200);\n"
        "var panel = new Layer(window, primary); panel.left = 11; panel.top = 17;"
        " panel.setSize(120, 80); panel.name = 'panel';\n"
        "var button = new Layer(window, panel); button.left = 3; button.top = 5;"
        " button.setSize(40, 22); button.name = 'say \\\"hi\\\\\\n';"
        " button.onclick = 'void';\n"));
    tTJSVariant value;
    TVPScriptEngine->EvalExpression(TJS_W("primary"), &value);
    auto *primary = tTJSNI_Layer::FromVariant(value);
    REQUIRE(primary != nullptr);
    auto *manager = primary->GetManager();
    REQUIRE(manager != nullptr);

    const std::string json = TVPBuildLayerAccessibilityTreeJson(manager);
    CHECK(json.find("\"root\":\"n1\"") != std::string::npos);
    CHECK(json.find("\"id\":\"n1\",\"parent\":null,\"children\":[\"n2\"]") != std::string::npos);
    CHECK(json.find("\"id\":\"n2\",\"parent\":\"n1\",\"children\":[\"n3\"]") != std::string::npos);
    CHECK(json.find("\"role\":\"window\"") != std::string::npos);
    CHECK(json.find("\"role\":\"button\"") != std::string::npos);
    CHECK(json.find("\"bounds\":{\"x\":11,\"y\":17,\"width\":120,\"height\":80}") != std::string::npos);
    CHECK(json.find("say \\\"hi\\\\\\n") != std::string::npos);
    CHECK(json.find("\"actionOwner\":true") != std::string::npos);

    TVPScriptEngine->ExecScript(TJS_W(
        "invalidate button; invalidate panel; invalidate primary; invalidate window;"));
    TVPScriptEngine->Release();
    TVPScriptEngine = nullptr;
    TVPSystemControl = nullptr;
    TVPSystemControlAlive = false;
}
