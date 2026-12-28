#pragma once

// Aether loads this as a built-in TJS module using the historical script name.
#define NCB_MODULE_NAME TJS_W("psd.dll")
#include "tp_stub.h"
#include "EventIntf.h"
#include "GraphicsLoaderIntf.h"
#include "PluginStub.h"
#include "combase.h"
#include "tvpgl.h"

#ifndef TJS_INTF_METHOD
#define TJS_INTF_METHOD
#endif
using iTJSBinaryStream = tTJSBinaryStream;
#ifndef _WIN32
using BITMAPINFOHEADER = TVPBITMAPINFOHEADER;
static_assert(sizeof(BITMAPINFOHEADER) == 40);
#endif

// Storage paths use the last slash to separate the filename from its folders.
static inline const tjs_char *TJS_strrchr(const tjs_char *text, tjs_char ch) {
    const tjs_char *found = nullptr;
    do {
        if (*text == ch) found = text;
    } while (*text++);
    return found;
}

// BGRA to RGBA and the reverse use the same red/blue permutation.
static inline void copyPsdPixelRow(unsigned char *dst, const unsigned char *src, int width) {
    TVPReverseRGB(reinterpret_cast<tjs_uint32 *>(dst),
                  reinterpret_cast<const tjs_uint32 *>(src), width);
}
