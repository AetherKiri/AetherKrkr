#include <catch2/catch_test_macros.hpp>

#include "ScriptMgnIntf.h"
#include "SystemIntf.h"
#include "WindowIntf.h"
#include "PluginImpl.h"
#include "XP3Archive.h"
#include "ncbind.hpp"

#include <string>

extern tTJS *TVPScriptEngine;
extern void TVPSetXP3FilterScript(ttstr content);

namespace {
class WindowExRuntime {
public:
    WindowExRuntime() : previousEngine_(TVPScriptEngine) {
        TVPScriptEngine = new tTJS();
        publish(TJS_W("Window"), TVPCreateNativeClass_Window());
        publish(TJS_W("System"), TVPCreateNativeClass_System());
        publish(TJS_W("Scripts"), TVPCreateNativeClass_Scripts());
        publish(TJS_W("Plugins"), TVPCreateNativeClass_Plugins());
        ncbAutoRegister::AllRegist();
    }
    ~WindowExRuntime() {
        TVPUnloadInternalPlugins();
        TVPScriptEngine->Release();
        TVPScriptEngine = previousEngine_;
    }

    tTJSVariant evaluate(const tjs_char *expression) {
        tTJSVariant result;
        TVPScriptEngine->EvalExpression(expression, &result);
        return result;
    }

private:
    void publish(const tjs_char *name, iTJSDispatch2 *object) {
        tTJSVariant value(object);
        object->Release();
        auto *global = TVPScriptEngine->GetGlobalNoAddRef();
        global->PropSet(TJS_MEMBERENSURE, name, nullptr, &value, global);
    }
    tTJS *previousEngine_;
};
} // namespace

TEST_CASE("unloading windowEx restores the engine expression evaluator",
          "[plugin][startup]") {
    WindowExRuntime runtime;
    const auto original = runtime.evaluate(TJS_W("Scripts.eval"));
    for(int cycle = 0; cycle < 3; ++cycle) {
        REQUIRE(ncbAutoRegister::LoadModule(TJS_W("windowEx.dll")));
        CHECK(runtime.evaluate(TJS_W("Scripts.eval")).AsObjectNoAddRef() !=
              original.AsObjectNoAddRef());
        CHECK(runtime.evaluate(TJS_W("Scripts.eval('21 * 2')")).AsInteger() == 42);
        runtime.evaluate(TJS_W("Scripts.setEvalErrorLog(false)"));
        CHECK(runtime.evaluate(TJS_W("Scripts.eval('6 * 7')")).AsInteger() == 42);
        REQUIRE(ncbAutoRegister::UnloadModule(TJS_W("windowEx.dll")));
        CHECK(runtime.evaluate(TJS_W("Scripts.eval")).AsObjectNoAddRef() ==
              original.AsObjectNoAddRef());
        CHECK(runtime.evaluate(TJS_W("Scripts.eval('40 + 2')")).AsInteger() == 42);
        CHECK(ttstr(runtime.evaluate(TJS_W("typeof Scripts.setEvalErrorLog"))) ==
              TJS_W("undefined"));
    }
}

TEST_CASE("startup unlink sweep keeps built-in classes until session teardown",
          "[plugin][startup][motion]") {
    WindowExRuntime runtime;
    runtime.evaluate(TJS_W("Plugins.link('emoteplayer.dll')"));
    runtime.evaluate(TJS_W("Plugins.link('windowEx.dll')"));
    const auto adaptor = runtime.evaluate(TJS_W("Motion.SeparateLayerAdaptor"));
    const auto evaluator = runtime.evaluate(TJS_W("Scripts.eval"));
    REQUIRE(adaptor.Type() == tvtObject);
    REQUIRE(TVPRegisteredPlugins.count(TJS_W("motionplayer.dll")) == 1);
    REQUIRE(TVPRegisteredPlugins.count(TJS_W("emoteplayer.dll")) == 1);

    // KAG startup can enumerate every plug-in after constructing its resource
    // manager. The first actual player may be created many pages later.
    runtime.evaluate(TJS_W(
        "(function() { var list = Plugins.getList();"
        " for (var i = 0; i < list.count; ++i) Plugins.unlink(list[i]); })()"));
    CHECK(runtime.evaluate(TJS_W("Plugins.unlink('plugin/MOTIONPLAYER.DLL')")).AsInteger() == 1);
    CHECK(runtime.evaluate(TJS_W("Motion.SeparateLayerAdaptor")).AsObjectNoAddRef() ==
          adaptor.AsObjectNoAddRef());
    CHECK(runtime.evaluate(TJS_W("Scripts.eval")).AsObjectNoAddRef() ==
          evaluator.AsObjectNoAddRef());
    CHECK(runtime.evaluate(TJS_W("Motion.EmotePlayer")).Type() == tvtObject);
    CHECK(runtime.evaluate(TJS_W("Motion.getD3DAvailable()")).AsInteger() == 1);
    CHECK(runtime.evaluate(TJS_W(
        "Motion.EmotePlayer.TimelinePlayFlagParallel | "
        "Motion.EmotePlayer.TimelinePlayFlagDifference")).AsInteger() == 3);
    CHECK(runtime.evaluate(TJS_W(
        "(function() {"
        " var a = new Motion.SeparateLayerAdaptor(global);"
        " a.absolute = 5001; a.clear(); a.clear();"
        " var order = a.absolute; invalidate a; return order; })()")).AsInteger() == 5001);
    CHECK(runtime.evaluate(TJS_W(
        "(function() {"
        " var m = new Motion.ResourceManager(global, 1024);"
        " var p = new Motion.EmotePlayer(m);"
        " p.setCameraOffset(640, 360); p.tickCount = 1000;"
        " var pos = p.getCameraOffset();"
        " var ok = pos.x == 640 && pos.y == 360 && p.tickCount == 1000;"
        " p.setTimelineBlendRatio('face', 0.25);"
        " ok = ok && p.getTimelineBlendRatio('face') == 0.25;"
        " p.setTimelineBlendRatio('face', 0.75, 8, 1);"
        " ok = ok && p.getTimelineBlendRatio('face') == 0.25;"
        " invalidate p; invalidate m; return ok; })()")).AsInteger() == 1);
    runtime.evaluate(TJS_W("Plugins.link('emoteplayer.dll')"));
    CHECK(runtime.evaluate(TJS_W("Motion.SeparateLayerAdaptor")).AsObjectNoAddRef() ==
          adaptor.AsObjectNoAddRef());

    TVPUnloadInternalPlugins();
    CHECK(TVPRegisteredPlugins.empty());
    CHECK(ttstr(runtime.evaluate(TJS_W("typeof global.Motion"))) == TJS_W("undefined"));
}

