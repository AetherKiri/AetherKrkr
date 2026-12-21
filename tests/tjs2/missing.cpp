#include <catch2/catch_test_macros.hpp>

#include "tjs.h"
#include "tjsDebug.h"
#include "tjsError.h"
#include "tjsInterCodeGen.h"
#include "tjsHostDebug.h"

#include <memory>
#include <string>
#include <vector>

namespace {

class MockEnabledGuard {
public:
    explicit MockEnabledGuard(bool enabled)
        : Previous(TJS::TVPIsMockEnabled()) {
        TJS::TVPSetMockEnabled(enabled);
    }

    ~MockEnabledGuard() { TJS::TVPSetMockEnabled(Previous); }

private:
    bool Previous;
};

struct TJSReleaser {
    void operator()(tTJS *engine) const { engine->Release(); }
};

} // namespace

namespace {

struct HostDebugLine {
    std::string source;
    int line;
    std::string context;
    unsigned depth;
};

void CaptureHostDebugLine(const char *source, int line, const char *context,
                          unsigned depth, void *data) {
    static_cast<std::vector<HostDebugLine> *>(data)->push_back(
        { source, line, context, depth });
}

} // namespace

TEST_CASE("TJS host debug hook reports source line transitions") {
    std::unique_ptr<tTJS, TJSReleaser> engine(new tTJS());
    tTJSVariant result;
    std::vector<HostDebugLine> lines;
    TJS::TJSSetHostDebugLineHook(CaptureHostDebugLine, &lines);
    try {
        engine->ExecScript(TJS_W("var first = 1;\n"
                                 "var second = first + 1;\n"
                                 "return second;"),
                           &result, nullptr, TJS_W("agent-lines.tjs"));
    } catch(...) {
        TJS::TJSClearHostDebugLineHook();
        throw;
    }
    TJS::TJSClearHostDebugLineHook();

    CHECK(result.AsInteger() == 2);
    REQUIRE(lines.size() == 3);
    for(size_t i = 0; i < lines.size(); ++i) {
        CHECK(lines[i].source == "agent-lines.tjs");
        CHECK(lines[i].line == static_cast<int>(i + 1));
        CHECK_FALSE(lines[i].context.empty());
        CHECK(lines[i].depth >= 1);
    }
}

namespace {

struct EventDebugCapture {
    bool captured_locals = false;
    bool saw_param = false;
    bool saw_local = false;
    int param_value = 0;
    int local_value = 0;
    size_t max_frames = 0;
    bool saw_inner_frame = false;
    bool saw_outer_frame = false;
    bool saw_break = false;
    bool saw_exception = false;
};

void CaptureHostDebugEvent(TJS::TJSHostDebugEventType event_type,
                           const char * /*source*/, int line,
                           const char *context, unsigned /*depth*/,
                           TJS::tTJSInterCodeContext *ctx,
                           const tTJSVariant * /*exception_value*/,
                           const char * /*exception_message*/, void *data) {
    auto *capture = static_cast<EventDebugCapture *>(data);
    if(event_type == TJS::TJSHostDebugEventType::Break) {
        capture->saw_break = true;
        return;
    }
    if(event_type == TJS::TJSHostDebugEventType::Exception) {
        capture->saw_exception = true;
        return;
    }
    if(context && std::string(context).find("innerDebugFn") != std::string::npos &&
       line == 3 && ctx && !capture->captured_locals) {
        capture->captured_locals = true;
        std::vector<TJS::TJSDebuggerVar> locals;
        TJS::TJSDebuggerGetLocalVariables(ctx->GetDebuggerScopeKey(),
                                          ctx->GetDebuggerRegisterArea(),
                                          locals);
        for(const auto &var : locals) {
            if(var.name == u"argVal") {
                capture->saw_param = true;
                capture->param_value = static_cast<int>(var.value.AsInteger());
            } else if(var.name == u"sum") {
                capture->saw_local = true;
                capture->local_value = static_cast<int>(var.value.AsInteger());
            }
        }
        std::vector<TJS::TJSStackFrame> frames;
        TJS::TJSGetStackTraceFrames(frames);
        capture->max_frames = frames.size();
        for(const auto &frame : frames) {
            if(frame.funcname == u"global.innerDebugFn")
                capture->saw_inner_frame = true;
            if(frame.funcname == u"global.outerDebugFn")
                capture->saw_outer_frame = true;
        }
    }
}

struct StackTracerGuard {
    StackTracerGuard() { TJS::TJSAddRefStackTracer(); }
    ~StackTracerGuard() { TJS::TJSReleaseStackTracer(); }
};

} // namespace

