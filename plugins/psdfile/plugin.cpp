// Keep the storage registration callbacks in the same archive member as
// the anchor referenced by the native host, even with dead stripping.
#include "main.cpp"

extern "C" void TVPRegisterPSDPluginAnchor() {}
