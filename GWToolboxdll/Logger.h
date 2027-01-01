#pragma once

#define ASSERT(expr) ((void)(!!(expr) || (Log::FatalAssert(#expr, __FILE__, (unsigned)__LINE__), 0)))
#ifndef IM_ASSERT
#define IM_ASSERT(expr) ASSERT(expr)
#endif
#include <GWCA/Managers/ChatMgr.h>

constexpr auto GWTOOLBOX_CHAN = GW::Chat::Channel::CHANNEL_GWCA2;
constexpr auto GWTOOLBOX_SENDER = L"GWToolbox++";
constexpr auto GWTOOLBOX_SENDER_COL = 0x00ccff;
constexpr auto GWTOOLBOX_WARNING_COL = 0xFFFF44;
constexpr auto GWTOOLBOX_ERROR_COL = 0xFF4444;
constexpr auto GWTOOLBOX_INFO_COL = 0xFFFFFF;

namespace Log {
    bool InitializeLog();
    bool InitializeGWCALog();
    void InitializeChat();
    void Terminate();

    // === File/console logging ===
    // printf-style log
    void Log(const char* msg, ...);

    // printf-style wide-string log
    void LogW(const wchar_t* msg, ...);

    void FlushFile();

    // === Game chat logging ===
    // Shows a message in chat in the form of a white chat message from toolbox
    void Info(const char* format, ...);
    // Shows a message in chat in the form of a white chat message from toolbox
    void InfoW(const wchar_t* format, ...);

    // Shows a temporary message in chat in the form of a white chat message from toolbox. This message will disappear on map change.
    void Flash(const char* format, ...);
    // Shows a temporary message in chat in the form of a white chat message from toolbox. This message will disappear on map change.
    void FlashW(const wchar_t* format, ...);

    // Shows a temporary message in chat in the form of a red chat message from toolbox. This message will disappear on map change.
    void Error(const char* format, ...);
    // Shows a temporary message in chat in the form of a red chat message from toolbox. This message will disappear on map change.
    void ErrorW(const wchar_t* format, ...);

    // Shows a temporary message in chat in the form of a yellow chat message from toolbox. This message will disappear on map change.
    void Warning(const char* format, ...);
    // Shows a temporary message in chat in the form of a yellow chat message from toolbox. This message will disappear on map change.
    void WarningW(const wchar_t* format, ...);

    void FatalAssert(const char* expr, const char* file, const unsigned line);

    void ScanFailed(const char* expr, const char* file, unsigned line);
    // Logs any scans that failed since the last call; Debug builds then assert with the whole list.
    void ReportScanFailures();
#ifdef _DEBUG
    std::string GetScanFailures();
    void CreateHooks();
#endif
}