TEST_CASE("TJS debugger exposes locals, multi-frame stacks, break, and throw") {
    StackTracerGuard tracer;
    std::unique_ptr<tTJS, TJSReleaser> engine(new tTJS());
    EventDebugCapture capture;
    TJS::TJSSetHostDebugEventHook(CaptureHostDebugEvent, &capture);
    try {
        tTJSVariant result;
        engine->ExecScript(TJS_W("function innerDebugFn(argVal) {\n"
                                 "  var sum = argVal + 10;\n"
                                 "  return sum;\n"
                                 "}\n"
                                 "function outerDebugFn(v) {\n"
                                 "  return innerDebugFn(v);\n"
                                 "}\n"
                                 "debugger;\n"
                                 "return outerDebugFn(7);\n"),
                           &result, nullptr, TJS_W("agent-debug.tjs"));
        CHECK(result.AsInteger() == 17);
        CHECK_THROWS(engine->ExecScript(TJS_W("throw 'boom';\n"), nullptr,
                                        nullptr, TJS_W("agent-throw.tjs")));
    } catch(...) {
        TJS::TJSClearHostDebugEventHook();
        throw;
    }
    TJS::TJSClearHostDebugEventHook();

    CHECK(capture.captured_locals);
    CHECK(capture.saw_param);
    CHECK(capture.param_value == 7);
    CHECK(capture.saw_local);
    CHECK(capture.local_value == 17);
    CHECK(capture.max_frames >= 2);
    CHECK(capture.saw_inner_frame);
    CHECK(capture.saw_outer_frame);
    CHECK(capture.saw_break);
    CHECK(capture.saw_exception);
}

TEST_CASE("TJS missing dispatch is independent of compatibility mocks") {
    std::unique_ptr<tTJS, TJSReleaser> engine(new tTJS());
    tTJSVariant proxy;
    REQUIRE_NOTHROW(engine->EvalExpression(
        TJS_W("(function() {"
              "  var proxy = %[];"
              "  proxy.forwardedWriteResult = 0;"
              "  proxy.missing = function(set, name, value) {"
              "    if(set && name == 'forwardedWrite') {"
              "      this.forwardedWriteResult = *value;"
              "      return true;"
              "    }"
              "    if(set) return false;"
              "    if(name == 'forwardedValue') {"
              "      *value = 73;"
              "      return true;"
              "    }"
              "    if(name == 'forwardedCall') {"
              "      *value = function(arg) { return arg + 1; };"
              "      return true;"
              "    }"
              "    return false;"
              "  };"
              "  return proxy;"
              "})()"),
        &proxy));
    REQUIRE(proxy.Type() == tvtObject);

    iTJSDispatch2 *dispatch = proxy.AsObjectNoAddRef();
    REQUIRE(dispatch != nullptr);
    tTJSVariant missing_name(TJS_W("missing"));
    REQUIRE(TJS_SUCCEEDED(dispatch->ClassInstanceInfo(
        TJS_CII_SET_MISSING, 0, &missing_name)));

    MockEnabledGuard mock_disabled(false);

    tTJSVariant value;
    REQUIRE(TJS_SUCCEEDED(dispatch->PropGet(
        0, TJS_W("forwardedValue"), nullptr, &value, dispatch)));
    CHECK(value.AsInteger() == 73);

    tTJSVariant write_value(19);
    REQUIRE(TJS_SUCCEEDED(dispatch->PropSet(
        0, TJS_W("forwardedWrite"), nullptr, &write_value, dispatch)));
    tTJSVariant write_result;
    REQUIRE(TJS_SUCCEEDED(dispatch->PropGet(
        0, TJS_W("forwardedWriteResult"), nullptr, &write_result,
        dispatch)));
    CHECK(write_result.AsInteger() == 19);

    tTJSVariant argument(41);
    tTJSVariant *arguments[] = { &argument };
    tTJSVariant call_result;
    REQUIRE(TJS_SUCCEEDED(dispatch->FuncCall(
        0, TJS_W("forwardedCall"), nullptr, &call_result, 1, arguments,
        dispatch)));
    CHECK(call_result.AsInteger() == 42);
}

TEST_CASE("KAG layer type conversion accepts integer enum values") {
    std::unique_ptr<tTJS, TJSReleaser> engine(new tTJS());
    tTJSVariant result;

    REQUIRE_NOTHROW(engine->ExecScript(
        TJS_W("function convLayerType(value) { return value.type; }\n"
              "return convLayerType(3);"),
        &result, nullptr, TJS_W("world.tjs")));
    CHECK(result.AsInteger() == 3);
}

TEST_CASE("integer pseudo-property remains scoped to KAG layer conversion") {
    std::unique_ptr<tTJS, TJSReleaser> engine(new tTJS());
    tTJSVariant result;

    REQUIRE_THROWS(engine->ExecScript(
        TJS_W("function readType(value) { return value.type; }\n"
              "return readType(3);"),
        &result, nullptr, TJS_W("world.tjs")));
    REQUIRE_THROWS(engine->ExecScript(
        TJS_W("function convLayerType(value) { return value.type; }\n"
              "return convLayerType(29);"),
        &result, nullptr, TJS_W("world.tjs")));
}

