#include <catch2/catch_test_macros.hpp>
#include <memory>
#include <string>

#include "AccessibilityTree.h"
#include "DebugIntf.h"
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
        "var hiddenLayer = new Layer(window, primary); hiddenLayer.name = 'hidden'; hiddenLayer.visible = false;\n"
        "var a11ySkip = new Layer(window, primary); a11ySkip.name = 'skip'; a11ySkip.a11yHidden = true;\n"
        "var a11ySkipChild = new Layer(window, a11ySkip); a11ySkipChild.name = 'skip_child';\n"
        "var clicks = 0;\n"
        "var focusBtn = new Layer(window, primary); focusBtn.name = 'focus_btn';"
        " focusBtn.hint = 'Confirm'; focusBtn.focusable = true; focusBtn.joinFocusChain = true;"
        " focusBtn.visible = true; focusBtn.onClick = function(x, y) { global.clicks++; };\n"
        "var slider = new Layer(window, primary); slider.name = 'vol_slider'; slider.visible = true;"
        " slider.a11yRole = 'slider'; slider.a11yName = 'Volume'; slider.a11yValue = '50';"
        " slider.a11yDescription = 'Audio volume'; slider.a11yStates = ['adjustable'];"
        " slider.val = 50;"
        " slider.onA11yAction = function(action, arg) {"
        "   if(action == 'increment') { this.val += 5; this.a11yValue = '' + this.val; return true; }"
        "   if(action == 'set_value') { this.val = +arg; this.a11yValue = '' + this.val; return true; }"
        "   return false;"
        " };\n"));

    TVPLayerA11yOptions visibleOnly;
    visibleOnly.includeHidden = false;
    const std::string visibleJson =
        TVPBuildLayerAccessibilityTreeJson(manager, visibleOnly);
    CHECK(visibleJson.find("\"name\":\"hidden\"") == std::string::npos);
    CHECK(visibleJson.find("\"name\":\"skip\"") == std::string::npos);
    CHECK(visibleJson.find("\"name\":\"skip_child\"") == std::string::npos);
    CHECK(visibleJson.find("\"label\":\"Confirm\"") != std::string::npos);
    CHECK(visibleJson.find("\"focusable\":true") != std::string::npos);
    CHECK(visibleJson.find("\"role\":\"slider\"") != std::string::npos);
    CHECK(visibleJson.find("\"a11yValue\":\"50\"") != std::string::npos);
    CHECK(visibleJson.find("\"a11yStates\":[\"adjustable\"]") != std::string::npos);

    std::string err;
    REQUIRE(TVPPerformLayerA11yAction(manager, "layer:focus_btn", "focus", "", err));
    CHECK(manager->GetFocusedLayer() != nullptr);
    const std::string focusedJson =
        TVPBuildLayerAccessibilityTreeJson(manager, visibleOnly);
    CHECK(focusedJson.find("\"focused\":true") != std::string::npos);

    REQUIRE(TVPPerformLayerA11yAction(manager, "focus_btn", "click", "", err));
    tTJSVariant clicksVar;
    TVPScriptEngine->EvalExpression(TJS_W("clicks"), &clicksVar);
    CHECK(clicksVar.AsInteger() == 1);

    REQUIRE(TVPPerformLayerA11yAction(manager, "layer:vol_slider", "increment", "", err));
    REQUIRE(TVPPerformLayerA11yAction(manager, "layer:vol_slider", "set_value", "80", err));
    tTJSVariant sliderVal;
    TVPScriptEngine->EvalExpression(TJS_W("slider.val"), &sliderVal);
    CHECK(sliderVal.AsInteger() == 80);

    // Verify TVPPrettyPrint for primitives, nesting, depth limit, and cycles.
    tTJSVariant nested;
    TVPScriptEngine->EvalExpression(TJS_W("%['a' => [1, 2, 3], 'b' => 'hi']"), &nested);
    CHECK(TVPPrettyPrint(nested, 0, true).AsStdString() == "%[...]");
    const std::string compact = TVPPrettyPrint(nested, 2, true).AsStdString();
    CHECK(compact.find("[1, 2, 3]") != std::string::npos);
    CHECK(compact.find("\"hi\"") != std::string::npos);

    TVPScriptEngine->ExecScript(TJS_W("var cyc = %[]; cyc.self = cyc;\n"));
    tTJSVariant cyc;
    TVPScriptEngine->EvalExpression(TJS_W("cyc"), &cyc);
    CHECK(TVPPrettyPrint(cyc, 4, true).AsStdString().find("(recursion)") != std::string::npos);

    TVPScriptEngine->ExecScript(TJS_W(
        "invalidate slider; invalidate focusBtn; invalidate a11ySkipChild;"
        " invalidate a11ySkip; invalidate hiddenLayer;"
        " invalidate button; invalidate panel; invalidate primary; invalidate window;"));
    TVPScriptEngine->Release();
    TVPScriptEngine = nullptr;
    TVPSystemControl = nullptr;
    TVPSystemControlAlive = false;
}
