#include "HostScriptLoop.h"
#include <exception>
#include <stdexcept>
#include <utility>

#ifndef __EMSCRIPTEN__
// https://github.com/edubart/minicoro at 02dad0f8b7cbb12fe6e216ae7a76db15ca55cd7b
#define MINICORO_IMPL
#define MCO_API static
#define MCO_USE_VMEM_ALLOCATOR
#include "../../external/minicoro/minicoro.h"

namespace {
// The embedded runtime owns one session. Keep execution on the host thread
// so rendering, input and the script VM never run concurrently. Only yield
// at a modal wait or after a complete step, outside the bridge's frame loop.
struct ScriptLoop {
    mco_coro *fiber = nullptr;
    void (*step)() = nullptr;
    std::exception_ptr error;
    bool stopping = false;

    static void run(mco_coro *co) {
        auto &loop = *static_cast<ScriptLoop *>(mco_get_user_data(co));
        while(!loop.stopping) {
            try {
                loop.step();
            } catch(...) {
                loop.error = std::current_exception();
            }
            loop.step = nullptr;
            if(!loop.stopping)
                mco_yield(co);
        }
    }

    void resume() {
        if(mco_resume(fiber) != MCO_SUCCESS)
            throw std::runtime_error("Cannot resume KiriKiri script stack");
        if(error)
            std::rethrow_exception(std::exchange(error, nullptr));
    }
};
ScriptLoop loop;
}

void TVPRunHostScriptStep(void (*step)()) {
    if(!loop.fiber) {
        auto desc = mco_desc_init(ScriptLoop::run, 8 * 1024 * 1024);
        desc.user_data = &loop;
        if(mco_create(&loop.fiber, &desc) != MCO_SUCCESS)
            throw std::runtime_error("Cannot allocate KiriKiri script stack");
    }
    if(mco_running() == loop.fiber) {
        step();
        return;
    }
    // A suspended step owns the next tick, including during startup.
    if(!loop.step)
        loop.step = step;
    loop.resume();
}

bool TVPYieldHostModal() {
    if(loop.stopping) return false;
    if(!loop.fiber || mco_running() != loop.fiber ||
       mco_yield(loop.fiber) != MCO_SUCCESS)
        throw std::runtime_error("Cannot suspend outside a KiriKiri script step");
    return !loop.stopping;
}

void TVPStopHostScriptLoop() {
    if(!loop.fiber) return;
    loop.stopping = true;
    // Unwind any pending window callbacks before releasing the VM and forms.
    if(mco_running() == loop.fiber) return;
    if(mco_status(loop.fiber) == MCO_SUSPENDED)
        mco_resume(loop.fiber);
    mco_destroy(loop.fiber);
    loop = {};
}
#else
// Web builds do not enable Asyncify.
void TVPRunHostScriptStep(void (*step)()) { step(); }
bool TVPYieldHostModal() {
    throw std::runtime_error("Window.showModal requires stack switching");
}
void TVPStopHostScriptLoop() {}
#endif
