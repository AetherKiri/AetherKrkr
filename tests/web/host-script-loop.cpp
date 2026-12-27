// Run with tests/web/host-script-loop.sh. Use a separate Wasm main module
// so the test cannot accidentally depend on Asyncify in the embedding host.
extern "C" int run_step(int stop);

#ifdef SCRIPT_LOOP_SIDE_MODULE
#include "HostScriptLoop.h"
#include <stdexcept>
#include <string>

namespace {
int progress = 0;
int live = 0;

struct Call {
    Call() { ++live; }
    ~Call() { --live; }
};

void nested() {
    Call call;
    ++progress;
    if(!TVPYieldHostModal()) throw std::runtime_error("cancel");
    ++progress;
}

void outer() {
    Call call;
    const std::string saved = "preserve the caller across nested waits";
    ++progress;
    if(!TVPYieldHostModal()) throw std::runtime_error("cancel");
    TVPRunHostScriptStep(nested);
    if(saved != "preserve the caller across nested waits")
        throw std::runtime_error("lost caller");
    ++progress;
}
}

extern "C" int run_step(int stop) {
    if(stop) TVPStopHostScriptLoop();
    else TVPRunHostScriptStep(outer);
    return progress * 10 + live;
}
#else
#include <cstdio>

int main() {
    if(run_step(0) != 11 || run_step(0) != 22 || run_step(0) != 40)
        return 1;
    if(run_step(0) != 51 || run_step(0) != 62 || run_step(1) != 60)
        return 2;
    if(run_step(0) != 71 || run_step(0) != 82 || run_step(0) != 100 ||
       run_step(1) != 100)
        return 3;
    std::puts("ok");
}
#endif
