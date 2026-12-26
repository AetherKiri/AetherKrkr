#include <catch2/catch_test_macros.hpp>

#include "ScriptMgnIntf.h"
#include "KagScenePrefetch.h"
#include "motionplayer/ScenePreparation.h"
#include <chrono>
#include "tjs.h"

namespace {

class ScriptEngineOwner {
public:
    ScriptEngineOwner() : engine_(new tTJS()) {}
    ~ScriptEngineOwner() { engine_->Release(); }

    tTJS *operator->() const { return engine_; }

private:
    tTJS *engine_;
};

tjs_int evaluateInteger(tTJS *engine, const tjs_char *expression) {
    tTJSVariant result;
    engine->EvalExpression(expression, &result);
    return result.AsInteger();
}

ttstr evaluateString(tTJS *engine, const tjs_char *expression) {
    tTJSVariant result;
    engine->EvalExpression(expression, &result);
    return ttstr(result);
}

} // namespace

TEST_CASE("KAG load guard falls back only when a wrapper swallows the load") {
    SECTION("delegated loads execute exactly once") {
        ScriptEngineOwner engine;
        engine->ExecScript(TJS_W(
            "var nativeSerial = 0, nativeCalls = 0, wrappedCalls = 0;\n"
            "var Scripts = %[\n"
            "  getStorageExecutionSerial: function() { return global.nativeSerial; },\n"
            "  execStorageNative: function(storage) { global.nativeCalls++; global.nativeSerial++; }\n"
            "];\n"
            "function KAGLoadScript(storage) { wrappedCalls++; nativeSerial++; }\n"));
        engine->ExecScript(TVPGetKagLoadContractGuardScript());
        engine->ExecScript(TJS_W("KAGLoadScript(\"EditLayer.tjs\");"));

        CHECK(evaluateInteger(engine.operator->(), TJS_W("wrappedCalls")) == 1);
        CHECK(evaluateInteger(engine.operator->(), TJS_W("nativeCalls")) == 0);
    }

    SECTION("swallowed loads fall back once and preserve extra arguments") {
        ScriptEngineOwner engine;
        engine->ExecScript(TJS_W(
            "var nativeSerial = 0, nativeCalls = 0, wrappedCalls = 0;\n"
            "var wrappedMode = \"\", nativeMode = \"\";\n"
            "var Scripts = %[\n"
            "  getStorageExecutionSerial: function() { return global.nativeSerial; },\n"
            "  execStorageNative: function(storage, mode) { global.nativeCalls++; global.nativeMode = mode; global.nativeSerial++; }\n"
            "];\n"
            "function KAGLoadScript(storage, mode) { wrappedCalls++; wrappedMode = mode; }\n"));
        engine->ExecScript(TVPGetKagLoadContractGuardScript());
        CHECK(evaluateString(engine.operator->(),
                             TJS_W("typeof global.__aetherKiriOriginalKAGLoadScript")) ==
              TJS_W("Object"));
        engine->ExecScript(
            TJS_W("KAGLoadScript(\"EditLayer.tjs\", \"utf-8\");"));

        CHECK(evaluateInteger(engine.operator->(), TJS_W("wrappedCalls")) == 1);
        CHECK(evaluateInteger(engine.operator->(), TJS_W("nativeCalls")) == 1);

        tTJSVariant mode;
        engine->EvalExpression(TJS_W("nativeMode"), &mode);
        CHECK(ttstr(mode) == TJS_W("utf-8"));
    }

    SECTION("empty storage is not synthesized") {
        ScriptEngineOwner engine;
        engine->ExecScript(TJS_W(
            "var nativeSerial = 0, nativeCalls = 0;\n"
            "var Scripts = %[\n"
            "  getStorageExecutionSerial: function() { return global.nativeSerial; },\n"
            "  execStorageNative: function(storage) { global.nativeCalls++; global.nativeSerial++; }\n"
            "];\n"
            "function KAGLoadScript(storage) {}\n"));
        engine->ExecScript(TVPGetKagLoadContractGuardScript());
        engine->ExecScript(TJS_W("KAGLoadScript(\"\");"));

        CHECK(evaluateInteger(engine.operator->(), TJS_W("nativeCalls")) == 0);
    }
}

