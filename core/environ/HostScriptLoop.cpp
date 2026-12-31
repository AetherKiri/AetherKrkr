#include "HostScriptLoop.h"
#include <exception>
#include <stdexcept>
#include <utility>

#if !defined(__EMSCRIPTEN__) && !defined(__ANDROID__) && \
    !defined(KRKR_USE_PTHREAD_SCRIPT_LOOP)
// https://github.com/edubart/minicoro at 02dad0f8b7cbb12fe6e216ae7a76db15ca55cd7b
#define MINICORO_IMPL
#define MCO_API static
#define MCO_USE_VMEM_ALLOCATOR
#include "../../external/minicoro/minicoro.h"

namespace {
// An async startup step can yield on the loader and resume on the owner.
// If Clang inlines mco_yield into the loop it can keep the loader's TLS
// address across the stack switch. Each yield must clear the *current*
// thread's running coroutine, or the next tick skips the script stack.
MCO_NO_INLINE mco_result yieldScript(mco_coro *co) {
    return mco_yield(co);
}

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
                yieldScript(co);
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
       yieldScript(loop.fiber) != MCO_SUCCESS)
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
// Android opens a game on a temporary thread before the owner takes over.
// A suspended native stack can retain pointers into the first thread's TLS,
// and ART requires Java calls to use a registered thread stack. Keep TJS on
// one pthread, as on Web where the host does not provide Asyncify. Only the
// host or the script thread may dispatch the VM at a time.
#include <condition_variable>
#include <functional>
#include <mutex>
#include <pthread.h>

namespace {
struct HostRequest {
    const std::function<void()> &operation;
    std::exception_ptr error;
};

struct ThreadedScriptLoop {
    pthread_t thread{};
    std::mutex mutex;
    std::condition_variable changed;
    void (*step)() = nullptr;
    std::exception_ptr error;
    HostRequest *request = nullptr;
    bool started = false;
    bool running = false;
    bool stopping = false;

    static void *run(void *data) {
        auto &loop = *static_cast<ThreadedScriptLoop *>(data);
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

    void waitForScript(std::unique_lock<std::mutex> &lock) {
        // A script may need a synchronous render operation before it can
        // yield. Service it here without advancing a frame or reentering TJS.
        while(running) {
            changed.wait(lock, [this] { return !running || request; });
            if(!request) break;
            auto &call = *request;
            lock.unlock();
            try {
                call.operation();
            } catch(...) {
                call.error = std::current_exception();
            }
            lock.lock();
            request = nullptr;
            changed.notify_one();
        }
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
ThreadedScriptLoop loop;
}

#if defined(__ANDROID__) || defined(KRKR_USE_PTHREAD_SCRIPT_LOOP)
void TVPRunOnScriptHost(const std::function<void()> &operation) {
    std::unique_lock<std::mutex> lock(loop.mutex);
    if(!loop.started || !pthread_equal(pthread_self(), loop.thread)) {
        lock.unlock();
        operation();
        return;
    }
    HostRequest request{operation, {}};
    loop.request = &request;
    loop.changed.notify_one();
    loop.changed.wait(lock, [] { return !loop.request; });
    if(request.error) std::rethrow_exception(request.error);
}
#endif

void TVPRunHostScriptStep(void (*step)()) {
    std::unique_lock<std::mutex> lock(loop.mutex);
    if(loop.stopping) return;
    if(!loop.started) loop.start();
    if(pthread_equal(pthread_self(), loop.thread)) {
        lock.unlock();
        step();
        return;
    }
    if(!loop.step) loop.step = step;
    loop.running = true;
    loop.changed.notify_one();
    loop.waitForScript(lock);
    if(loop.error)
        std::rethrow_exception(std::exchange(loop.error, nullptr));
}

bool TVPYieldHostModal() {
    std::unique_lock<std::mutex> lock(loop.mutex);
    if(loop.stopping) return false;
    if(!loop.started || !pthread_equal(pthread_self(), loop.thread))
        throw std::runtime_error("Cannot suspend outside a KiriKiri script step");
    return loop.wait(lock);
}

void TVPStopHostScriptLoop() {
    std::unique_lock<std::mutex> lock(loop.mutex);
    if(!loop.started) return;
    loop.stopping = true;
    if(pthread_equal(pthread_self(), loop.thread)) return;
    // A cancelled modal still needs to unwind on the script thread.
    loop.running = loop.step != nullptr;
    loop.changed.notify_one();
    loop.waitForScript(lock);
    lock.unlock();
    pthread_join(loop.thread, nullptr);
    lock.lock();
    loop.started = false;
    loop.stopping = false;
    loop.error = nullptr;
}
#endif
