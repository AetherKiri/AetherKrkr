#pragma once

#if defined(__ANDROID__) || defined(KRKR_USE_PTHREAD_SCRIPT_LOOP)
#include <functional>

// Synchronous render operations must run on the host waiting for this step.
// Calls from outside the script worker run inline.
void TVPRunOnScriptHost(const std::function<void()> &operation);
#endif

// A modal call must preserve both the native and TJS stacks across host ticks.
void TVPRunHostScriptStep(void (*step)());
// Returns false when the session is being torn down.
bool TVPYieldHostModal();
void TVPStopHostScriptLoop();