TEST_CASE("late patches preserve registered load hooks") {
    ScriptEngineOwner engine;
    engine->ExecScript(TJS_W(
        "var loadTrigger = %[instance: %[loadHooks: new Dictionary()]];\n"
        "loadTrigger.instance.loadHooks.continueHook =\n"
        "  \"registered-before-patch\";\n"
        "loadTrigger.instance.loadHooks.sharedHook =\n"
        "  \"runtime-registration\";\n"));

    tTJSVariant savedHooks;
    engine->EvalExpression(TVPGetPatchRuntimeRegistryExpression(), &savedHooks);
    engine->ExecScript(TJS_W(
        "loadTrigger = %[instance: %[loadHooks: new Dictionary()]];\n"
        "loadTrigger.instance.loadHooks.patchHook =\n"
        "  \"registered-by-patch\";\n"
        "loadTrigger.instance.loadHooks.sharedHook = \"patch-default\";\n"));
    tTJSVariant replacementHooks;
    engine->EvalExpression(TVPGetPatchRuntimeRegistryExpression(),
                           &replacementHooks);
    REQUIRE(TVPMergeObjectMembers(replacementHooks.AsObjectNoAddRef(),
                                  savedHooks.AsObjectNoAddRef()));

    CHECK(evaluateString(engine.operator->(),
                         TJS_W("loadTrigger.instance.loadHooks.continueHook")) ==
          TJS_W("registered-before-patch"));
    CHECK(evaluateString(engine.operator->(),
                         TJS_W("loadTrigger.instance.loadHooks.patchHook")) ==
          TJS_W("registered-by-patch"));
    CHECK(evaluateString(engine.operator->(),
                         TJS_W("loadTrigger.instance.loadHooks.sharedHook")) ==
          TJS_W("runtime-registration"));
}

TEST_CASE("late function patches inherit only members they omit") {
    ScriptEngineOwner engine;
    engine->ExecScript(TJS_W(
        "function originalFunction() {}\n"
        "originalFunction.originalOnly = function() {\n"
        "  return \"from-original\";\n"
        "};\n"
        "originalFunction.shared = function() {\n"
        "  return \"original-shared\";\n"
        "};\n"
        "function replacementFunction() {}\n"
        "replacementFunction.patchOnly = \"from-patch\";\n"
        "replacementFunction.shared = function() {\n"
        "  return \"patch-shared\";\n"
        "};\n"));

    tTJSVariant original;
    tTJSVariant replacement;
    engine->EvalExpression(TJS_W("originalFunction"), &original);
    engine->EvalExpression(TJS_W("replacementFunction"), &replacement);
    REQUIRE(TVPMergeMissingObjectMembers(replacement.AsObjectNoAddRef(),
                                         original.AsObjectNoAddRef()));

    CHECK(evaluateString(
              engine.operator->(),
              TJS_W("replacementFunction.originalOnly()")) ==
          TJS_W("from-original"));
    CHECK(evaluateString(engine.operator->(),
                         TJS_W("replacementFunction.patchOnly")) ==
          TJS_W("from-patch"));
    CHECK(evaluateString(engine.operator->(),
                         TJS_W("replacementFunction.shared()")) ==
          TJS_W("patch-shared"));
}

