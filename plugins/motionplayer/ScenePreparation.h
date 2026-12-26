#pragma once

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace motion { struct MotionPlayerExtensionV4; }

namespace motion::detail {
struct MotionSnapshot;
void scanMotionSnapshot(MotionSnapshot &snapshot);

// One producer, one engine thread. The producer can request a short operation
// which needs the VM or the storage resolver. Only the producer waits. A
// cancelled request must not outlive the stack to which its arguments belong.
class ScenePreparation {
public:
    using Operation = std::function<bool()>;
    explicit ScenePreparation(int seed = 0) : seed(seed) {}
    // Older native extensions can touch storage and TJS directly. Only an
    // extension that routes those operations to the owner may opt in.
    static void enableFor(const MotionPlayerExtensionV4 *extension) {
        supported = extension;
    }
    static bool supports(const MotionPlayerExtensionV4 *extension) {
        return extension && extension == supported;
    }
    static int workerSeed() { return active->seed; }

    ScenePreparation(const ScenePreparation &) = delete;
    ScenePreparation &operator=(const ScenePreparation &) = delete;
    ~ScenePreparation() {
        cancel();
        if(worker.joinable()) worker.join();
    }

    void start(std::function<void()> work) {
        worker = std::thread([this, work = std::move(work)] {
            active = this;
            try {
                work();
            } catch(...) {
                cancelled = true;
            }
            active = nullptr;
            finished = true;
            changed.notify_all();
        });
    }

    static bool onOwner(Operation fn) {
        if(!active) return fn();
        auto &job = *active;
        std::unique_lock lock(job.mutex);
        if(job.cancelled) return false;
        job.request = std::move(fn);
        job.changed.wait(lock, [&] { return !job.request; });
        return !job.cancelled && job.success;
    }

    // The engine resolves archive paths and runs any stream filters. Expand
    // the inner compressed frame only after returning to the worker.
    static bool readStorage(const std::string &path, std::vector<std::uint8_t> &out);
    static bool onWorker() { return active != nullptr; }
    static bool stopping() { return active && active->cancelled; }
    bool done() const { return finished; }
    bool aborted() const { return cancelled; }

    void cancel() {
        std::lock_guard lock(mutex);
        cancelled = true;
        if(!executing) request = {};
        changed.notify_all();
    }

    // Called by the owner once per frame. In particular, do not join here.
    void pump() {
        std::unique_lock lock(mutex);
        if(!request || executing || cancelled) return;
        executing = true;
        lock.unlock();
        try {
            success = request();
        } catch(...) {
            success = false;
        }
        lock.lock();
        executing = false;
        request = {};
        changed.notify_all();
    }

private:
    inline static thread_local ScenePreparation *active = nullptr;
    inline static const MotionPlayerExtensionV4 *supported = nullptr;
    const int seed;
    std::mutex mutex;
    std::condition_variable changed;
    std::thread worker;
    Operation request;
    bool executing = false, success = false;
    std::atomic<bool> cancelled{false}, finished{false};
};

} // namespace motion::detail
