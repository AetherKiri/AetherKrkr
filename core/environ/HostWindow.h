#pragma once

class tTJSNI_Window;

// The embedded host presents one logical window. Input and presentation must
// use the same frontmost visible, enabled window; nullptr means none is ready.
tTJSNI_Window *TVPGetHostWindow();

class tTJSNI_BaseLayer;
class tTVPBaseTexture;

// Layered dialogs draw their alpha surface over the parent instead of the
// opaque client-area fill. Never modify the script's own primary bitmap.
void TVPHostEnableLayeredWindows(bool enabled);
tTVPBaseTexture *TVPHostModalBackdrop(const tTJSNI_BaseLayer *layer);