TEST_CASE("late class patches inherit only members they omit") {
    ScriptEngineOwner engine;
    engine->ExecScript(TJS_W(
        "class OriginalClass {\n"
        "  function originalOnly() { return \"from-original\"; }\n"
        "  function helper() { return \"restored-helper\"; }\n"
        "  function shared() { return \"original-shared\"; }\n"
        "}\n"
        "class ReplacementClass {\n"
        "  function patchOnly() { return \"from-patch\"; }\n"
        "  function callHelper() { return helper(); }\n"
        "  function shared() { return \"patch-shared\"; }\n"
        "}\n"));

    tTJSVariant original;
    tTJSVariant replacement;
    engine->EvalExpression(TJS_W("OriginalClass"), &original);
    engine->EvalExpression(TJS_W("ReplacementClass"), &replacement);
    REQUIRE(original.AsObjectClosureNoAddRef().IsInstanceOf(
                0, nullptr, nullptr, TJS_W("Class"), nullptr) == TJS_S_TRUE);
    REQUIRE(replacement.AsObjectClosureNoAddRef().IsInstanceOf(
                0, nullptr, nullptr, TJS_W("Class"), nullptr) == TJS_S_TRUE);
    REQUIRE(TVPMergeMissingObjectMembers(replacement.AsObjectNoAddRef(),
                                         original.AsObjectNoAddRef()));

    CHECK(evaluateString(
              engine.operator->(),
              TJS_W("(new ReplacementClass()).originalOnly()")) ==
          TJS_W("from-original"));
    CHECK(evaluateString(engine.operator->(),
                         TJS_W("(new ReplacementClass()).patchOnly()")) ==
          TJS_W("from-patch"));
    CHECK(evaluateString(engine.operator->(),
                         TJS_W("(new ReplacementClass()).callHelper()")) ==
          TJS_W("restored-helper"));
    CHECK(evaluateString(engine.operator->(),
                         TJS_W("(new ReplacementClass()).shared()")) ==
          TJS_W("patch-shared"));
}

TEST_CASE("late patches recover a skipped load trigger singleton") {
    ScriptEngineOwner engine;
    engine->ExecScript(TJS_W(
        "class loadTrigger {\n"
        "  var loadHooks = new Dictionary();\n"
        "  function marker() { return \"original\"; }\n"
        "}\n"
        "loadTrigger.instance = new loadTrigger();\n"
        "loadTrigger.instance.loadHooks.continueHook = \"registered\";\n"));

    tTJSVariant savedHooks;
    engine->EvalExpression(TVPGetPatchRuntimeRegistryExpression(),
                           &savedHooks);
    engine->ExecScript(TJS_W(
        "class loadTrigger {\n"
        "  var loadHooks = new Dictionary();\n"
        "  function marker() { return \"replacement\"; }\n"
        "}\n"));

    CHECK(evaluateString(engine.operator->(),
                         TJS_W("typeof loadTrigger.instance")) ==
          TJS_W("undefined"));
    engine->ExecScript(TVPGetPatchRuntimeInstanceRecoveryScript());

    tTJSVariant replacementHooks;
    engine->EvalExpression(TVPGetPatchRuntimeRegistryExpression(),
                           &replacementHooks);
    REQUIRE(TVPMergeObjectMembers(replacementHooks.AsObjectNoAddRef(),
                                  savedHooks.AsObjectNoAddRef()));
    CHECK(evaluateString(engine.operator->(),
                         TJS_W("loadTrigger.instance.marker()")) ==
          TJS_W("replacement"));
    CHECK(evaluateString(
              engine.operator->(),
              TJS_W("loadTrigger.instance.loadHooks.continueHook")) ==
          TJS_W("registered"));
}

TEST_CASE("patch prerequisites persist globally across script blocks") {
    ScriptEngineOwner engine;

    engine->ExecScript(TVPGetStartupPatchPrerequisitesScript());
    CHECK(evaluateString(engine.operator->(),
                         TJS_W("typeof global.kagHookEntries")) ==
          TJS_W("Object"));
    CHECK(evaluateString(engine.operator->(),
                         TJS_W("typeof global.afterInitCallback")) ==
          TJS_W("Object"));

    engine->ExecScript(TJS_W(
        "global.kagHookEntries.add(123);\n"
        "global.KAGWindow = %[];\n"));
    engine->ExecScript(TVPGetStartupPatchPrerequisitesScript());
    engine->ExecScript(TVPGetPatchWindowPrerequisitesScript());

    CHECK(evaluateInteger(engine.operator->(),
                          TJS_W("global.kagHookEntries.count")) == 1);
    CHECK(evaluateInteger(engine.operator->(),
                          TJS_W("global.KAGWindow.kagHookEntries[0]")) ==
          123);
    CHECK(evaluateInteger(engine.operator->(),
                          TJS_W("global.KAGWindow.COMMAND_WAIT")) == 2);
}