TEST_CASE("script unlink keeps active archive decoding until session teardown",
          "[plugin][startup]") {
    WindowExRuntime runtime;
    REQUIRE(ncbAutoRegister::LoadModule(TJS_W("xp3filter.dll")));
    TVPSetXP3FilterScript(TJS_W(
        "Storages.setXP3ArchiveExtractionFilter(function(hash, offset, buffer, length) {"
        " for(var i = 0; i < length; ++i) buffer[i] ^= 0x5a;"
        "});"));
    const auto decoder = TVPXP3ArchiveExtractionFilter;
    REQUIRE(decoder != nullptr);
    CHECK(runtime.evaluate(TJS_W("Plugins.unlink('plugin/XP3FILTER.DLL')")).AsInteger() == 0);
    REQUIRE(TVPXP3ArchiveExtractionFilter == decoder);

    unsigned char buffer[] = {'T' ^ 0x5a, 'J' ^ 0x5a, 'S' ^ 0x5a};
    const ttstr name(TJS_W("title.ks"));
    tTVPXP3ExtractionFilterInfo info(0, buffer, sizeof(buffer), 123, name);
    tTJSVariant context;
    decoder(&info, &context);
    CHECK(std::string(reinterpret_cast<char *>(buffer), sizeof(buffer)) == "TJS");

    // The host can still release the filter between games, and an inactive
    // filter module remains available for ordinary script-driven unloading.
    TVPUnloadInternalPlugins();
    CHECK(TVPXP3ArchiveExtractionFilter == nullptr);
    REQUIRE(ncbAutoRegister::LoadModule(TJS_W("xp3filter.dll")));
    CHECK(TVPXP3ArchiveExtractionFilter == nullptr);
    CHECK(runtime.evaluate(TJS_W("Plugins.unlink('xp3filter.dll')")).AsInteger() == 1);
}

TEST_CASE("win32dialog skips lazy System.inputString property getters",
          "[plugin][startup]") {
    WindowExRuntime runtime;
    struct DialogCleanup {
        ~DialogCleanup() {
            ncbAutoRegister::UnloadModule(TJS_W("win32dialog.dll"));
        }
    } cleanup;
    TVPScriptEngine->ExecScript(TJS_W(
        "var lazyInputGetterCalls = 0;"
        "class LazyInputSystem {"
        " property inputString {"
        "  getter { global.lazyInputGetterCalls++; throw 'missing lazy script'; }"
        " }"
        "}"
        "global.System = new LazyInputSystem();"));
    REQUIRE(ncbAutoRegister::LoadModule(TJS_W("win32dialog.dll")));
    CHECK(runtime.evaluate(TJS_W("lazyInputGetterCalls")).AsInteger() == 0);
    CHECK(ttstr(runtime.evaluate(TJS_W("typeof WIN32Dialog.inputBox"))) ==
          TJS_W("Object"));
}

TEST_CASE("failed windowEx ClassRegist preserves engine Scripts.eval",
          "[plugin][startup]") {
    WindowExRuntime runtime;
    const auto original = runtime.evaluate(TJS_W("Scripts.eval"));
    TVPScriptEngine->ExecScript(TJS_W(
        "property Pad { getter { throw 'pad lookup failed'; } }"));
    CHECK_THROWS(ncbAutoRegister::LoadModule(TJS_W("windowEx.dll")));
    CHECK(runtime.evaluate(TJS_W("Scripts.eval")).AsObjectNoAddRef() ==
          original.AsObjectNoAddRef());
    CHECK(runtime.evaluate(TJS_W("Scripts.eval('40 + 2')")).AsInteger() == 42);
    CHECK(ttstr(runtime.evaluate(TJS_W("typeof Scripts.setEvalErrorLog"))) ==
          TJS_W("undefined"));
}
