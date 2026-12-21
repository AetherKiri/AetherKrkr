#pragma once
#include "tjsCommHead.h"
#include <string>
#include <vector>
#include <spdlog/spdlog.h>

struct TVPMemoryInfo { // all in kB
    unsigned long MemTotal;
    unsigned long MemFree;
    unsigned long SwapTotal;
    unsigned long SwapFree;
    unsigned long VirtualTotal;
    unsigned long VirtualUsed;
};

void TVPGetMemoryInfo(TVPMemoryInfo &m);
tjs_int TVPGetSystemFreeMemory(); // in MB
tjs_int TVPGetSelfUsedMemory(); // in MB

extern "C" int TVPShowSimpleMessageBox(const char *text, const char *caption,
                                       unsigned int nButton,
                                       const char **btnText); // C-style

int TVPShowSimpleMessageBox(const ttstr &text, const ttstr &caption,
                            const std::vector<ttstr> &vecButtons);
int TVPShowSimpleMessageBox(const ttstr &text, const ttstr &caption);
int TVPShowSimpleMessageBoxYesNo(const ttstr &text, const ttstr &caption);
bool TVPShouldAutoAcknowledgeMessageBox(const ttstr &caption,
                                        std::size_t buttonCount);

int TVPShowSimpleInputBox(ttstr &text, const ttstr &caption,
                          const ttstr &prompt,
                          const std::vector<ttstr> &vecButtons);

struct TVPHostModalHandlers {
    int (*message_box)(const char *captionUtf8, const char *textUtf8,
                       const char *const *buttonsUtf8, size_t buttonCount,
                       void *userData) = nullptr;
    int (*input_box)(const char *captionUtf8, const char *promptUtf8,
                     std::string &valueUtf8, const char *const *buttonsUtf8,
                     size_t buttonCount, void *userData) = nullptr;
    bool (*file_selector)(const char *titleUtf8, const char *initialNameUtf8,
                          const char *initialDirUtf8, bool isSave,
                          std::string &selectedPathUtf8,
                          void *userData) = nullptr;
    bool (*script_exception)(const char *messageUtf8, const char *traceUtf8,
                             const char *sourceUtf8, int line,
                             void *userData) = nullptr;
    void *user_data = nullptr;
};

void TVPSetHostModalHandlers(const TVPHostModalHandlers *handlers);
bool TVPTryHostMessageBox(const ttstr &text, const ttstr &caption,
                          const std::vector<ttstr> &vecButtons, int &outResult);
bool TVPTryHostInputBox(ttstr &text, const ttstr &caption, const ttstr &prompt,
                        const std::vector<ttstr> &vecButtons, int &outResult);
bool TVPTryHostFileSelector(const std::string &title,
                            const std::string &initialName,
                            const std::string &initialDir, bool isSave,
                            std::string &outPath);
bool TVPTryHostScriptException(const ttstr &message, const ttstr &trace,
                               const ttstr &source, int line);

std::vector<std::string> TVPGetDriverPath();
std::string TVPGetDefaultFileDir();
std::vector<std::string> TVPGetAppStoragePath();
bool TVPCheckStartupPath(const std::string &path);
std::string TVPGetPackageVersionString();
void TVPExitApplication(int code);
void TVPCheckMemory();
const std::string &TVPGetInternalPreferencePath();
bool TVPDeleteFile(const std::string &filename);
bool TVPRenameFile(const std::string &from, const std::string &to);
bool TVPCopyFile(const std::string &from, const std::string &to);

void TVPShowIME(int x, int y, int w, int h);
void TVPHideIME();

void TVPRelinquishCPU();
void TVPPrintLog(const char *str);

// Re-activate the platform audio session after the host returns to the
// foreground. iOS implements this with AVAudioSession; other renderers do not
// call it.
bool TVPActivateAudioSessionForHost();

// 宏定义冲突 sys/stat.h
#ifdef st_atime
#undef st_atime
#endif
#ifdef st_mtime
#undef st_mtime
#endif
#ifdef st_ctime
#undef st_ctime
#endif

struct tTVP_stat {
    uint16_t st_mode;
    uint64_t st_size;
    uint64_t st_atime;
    uint64_t st_mtime;
    uint64_t st_ctime;
};

bool TVP_stat(const tjs_char *name, tTVP_stat &s);
bool TVP_stat(const char *name, tTVP_stat &s);
bool TVP_utime(const char *name, time_t modtime);

void TVPSendToOtherApp(const std::string &filename);