TEST_CASE("root patch configuration selects framework branches before startup",
          "[script][startup-patch]") {
    ScriptEngineOwner engine;
    ttstr patch(TJS_W(
        "// compatibility settings\r\n"
        "/* outer /* @set(ignored = 1) */ comment */\r\n"
        "@set (portable = 1)\r\n"
        "@set (layout = (2 + 3) * 4)\r\n"
        "var frameworkReady = true;\r\n"));
    const ttstr prefix = TVPGetStartupPatchPreprocessorPrefix(patch);
    REQUIRE_FALSE(prefix.IsEmpty());
    REQUIRE_NOTHROW(engine->ExecScript(prefix.c_str()));
    CHECK(engine->GetPPValue(TJS_W("portable")) == 1);
    CHECK(engine->GetPPValue(TJS_W("layout")) == 20);
    CHECK(engine->GetPPValue(TJS_W("ignored")) == 0);
    CHECK(evaluateString(engine.operator->(),
                         TJS_W("typeof global.frameworkReady")) ==
          TJS_W("undefined"));
    engine->ExecScript(TJS_W(
        "@if (portable)\nvar selectedBitmap = 42;\n@endif\n"
        "@if (!portable)\nthrow 'wrong framework branch';\n@endif\n"));
    CHECK(evaluateInteger(engine.operator->(), TJS_W("selectedBitmap")) == 42);
    REQUIRE(TVPMaskStartupPatchPreprocessorPrefix(patch, prefix));
    engine->ExecScript(patch.c_str());
    CHECK(evaluateInteger(engine.operator->(), TJS_W("frameworkReady")) == 1);
}

TEST_CASE("early root patch configuration runs once and preserves source lines",
          "[script][startup-patch]") {
    ScriptEngineOwner engine;
    ttstr patch(TJS_W(
        "/* configuration */\r\n@set (count = count + 1)\r\n"
        "var bodyCalls = 1;\n@set (late = 7)\n"));
    const ttstr original(patch);
    const ttstr prefix = TVPGetStartupPatchPreprocessorPrefix(patch);
    engine->ExecScript(prefix.c_str());
    CHECK(engine->GetPPValue(TJS_W("count")) == 1);
    CHECK(engine->GetPPValue(TJS_W("late")) == 0);
    REQUIRE(TVPMaskStartupPatchPreprocessorPrefix(patch, prefix));
    CHECK(patch.GetLen() == original.GetLen());
    for(tjs_int index = 0; index < original.GetLen(); ++index) {
        if(original[index] == TJS_W('\r') || original[index] == TJS_W('\n'))
            CHECK(patch[index] == original[index]);
    }
    engine->ExecScript(patch.c_str());
    CHECK(engine->GetPPValue(TJS_W("count")) == 1);
    CHECK(engine->GetPPValue(TJS_W("late")) == 7);
    CHECK(evaluateInteger(engine.operator->(), TJS_W("bodyCalls")) == 1);
    ttstr changed(TJS_W("@set(other = 1)\nvar bodyCalls = 2;"));
    CHECK_FALSE(TVPMaskStartupPatchPreprocessorPrefix(changed, prefix));
}

