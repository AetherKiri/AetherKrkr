#ifndef TJS_HOST_DEBUG_H
#define TJS_HOST_DEBUG_H

namespace TJS {
    class tTJSInterCodeContext;
    class tTJSVariant;

    // Called synchronously on the TJS thread executing the script. The strings
    // are UTF-8 and remain valid only until the callback returns. The callback
    // may block (for example, while a debugger waits for a client command).
    // The owner must keep callback code and userData alive until all executing
    // TJS callbacks have returned after TJSClearHostDebugLineHook().
    using TJSHostDebugLineHook = void (*)(const char *sourceNameUtf8,
                                         int lineOneBased,
                                         const char *contextDescriptionUtf8,
                                         unsigned callDepth, void *userData);

    enum class TJSHostDebugEventType {
        Line = 0,
        Break = 1,
        Exception = 2,
    };

    using TJSHostDebugEventHook = void (*)(
        TJSHostDebugEventType eventType, const char *sourceNameUtf8,
        int lineOneBased, const char *contextDescriptionUtf8,
        unsigned callDepth, tTJSInterCodeContext *context,
        const tTJSVariant *exceptionValue, const char *exceptionMessageUtf8,
        void *userData);

    void TJSSetHostDebugLineHook(TJSHostDebugLineHook hook, void *userData);
    void TJSClearHostDebugLineHook();
    void TJSSetHostDebugEventHook(TJSHostDebugEventHook hook, void *userData);
    void TJSClearHostDebugEventHook();
} // namespace TJS

#endif
