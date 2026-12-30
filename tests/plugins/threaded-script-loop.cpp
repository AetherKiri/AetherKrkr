#include "HostScriptLoop.h"
#include "engine_gpu_bridge.h"

#include <stdexcept>
#include <thread>

namespace {
std::thread::id script;
std::thread::id host;
bool resumed, unwound;
int reads;

void checkThread() {
    if(std::this_thread::get_id() != script)
        throw std::runtime_error("script resumed on a different thread");
}

void startup() {
    script = std::this_thread::get_id();
    TVPRunHostScriptStep([] {
        if(!TVPGodotGpuBridgeGet()->flush())
            throw std::runtime_error("startup did not flush on its caller");
        const bool accepted = TVPYieldHostModal();
        checkThread();
        if(!accepted && TVPYieldHostModal())
            throw std::runtime_error("modal accepted during shutdown");
        unsigned char pixel{};
        if(!TVPGodotGpuBridgeGet()->read_rgba(1, &pixel, 1, 1) || pixel != 42)
            throw std::runtime_error("readback missed the waiting owner");
        resumed = accepted;
        unwound = true;
    });
}
} // namespace

int main() {
    TVPGodotGpuBridgeCallbacks callbacks{};
    callbacks.flush = [] { return std::this_thread::get_id() == host; };
    callbacks.read_rgba = [](uint64_t, void *out, size_t, uint32_t) {
        if(std::this_thread::get_id() != host) return false;
        ++reads;
        *static_cast<unsigned char *>(out) = 42;
        return true;
    };
    TVPGodotGpuBridgeRegister(&callbacks);
    TVPGodotGpuBridgeRegister(TVPGodotGpuBridgeGet());
    auto open = [] {
        host = std::this_thread::get_id();
        TVPRunHostScriptStep(startup);
    };
    // Async startup ends before the owner takes over a pending dialog.
    std::thread loader(open);
    const auto initial = loader.get_id();
    loader.join();
    if(script == initial || script == std::this_thread::get_id() || unwound)
        return 1;
    host = std::this_thread::get_id();
    TVPRunHostScriptStep([] { throw std::runtime_error("skipped modal"); });
    if(!resumed || !unwound || reads != 1) return 2;
    TVPRunHostScriptStep(checkThread);
    try {
        TVPRunHostScriptStep([] {
            TVPRunOnScriptHost([] { throw std::logic_error("test"); });
        });
        return 3;
    } catch(const std::logic_error &) {
        TVPRunHostScriptStep(checkThread);
    }
    TVPStopHostScriptLoop();

    // Closing from the host must also unwind a suspended startup callback.
    unwound = false;
    std::thread retry(open);
    retry.join();
    host = std::this_thread::get_id();
    TVPStopHostScriptLoop();
    if(resumed || !unwound || reads != 2) return 4;

    // Script-side shutdown cannot join the calling thread.
    TVPRunHostScriptStep(TVPStopHostScriptLoop);
    TVPStopHostScriptLoop();
    TVPGodotGpuBridgeRegister(nullptr);
}
