#pragma once

// A modal call must preserve both the native and TJS stacks across host ticks.
void TVPRunHostScriptStep(void (*step)());
// Returns false when the session is being torn down.
bool TVPYieldHostModal();
void TVPStopHostScriptLoop();