TEST_CASE("root patch configuration does not scan into executable code",
          "[script][startup-patch]") {
    for(const auto *script : {
            TJS_W("// @set(hidden = 1)\nvar x = 1;"),
            TJS_W("var x = '@set(hidden = 1)';"),
            TJS_W("@if (later)\n@set(hidden = 1)\n@endif"),
            TJS_W("function configure() { @set(hidden = 1) }"),
            TJS_W("@setting = 1;"),
            TJS_W("@set(unclosed = (1 + 2)"),
            TJS_W("/* unclosed @set(hidden = 1)") }) {
        CHECK(TVPGetStartupPatchPreprocessorPrefix(script).IsEmpty());
    }
}

TEST_CASE("KAG wait repair respects a transition already in progress",
          "[kag][transition]") {
    ScriptEngineOwner engine;
    engine->ExecScript(TJS_W(
        "var Scripts = void, signals = 0;"
        "var kag = %[inTransition:1, conductor:%["
        "  status:2, mWait:2, waitAll:%[trans:1],"
        "  pendings:[%[tagname:'envupdate', update:[]]],"
        "  trigger:function(key) { if(key == 'trans') global.signals++; }"
        "]];"));
    engine->ExecScript(TVPGetKagNoTransWaitRepairScript());
    const auto repair = [&] {
        return evaluateInteger(engine.operator->(),
                               TJS_W("AetherKiriRepairNoTransWait()"));
    };
    CHECK(repair() == 0);
    CHECK(evaluateInteger(engine.operator->(), TJS_W("signals")) == 0);
    engine->ExecScript(TJS_W("kag.inTransition = 0;"));
    CHECK(repair() == 1);
    CHECK(evaluateInteger(engine.operator->(), TJS_W("signals")) == 1);
    engine->ExecScript(TJS_W("kag.conductor.pendings[0].trans = %[time:500];"));
    CHECK(repair() == 0);
}

