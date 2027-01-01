#include "HostScriptLoop.h"

#include <cstdio>
#include <future>
#include <stdexcept>
#include <thread>

namespace {
int progress = 0;
bool cancelled = false;

void tick() { ++progress; }

void confirm() {
    ++progress;
    if(TVPYieldHostModal())
        ++progress;
    else
        cancelled = true;
}
} // namespace

int main() {
    // The loader may stay alive in a pool. Keep its TLS allocated so a
    // stale write reproduces the bad next tick without accessing freed memory.
    std::promise<void> ready, done;
    std::thread loader([&] {
        TVPRunHostScriptStep(tick);
        ready.set_value();
        done.get_future().wait();
    });
    ready.get_future().wait();

    bool passed = false;
    try {
        TVPRunHostScriptStep(tick); // First complete frame on the new owner.
        TVPRunHostScriptStep(confirm);
        const bool waiting = progress == 3;
        TVPRunHostScriptStep([] {
            throw std::runtime_error("Skipped pending confirmation");
        });
        const bool resumed = progress == 4 && !cancelled;
        TVPRunHostScriptStep(confirm);
        TVPStopHostScriptLoop(); // A pending confirmation must not be accepted.
        passed = waiting && resumed && cancelled && progress == 5;
    } catch(const std::exception &error) {
        std::fprintf(stderr, "%s\n", error.what());
    }
    done.set_value();
    loader.join();
    return passed ? 0 : 1;
}