TEST_CASE(
    "exceptions from cached expression functions survive orphaned source blocks") {
    std::unique_ptr<tTJS, TJSReleaser> engine(new tTJS());
    tTJSVariant function;

    REQUIRE_NOTHROW(engine->EvalExpression(
        TJS_W("(function() { return 1; })"),
        &function));
    REQUIRE(function.Type() == tvtObject);

    tTJSVariantClosure closure = function.AsObjectClosureNoAddRef();
    REQUIRE(closure.Object != nullptr);
    auto *context = dynamic_cast<TJS::tTJSInterCodeContext *>(closure.Object);
    REQUIRE(context != nullptr);
    engine->CompactScriptCache(3);
    REQUIRE(context->GetBlock() == nullptr);
    try {
        TJS::TJS_eTJSScriptError(TJS_W("orphaned source"), context, 0);
        FAIL("the script error helper did not throw");
    } catch(const TJS::eTJSScriptError &error) {
        CHECK(error.GetBlockNoAddRef() == nullptr);
        CHECK(TJS_strlen(error.GetBlockName()) == 0);
        CHECK(error.GetSourceLine() == 0);
    }
}

TEST_CASE("TJS strings support prefix and suffix checks") {
    std::unique_ptr<tTJS, TJSReleaser> engine(new tTJS());
    tTJSVariant result;

    REQUIRE_NOTHROW(engine->EvalExpression(
        TJS_W("'scenario/start.ks'.startsWith('scenario/')"), &result));
    CHECK(result.AsInteger() == 1);
    REQUIRE_NOTHROW(engine->EvalExpression(TJS_W("''.startsWith('')"),
                                            &result));
    CHECK(result.AsInteger() == 1);
    REQUIRE_NOTHROW(engine->EvalExpression(
        TJS_W("'scenario/start.ks'.startsWith('start')"), &result));
    CHECK(result.AsInteger() == 0);
    REQUIRE_NOTHROW(engine->EvalExpression(
        TJS_W("'scenario/start.ks'.endsWith('.ks')"), &result));
    CHECK(result.AsInteger() == 1);
    REQUIRE_NOTHROW(engine->EvalExpression(
        TJS_W("'scenario/start.ks'.endsWith('.tjs')"), &result));
    CHECK(result.AsInteger() == 0);
    REQUIRE_NOTHROW(
        engine->EvalExpression(TJS_W("''.endsWith('')"), &result));
    CHECK(result.AsInteger() == 1);
}

TEST_CASE("TJS arrays support membership checks") {
    std::unique_ptr<tTJS, TJSReleaser> engine(new tTJS());
    tTJSVariant result;

    REQUIRE_NOTHROW(engine->EvalExpression(
        TJS_W("(const)[1, 2, 3].includes(2)"), &result));
    CHECK(result.AsInteger() == 1);
    REQUIRE_NOTHROW(engine->EvalExpression(
        TJS_W("(const)[1, 2, 3].includes(4)"), &result));
    CHECK(result.AsInteger() == 0);
    REQUIRE_NOTHROW(engine->EvalExpression(
        TJS_W("(const)[1, 2, 3].includes(1, 1)"), &result));
    CHECK(result.AsInteger() == 0);
    REQUIRE_NOTHROW(engine->EvalExpression(
        TJS_W("(const)[1, 2, 3].includes(3, -1)"), &result));
    CHECK(result.AsInteger() == 1);
}

TEST_CASE("TJS in operator checks object members") {
    STATIC_REQUIRE(TJS::VM_CHKIN == 128);
    std::unique_ptr<tTJS, TJSReleaser> engine(new tTJS());
    tTJSVariant result;

    REQUIRE_NOTHROW(engine->EvalExpression(
        TJS_W("'attribute' in %[ 'attribute' => 1 ]"), &result));
    CHECK(result.AsInteger() == 1);
    REQUIRE_NOTHROW(engine->EvalExpression(
        TJS_W("'missing' in %[ 'attribute' => 1 ]"), &result));
    CHECK(result.AsInteger() == 0);
}

TEST_CASE("TJS dictionary static helpers expose keys, values, and count") {
    std::unique_ptr<tTJS, TJSReleaser> engine(new tTJS());
    tTJSVariant result;

    REQUIRE_NOTHROW(engine->EvalExpression(
        TJS_W("(function() {"
              "  var dictionary = %[ 'z' => 3, 'a' => 1, 'm' => 2 ];"
              "  var keys = Dictionary.keys(dictionary);"
              "  var values = Dictionary.values(dictionary);"
              "  values.sort();"
              "  return keys.join(',') + ':' + values.join(',') + ':' + "
              "Dictionary.getCount(dictionary);"
              "})()"),
        &result));
    CHECK(ttstr(result) == TJS_W("a,m,z:1,2,3:3"));

    REQUIRE_NOTHROW(engine->EvalExpression(
        TJS_W("Dictionary.values(%[ 'akira' => 'cg_akira_01a' ])"
              ".includes('cg_akira_01a')"),
        &result));
    CHECK(result.AsInteger() == 1);
}
