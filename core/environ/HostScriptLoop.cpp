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
// Godot loads this code as a pthread-enabled Wasm side module. The main
// module does not provide Asyncify. Park the actual script stack on one
// worker and hand execution back to the host at the same yield points as
// native builds. The two threads must never dispatch the VM concurrently.
#include <condition_variable>
#include <mutex>
#include <pthread.h>

namespace {
struct WebScriptLoop {
    pthread_t thread{};
    std::mutex mutex;
    std::condition_variable changed;
    void (*step)() = nullptr;
    std::exception_ptr error;
    bool started = false;
    bool running = false;
    bool stopping = false;

    static void *run(void *data) {
        auto &loop = *static_cast<WebScriptLoop *>(data);
        std::unique_lock<std::mutex> lock(loop.mutex);
        while(!loop.stopping) {
            loop.changed.wait(lock, [&loop] { return loop.running || loop.stopping; });
            if(loop.stopping) break;
            auto invoke = loop.step;
            lock.unlock();
            try {
                invoke();
            } catch(...) {
                loop.error = std::current_exception();
            }
            lock.lock();
            loop.step = nullptr;
            loop.running = false;
            loop.changed.notify_one();
        }
        return nullptr;
    }

    bool wait(std::unique_lock<std::mutex> &lock) {
        running = false;
        changed.notify_one();
        changed.wait(lock, [this] { return running || stopping; });
        return !stopping;
    }

    void start() {
        pthread_attr_t attr;
        if(pthread_attr_init(&attr) != 0)
            throw std::runtime_error("Cannot initialize script thread attributes");
        int result = pthread_attr_setstacksize(&attr, 8 * 1024 * 1024);
        if(!result) result = pthread_create(&thread, &attr, run, this);
        pthread_attr_destroy(&attr);
        if(result) throw std::runtime_error("Cannot create KiriKiri script thread");
        started = true;
    }
};
WebScriptLoop loop;
}

void TVPRunHostScriptStep(void (*step)()) {
    std::unique_lock<std::mutex> lock(loop.mutex);
    if(!loop.started) loop.start();
    if(pthread_equal(pthread_self(), loop.thread)) {
        lock.unlock();
        step();
        return;
    }
    if(!loop.step) loop.step = step;
    loop.running = true;
    loop.changed.notify_one();
    loop.changed.wait(lock, [] { return !loop.running; });
    if(loop.error)
        std::rethrow_exception(std::exchange(loop.error, nullptr));
}

bool TVPYieldHostModal() {
    std::unique_lock<std::mutex> lock(loop.mutex);
    if(!loop.started || !pthread_equal(pthread_self(), loop.thread))
        throw std::runtime_error("Cannot suspend outside a KiriKiri script step");
    return loop.wait(lock);
}

void TVPStopHostScriptLoop() {
    std::unique_lock<std::mutex> lock(loop.mutex);
    if(!loop.started) return;
    loop.stopping = true;
    loop.changed.notify_one();
    lock.unlock();
    pthread_join(loop.thread, nullptr);
    lock.lock();
    loop.started = false;
    loop.stopping = false;
    loop.error = nullptr;
}
#endif
