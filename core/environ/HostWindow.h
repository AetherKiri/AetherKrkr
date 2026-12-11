#pragma once

class tTJSNI_Window;
class iTVPWindow;
struct tTVPRect;

// The embedded host presents one logical window. Input and presentation must
// use the same frontmost visible, enabled window; nullptr means none is ready.
tTJSNI_Window *TVPGetHostWindow();

// Standalone hosts send coordinates in the image published for this window.
// Legacy hosts continue to use the draw device's surface viewport.
bool TVPHostGetPublishedFrameInputRect(const iTVPWindow *window, tTVPRect &rect);