TEST_CASE("KAG scene prefetch reads only the next linear animated update",
          "[kag][prefetch]") {
    ScriptEngineOwner engine;
    engine->ExecScript(TJS_W(R"tjs(
        var waits = 0, plays = 0, pending = 0;
        var kag = %[skipMode:0, waitTime:function(ms,skip,raw) { global.waits++; }];
        var uselzfs = 1, requests = [], calls = 0, guard;
        var Motion = %[scenePending:function() { return global.pending; },
                      prefetchScene:function(items, ready, index) {
            global.requests.add(items);
            global.guard = ready;
        }];
        class KAGWorldPlugin {
            var kag = global.kag;
            function sceneplay(tag) { global.plays++; return tag; }
            var enableMotionAnimEffect = true;
            var player = %[working:1, cur:0, scenario:%[lines:[]]];
            function addTag(name, obj) { global.calls++; return obj; }
        }
        function redraw(file, options=void) {
            return %[redraw:%[imageFile:%[file:file,options:options]]];
        }
        var update = ["envupdate","update",[
            ["new","layer","character"], redraw("stage"), redraw("stage"),
            redraw("a.psb", %[timelines:[]]), redraw("a.psb", %[timelines:[]]),
            redraw("b.psb", %[variables:%[]]), redraw("c.psb", %[variables:%[]]),
            redraw("index.psb"), redraw("https://example.invalid/layer.png")
        ]];
    )tjs"));
    engine->ExecScript(TVPGetKagScenePrefetchScript());
    engine->ExecScript(TVPGetKagScenePrefetchScript());
    engine->ExecScript(TJS_W(
        "var world = new KAGWorldPlugin();"
        "world.player.scenario.lines = [[1, 2], ['startline'], update];"
        "world.addTag('msg', 1);"
        "var forwarded = world.addTag('p', 42);"));
    CHECK(evaluateInteger(engine.operator->(), TJS_W("calls")) == 2);
    CHECK(evaluateInteger(engine.operator->(), TJS_W("forwarded")) == 42);
    REQUIRE(evaluateInteger(engine.operator->(), TJS_W("requests.count")) == 1);
    CHECK(evaluateString(engine.operator->(), TJS_W("requests[0].join(',')")) ==
          TJS_W("stage,lzfs://./a.psb,lzfs://./b.psb"));
    CHECK(evaluateInteger(engine.operator->(), TJS_W("world.player.cur")) == 0);
    CHECK(evaluateInteger(engine.operator->(), TJS_W("guard()")) == 1);
    engine->ExecScript(TJS_W("world.player.cur = 2;"));
    CHECK(evaluateInteger(engine.operator->(), TJS_W("guard()")) == 2);
    engine->ExecScript(TJS_W("world.player.cur++;"));
    CHECK(evaluateInteger(engine.operator->(), TJS_W("guard()")) == -1);
    engine->ExecScript(TJS_W("world.player.cur = 0;"));

    engine->ExecScript(TJS_W(
        "world.player.scenario.lines = [['jump'], update]; world.addTag('p');"
        "world.player.scenario.lines = [update]; kag.skipMode = 1; world.addTag('p');"
        "kag.skipMode = 0; world.enableMotionAnimEffect = 0; world.addTag('p');"));
    REQUIRE(evaluateInteger(engine.operator->(), TJS_W("requests.count")) == 4);
    for(const auto *expr : {TJS_W("requests[1].count"),
                            TJS_W("requests[2].count"),
                            TJS_W("requests[3].count")})
        CHECK(evaluateInteger(engine.operator->(), expr) == 0);

    engine->ExecScript(TJS_W(R"tjs(
        world.enableMotionAnimEffect = 1;
        world.player.scenario.lines = [
            ["envupdate", "update", [], "trans", %[]],
            "cg_sample", [2,1], ["startline"], ["delayrun","label","envupdate"],
            1, [3,1], ["startline"], update
        ];
        world.player.cur = 1;
        world.addTag("envupdate");
    )tjs"));
    REQUIRE(evaluateInteger(engine.operator->(), TJS_W("requests.count")) == 5);
    CHECK(evaluateInteger(engine.operator->(), TJS_W("requests[4].count")) == 3);
    engine->ExecScript(TJS_W("world.player.cur=8; pending=1;"));
    CHECK(evaluateInteger(engine.operator->(), TJS_W("guard()")) == 2);
    CHECK(evaluateInteger(engine.operator->(), TJS_W("world.sceneplay(17)")) == -3);
    CHECK(evaluateInteger(engine.operator->(), TJS_W("waits")) == 1);
    CHECK(evaluateInteger(engine.operator->(), TJS_W("plays")) == 0);
    engine->ExecScript(TJS_W("pending=0;"));
    CHECK(evaluateInteger(engine.operator->(), TJS_W("world.sceneplay(17)")) == 17);
    CHECK(evaluateInteger(engine.operator->(), TJS_W("plays")) == 1);
    engine->ExecScript(TJS_W("world.player.scenario = %[lines:[]];"));
    CHECK(evaluateInteger(engine.operator->(), TJS_W("guard()")) == -1);
}

TEST_CASE("Motion preparation publishes on the owner and cancels without a final pump",
          "[motion][prefetch]") {
    using motion::detail::ScenePreparation;
    const auto owner = std::this_thread::get_id();
    bool onOwner = false, onWorker = false, ready = false;
    {
        ScenePreparation task;
        task.start([&] {
            onWorker = std::this_thread::get_id() != owner && ScenePreparation::onWorker();
            ready = ScenePreparation::onOwner([&] {
                onOwner = std::this_thread::get_id() == owner && !ScenePreparation::onWorker();
                return true;
            });
        });
        const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(2);
        while(!task.done() && std::chrono::steady_clock::now() < until) {
            task.pump();
            std::this_thread::yield();
        }
        REQUIRE(task.done());
        CHECK_FALSE(task.aborted());
    }
    CHECK(onOwner);
    CHECK(onWorker);
    CHECK(ready);
    {
        ScenePreparation task;
        task.start([&] {
            ready = ScenePreparation::onOwner([] { return true; });
        });
        task.cancel();
    }
    CHECK_FALSE(ready);
}
