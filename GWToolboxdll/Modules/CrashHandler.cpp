#include "stdafx.h"

#include <csignal>
#include <cstdlib>
#include <exception>

#include <GWCA/Managers/UIMgr.h>

#include <GWCA/Utilities/Hooker.h>
#include <GWCA/Utilities/Scanner.h>

#include <Modules/CrashHandler.h>
#include <Modules/PluginModule.h>
#include <Modules/Resources.h>
#include <Modules/Updater.h>
#include <GWToolbox.h>
#include <Defines.h>
#include <Defender.h>
#include <Path.h>
#include <Module.h>
#include <Utils/TextUtils.h>
#include <Utils/TextUtils_Time.h>

#if defined(__MINGW32__) && defined(_LIBCPP_VERSION)
// libc++abi's default terminate handler demangles the exception's type name for stderr, which a game has no console
// for, and OnTerminate below replaces it anyway. Defining this keeps libc++abi's 100 KB demangler out of the dll.
extern "C" char* __cxa_demangle(const char*, char*, size_t*, int* status)
{
    if (status) *status = -2; // "not a valid mangled name"
    return nullptr;
}
#endif

namespace {
    char* tb_exception_message = nullptr;

    // Set once a dump has actually landed on disk, so a second entry into Crash() doesn't report a write failure.
    wchar_t written_dump_path[MAX_PATH] = {};

    constexpr ULONG32 BuildInfoStreamType = 0x47544231;

    std::string DescribeModule(const char* role, const HMODULE module)
    {
        wchar_t path[MAX_PATH] = {};
        GetModuleFileNameW(module, path, _countof(path));
        const auto* base = reinterpret_cast<const uint8_t*>(module);
        const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS*>(base + reinterpret_cast<const IMAGE_DOS_HEADER*>(base)->e_lfanew);
        return std::format(
            "{}: {}\n  timestamp={:08X} checksum={:08X} size={:08X} image_base={:08X}\n",
            role, TextUtils::WStringToString(path), nt->FileHeader.TimeDateStamp, nt->OptionalHeader.CheckSum,
            nt->OptionalHeader.SizeOfImage, nt->OptionalHeader.ImageBase
        );
    }

    // If Defender quarantined/blocked the crash file in the last few seconds, surface the event text.
    std::wstring RecentDefenderBlock(const std::wstring& needle)
    {
        std::wstring detail;
        if (FindRecentDefenderBlock(needle, 15, detail))
            return L"\n\nWindows Defender reported a block moments ago:\n" + detail;
        return L"";
    }

    // The assertion/exception that triggered the crash, so a screenshot shows the root cause even when no dump could be written.
    std::wstring OriginalError(const char* extra_info)
    {
        const char* message = extra_info && *extra_info ? extra_info : tb_exception_message;
        if (message && *message)
            return L"\n\nOriginal error:\n" + TextUtils::StringToWString(message);
        return L"";
    }

    // Resolve the crashes folder without asserting; Resources::GetPath() would assert and re-enter the crash handler when Documents is blocked.
    std::wstring ResolveCrashFolder()
    {
        std::filesystem::path folder;
        if (!PathGetDocumentsPath(folder, L"GWToolboxpp"))
            return L"";
        if (std::filesystem::path computer; PathGetComputerName(computer))
            folder /= computer;
        return (folder / L"crashes").wstring();
    }

    struct GWDebugInfo {
        size_t len;
        uint32_t log_file_name[0x82];
        char buffer[0x80001];
    };

    static_assert(sizeof(GWDebugInfo) == 0x80210, "struct GWDebugInfo has incorrect size");

    using AppendStackTraceToCrashMessage_pt = void(__cdecl*)(GWDebugInfo*, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t);
    AppendStackTraceToCrashMessage_pt AppendStackTraceToCrashMessage_Func = nullptr, AppendStackTraceToCrashMessage_Ret = nullptr;

    void OnAppendStackTraceToCrashMessage(GWDebugInfo* message_buffer, uint32_t param_1, uint32_t param_2, uint32_t param_3, uint32_t param_4, uint32_t param_5, uint32_t param_6)
    {
        GW::Hook::EnterHook();
        AppendStackTraceToCrashMessage_Ret(message_buffer, param_1, param_2, param_3, param_4, param_5, param_6);

        if (!tb_exception_message && message_buffer && message_buffer->buffer && *message_buffer->buffer) {
            const auto start_of_error = strstr(message_buffer->buffer, "*-->");
            const auto end_of_error = start_of_error ? strstr(&start_of_error[1], "*-->") : nullptr;

            if (end_of_error) {
                size_t length_of_error = end_of_error - start_of_error;
                tb_exception_message = new char[length_of_error + 1];
                strncpy(tb_exception_message, start_of_error, length_of_error);
                tb_exception_message[length_of_error] = 0;
            }
        }



        auto pContext = reinterpret_cast<PCONTEXT>(param_4);

        EXCEPTION_RECORD exceptionRecord = {0};
        EXCEPTION_POINTERS exceptionPointers = {nullptr};

        // GW has already written "Exception: <code>" into its own crash text; recover the real code from
        // there, otherwise every dump is stamped EXCEPTION_BREAKPOINT and debuggers chase a phantom int3.
        DWORD exception_code = EXCEPTION_BREAKPOINT;
        if (message_buffer && message_buffer->buffer) {
            unsigned int parsed = 0;
            if (const auto exception_line = strstr(message_buffer->buffer, "Exception: ");
                exception_line && sscanf(&exception_line[11], "%8x", &parsed) == 1 && parsed) {
                exception_code = parsed;
            }
        }

        exceptionRecord.ExceptionCode = exception_code;
        exceptionRecord.ExceptionFlags = EXCEPTION_NONCONTINUABLE;
        exceptionRecord.ExceptionAddress = reinterpret_cast<PVOID>(pContext->Eip);
        exceptionRecord.NumberParameters = 0;

        exceptionPointers.ExceptionRecord = &exceptionRecord;
        exceptionPointers.ContextRecord = pContext;

        EXCEPTION_POINTERS* pExceptionPointers = &exceptionPointers;
        // this function will create a minidump for us
        CrashHandler::Crash(pExceptionPointers, message_buffer->buffer);
        TerminateProcess(GetCurrentProcess(), 1);
        GW::Hook::LeaveHook();
    }

    int failed(const char* failure_message)
    {
        wchar_t error_info[512];
        swprintf(error_info, _countof(error_info),
                 L"Guild Wars crashed!\n\n"
                 "GWToolbox tried to create a crash dump, but failed\n\n"
                 "%hs\n"
                 "GetLastError code: %d\n\n"
                 "I don't really know what to do, sorry, contact the developers.\n",
                 failure_message, GetLastError());

        MessageBoxW(nullptr, error_info, L"GWToolbox++ crash dump error", MB_OK | MB_ICONERROR | MB_SYSTEMMODAL | MB_SETFOREGROUND);
        return 1;
    }

    // The CRT kills the process for these without ever raising an SEH exception, so they never reach
    // TopLevelExceptionFilter. Route them into Crash() with a context captured at the point of failure.
    constexpr DWORD EXCEPTION_TOOLBOX_CRT_FAILURE = 0xE0435254;
    constexpr DWORD EXCEPTION_TOOLBOX_ASSERTION_FAILURE = 0xE0415354;

    _invalid_parameter_handler previous_invalid_parameter_handler = nullptr;
    _purecall_handler previous_purecall_handler = nullptr;
    std::terminate_handler previous_terminate_handler = nullptr;
    void(__cdecl* previous_sigabrt_handler)(int) = SIG_DFL;
    bool crt_handlers_installed = false;

    [[noreturn]] void CrashAtCurrentContext(const DWORD exception_code, const char* message)
    {
        CONTEXT context{};
        RtlCaptureContext(&context);

        EXCEPTION_RECORD record{};
        record.ExceptionCode = exception_code;
        record.ExceptionFlags = EXCEPTION_NONCONTINUABLE;
        record.ExceptionAddress = reinterpret_cast<PVOID>(context.Eip);

        EXCEPTION_POINTERS pointers{&record, &context};
        CrashHandler::Crash(&pointers, message);

        // Crash() doesn't return, but don't let the caller carry on if it somehow did.
        TerminateProcess(GetCurrentProcess(), 1);
        std::abort();
    }

    void CrashFromCrtHandler(const char* message)
    {
        // Crash() keeps this pointer for the dump's comment stream, and the process dies before it could be reused.
        static char crt_failure_message[512];
        strncpy_s(crt_failure_message, _countof(crt_failure_message), message && *message ? message : "Unknown CRT failure", _TRUNCATE);
        CrashAtCurrentContext(EXCEPTION_TOOLBOX_CRT_FAILURE, crt_failure_message);
    }

    // Release CRTs pass null for everything but the line number, hence the placeholders.
    void __cdecl OnInvalidParameter(const wchar_t* expression, const wchar_t* function, const wchar_t* file, const unsigned int line, uintptr_t)
    {
        char message[512];
        snprintf(message, _countof(message), "Invalid parameter: '%ls' in '%ls', '%ls' line %u",
                 expression ? expression : L"<no expression>",
                 function ? function : L"<unknown function>",
                 file ? file : L"<unknown file>",
                 line);
        CrashFromCrtHandler(message);
    }

    void __cdecl OnPureCall()
    {
        CrashFromCrtHandler("Pure virtual function call");
    }

    void OnTerminate()
    {
        char message[512];
        const char* description = "std::terminate called";

        if (std::current_exception()) {
            try {
                std::rethrow_exception(std::current_exception());
            }
            catch (const std::exception& e) {
                snprintf(message, _countof(message), "Unhandled C++ exception: %s", e.what());
                description = message;
            }
            catch (...) {
                description = "Unhandled C++ exception (not derived from std::exception)";
            }
        }

        CrashFromCrtHandler(description);
    }

    void __cdecl OnAbortSignal(int)
    {
        CrashFromCrtHandler("abort() called");
    }

    void InstallCrtHandlers()
    {
        if (crt_handlers_installed) return;
        crt_handlers_installed = true;

        previous_invalid_parameter_handler = _set_invalid_parameter_handler(OnInvalidParameter);
        previous_purecall_handler = _set_purecall_handler(OnPureCall);
        previous_terminate_handler = std::set_terminate(OnTerminate);
        previous_sigabrt_handler = signal(SIGABRT, OnAbortSignal);
#ifdef _MSC_VER
        // Stop the CRT showing its own abort dialog or handing the fault to WER if our handler ever returns.
        _set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);
#endif
    }

    void RemoveCrtHandlers()
    {
        if (!crt_handlers_installed) return;
        crt_handlers_installed = false;

        // Leaving these pointing into an unloaded toolbox dll would be worse than no handler at all.
        _set_invalid_parameter_handler(previous_invalid_parameter_handler);
        _set_purecall_handler(previous_purecall_handler);
        std::set_terminate(previous_terminate_handler);
        signal(SIGABRT, previous_sigabrt_handler);
    }

    void Cleanup()
    {
        RemoveCrtHandlers();
        if (AppendStackTraceToCrashMessage_Func) {
            GW::Hook::RemoveHook(AppendStackTraceToCrashMessage_Func);
            AppendStackTraceToCrashMessage_Func = nullptr;
        }
    }

    LONG WINAPI TopLevelExceptionFilter(EXCEPTION_POINTERS* pExceptionPointers)
    {
        // Handle the crash here - this runs BEFORE Windows Error Reporting
        CrashHandler::Crash(pExceptionPointers, nullptr);

        // Never returns, but if it did:
        return EXCEPTION_EXECUTE_HANDLER;
    }
}

void CrashHandler::GWCAPanicHandler(
    void*,
    const char* expr,
    const char* file,
    const unsigned int line,
    const char*)
{
    FatalAssert(expr, file, line);
}

void CrashHandler::FatalAssert(const char* expr, const char* file, const unsigned line)
{
    const auto fmt = "Assertion Error: '%s' in '%s' line %u";
    const size_t len = snprintf(nullptr, 0, fmt, expr, file, line);
    tb_exception_message = new char[len + 1];
    snprintf(tb_exception_message, len + 1, fmt, expr, file, line);
    CrashAtCurrentContext(EXCEPTION_TOOLBOX_ASSERTION_FAILURE, nullptr);
}

LONG __cdecl CrashHandler::CrashFilter(EXCEPTION_POINTERS* pExceptionPointers)
{
    return Crash(pExceptionPointers);
}

LONG WINAPI CrashHandler::Crash(EXCEPTION_POINTERS* pExceptionPointers, const char* extra_info)
{
    // A crash while handling a crash (e.g. resolving the blocked crash folder asserts again) must not recurse.
    static volatile LONG crashing = 0;
    if (InterlockedExchange(&crashing, 1) != 0) {
        // The first entry may already have written a good dump; a second crash on top of it isn't a dump failure.
        if (written_dump_path[0]) {
            TerminateProcess(GetCurrentProcess(), 1);
            return EXCEPTION_EXECUTE_HANDLER;
        }
        std::wstring error =
            L"Guild Wars crashed, and GWToolbox crashed again while trying to write the crash dump.\n\n"
            L"This almost always means something is blocking your Documents\\GWToolboxpp folder - "
            L"usually Windows Defender Controlled Folder Access or antivirus.\n\n"
            L"Allow Guild Wars through Controlled Folder Access, or add an exclusion for your "
            L"GWToolbox folder, then try again.";
        error += OriginalError(extra_info);
        ShowTroubleshootingError(error, L"GWToolbox++ crash dump error", Troubleshooting::CrashDumps);
        TerminateProcess(GetCurrentProcess(), 1);
        return EXCEPTION_EXECUTE_HANDLER;
    }

    // Disable WER right at the start of crash handling
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX | SEM_NOOPENFILEERRORBOX);

    using SetProcessUserModeExceptionPolicy_t = BOOL(WINAPI *)(DWORD dwFlags);
    const auto SetProcessUserModeExceptionPolicy = GetModuleFunctionW<SetProcessUserModeExceptionPolicy_t>(L"kernel32.dll", "SetProcessUserModeExceptionPolicy");
    if (SetProcessUserModeExceptionPolicy) {
        SetProcessUserModeExceptionPolicy(0x1);
    }


#ifndef _DEBUG
    if (!Updater::IsLatestVersion()) {
        const std::wstring error_message = L"YOU ARE NOT USING THE LATEST VERSION OF GWTOOLBOX++!\n\n"
            L"Please update to the latest version before reporting any issues.\n"
            L"No crash dump will be created because the issue may have already been fixed.";

        MessageBoxW(nullptr, error_message.c_str(), L"GWToolbox++ - Outdated Version", MB_OK | MB_ICONERROR | MB_SYSTEMMODAL | MB_TOPMOST);
        TerminateProcess(GetCurrentProcess(), 1);
    }
    if (!PluginModule::GetPlugins().empty()) {
        const std::wstring error_message = L"YOU ARE USING PLUGINS!\n\n"
            L"Do not report issues that happen while you are using plugins.\n"
            L"No crash dump will be created because the issue may not come from Toolbox.";

        MessageBoxW(nullptr, error_message.c_str(), L"GWToolbox++ - Plugins used", MB_OK | MB_ICONERROR | MB_SYSTEMMODAL | MB_TOPMOST);
        TerminateProcess(GetCurrentProcess(), 1);
    }
#endif

    const std::wstring crash_folder = ResolveCrashFolder();

    std::wstring ensure_folder_error;
    if (crash_folder.empty()) {
        std::wstring error =
            L"Guild Wars crashed!\n\n"
            L"GWToolbox couldn't find your Documents folder to write a crash dump.\n\n"
            L"This is usually Windows Defender Controlled Folder Access or antivirus blocking access - "
            L"allow Guild Wars through Controlled Folder Access, or add an exclusion for your GWToolbox folder.";
        error += RecentDefenderBlock(L"GWToolbox");
        error += OriginalError(extra_info);
        ShowTroubleshootingError(error, L"GWToolbox++ crash dump error", Troubleshooting::CrashDumps, MB_ICONERROR | MB_SYSTEMMODAL | MB_TOPMOST);
        TerminateProcess(GetCurrentProcess(), 1);
    }
    if (!Resources::EnsureFolderExists(crash_folder.c_str(), ensure_folder_error)) {
        ensure_folder_error += RecentDefenderBlock(crash_folder);
        ensure_folder_error += OriginalError(extra_info);
        ShowTroubleshootingError(ensure_folder_error, L"GWToolbox++ crash dump error", Troubleshooting::CrashDumps, MB_ICONERROR | MB_SYSTEMMODAL | MB_TOPMOST);
        TerminateProcess(GetCurrentProcess(), 1);
    }



    const DWORD ProcessId = GetCurrentProcessId();
    const DWORD ThreadId = GetCurrentThreadId();

    const auto stLocalTime = TextUtils::Time::GetCurrentSystemTime();
    wchar_t szFileName[MAX_PATH];
    const auto fn_print = swprintf(
        szFileName, MAX_PATH, L"%ls\\%hs%hs-%hs-%04d%02d%02d-%02d%02d%02d-%03d.dmp", crash_folder.c_str(), GWTOOLBOXDLL_VERSION, GWTOOLBOXDLL_VERSION_BETA, GWTOOLBOX_GIT_HASH, stLocalTime.year, stLocalTime.month, stLocalTime.day, stLocalTime.hour, stLocalTime.minute,
        stLocalTime.second, stLocalTime.millisecond
    );

    if (fn_print < 0) {
        MessageBoxW(nullptr, L"Failed to format crash file name", L"GWToolbox++ crash dump error", MB_OK | MB_ICONERROR | MB_SYSTEMMODAL | MB_TOPMOST);
        TerminateProcess(GetCurrentProcess(), 1);
    }


    const HANDLE hFile = CreateFileW(szFileName, GENERIC_READ | GENERIC_WRITE, FILE_SHARE_WRITE | FILE_SHARE_READ, nullptr, CREATE_ALWAYS, 0, nullptr);

    if (hFile == INVALID_HANDLE_VALUE) {
        const DWORD last_error = GetLastError();
        std::wstring error = std::format(
            L"Guild Wars crashed!\n\n"
            L"GWToolbox tried to create a crash file, but Windows refused to create it.\n\n"
            L"GetLastError: {} ({})\n\n"
            L"File: {}\n\n"
            L"{}",
            last_error, FormatWindowsError(last_error), szFileName, PathDiagnoseWritability(crash_folder)
        );
        error += RecentDefenderBlock(szFileName);
        error += OriginalError(extra_info);
        ShowTroubleshootingError(error, L"GWToolbox++ crash dump error", Troubleshooting::CrashDumps, MB_ICONERROR | MB_SYSTEMMODAL | MB_TOPMOST);
        TerminateProcess(GetCurrentProcess(), 1);
    }

    MINIDUMP_EXCEPTION_INFORMATION* ExpParam = nullptr;

    if (!extra_info && tb_exception_message) {
        extra_info = tb_exception_message;
    }

    const std::string build_info = std::format(
        "GWToolbox version: {}{} commit: {}\n{}{}",
        GWTOOLBOXDLL_VERSION, GWTOOLBOXDLL_VERSION_BETA, GWTOOLBOX_GIT_HASH,
        DescribeModule("Guild Wars", GetModuleHandleW(nullptr)),
        DescribeModule("GWToolbox dll", GWToolbox::GetDLLModule())
    );
    MINIDUMP_USER_STREAM user_streams[2]{};
    ULONG user_stream_count = 0;
    if (extra_info) {
        user_streams[user_stream_count++] = {CommentStreamA, static_cast<ULONG>(strlen(extra_info) + 1), const_cast<char*>(extra_info)};
    }
    user_streams[user_stream_count++] = {BuildInfoStreamType, static_cast<ULONG>(build_info.size() + 1), const_cast<char*>(build_info.c_str())};
    MINIDUMP_USER_STREAM_INFORMATION user_stream_info{user_stream_count, user_streams};

    if (pExceptionPointers) {
        ExpParam = new MINIDUMP_EXCEPTION_INFORMATION;
        ExpParam->ThreadId = ThreadId;
        ExpParam->ExceptionPointers = pExceptionPointers;
        ExpParam->ClientPointers = false;
    }
    const auto dump_type = static_cast<MINIDUMP_TYPE>(
        MiniDumpWithThreadInfo | MiniDumpWithIndirectlyReferencedMemory | MiniDumpWithDataSegs |
        MiniDumpWithCodeSegs | MiniDumpWithProcessThreadData | MiniDumpWithFullMemoryInfo
    );
    const BOOL success = MiniDumpWriteDump(GetCurrentProcess(), ProcessId, hFile, dump_type, ExpParam, &user_stream_info, nullptr);

    DWORD lastError = GetLastError();
    CloseHandle(hFile);

    // Antivirus can let the write succeed then delete the file, so confirm it's really there and non-empty.
    bool file_present = false;
    {
        const HANDLE hVerify = CreateFileW(szFileName, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (hVerify != INVALID_HANDLE_VALUE) {
            LARGE_INTEGER file_size{};
            file_present = GetFileSizeEx(hVerify, &file_size) && file_size.QuadPart > 0;
            CloseHandle(hVerify);
        }
    }

    const bool dump_ok = success && file_present;

    std::wstring error_info;

    if (!dump_ok) {
        if (!success) {
            error_info = std::format(
                L"Guild Wars crashed!\n\n"
                L"GWToolbox tried to create a crash dump, but MiniDumpWriteDump failed.\n\n"
                L"GetLastError: {} ({})\n\n"
                L"File: {}\n\n"
                L"{}",
                lastError, FormatWindowsError(lastError), szFileName, PathDiagnoseWritability(crash_folder)
            );
        }
        else {
            error_info = std::format(
                L"Guild Wars crashed!\n\n"
                L"GWToolbox wrote a crash dump, but the file is now empty or gone.\n\n"
                L"File: {}\n\n"
                L"{}",
                szFileName, PathDiagnoseWritability(crash_folder)
            );
        }
        error_info += RecentDefenderBlock(szFileName);
        error_info += OriginalError(extra_info);
    }
    else {
        wcsncpy_s(written_dump_path, szFileName, _TRUNCATE);
        error_info = L"Guild Wars crashed!\n\n";

        if (tb_exception_message && *tb_exception_message) {
            error_info += std::format(L"{}\n\n", TextUtils::StringToWString(tb_exception_message));
        }
        error_info += std::format(
            L"GWToolbox created a crash dump for more info\n\n"
            L"Crash file created @ {}\n\n",
            szFileName
        );
    }

    if (tb_exception_message) {
        delete[] tb_exception_message;
        tb_exception_message = nullptr;
    }
    delete ExpParam;

    ShowTroubleshootingError(error_info, dump_ok ? L"GWToolbox++ crash dump created!" : L"GWToolbox++ crash dump failed!", dump_ok ? nullptr : Troubleshooting::CrashDumps);

    #ifdef _DEBUG
    if (IsDebuggerPresent()) {
        __debugbreak();
    }
    // abort() raises SIGABRT, which our own OnAbortSignal would route straight back into Crash().
    RemoveCrtHandlers();
    abort();
    #else
    TerminateProcess(GetCurrentProcess(), 1);
    return EXCEPTION_EXECUTE_HANDLER;
    #endif
}

void CrashHandler::Terminate()
{
    ToolboxModule::Terminate();
    Cleanup();
}

void CrashHandler::Initialize()
{
    ToolboxModule::Initialize();
    // Disable WER
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX | SEM_NOOPENFILEERRORBOX);

    using SetProcessUserModeExceptionPolicy_t = BOOL(WINAPI *)(DWORD dwFlags);
    using GetProcessUserModeExceptionPolicy_t = BOOL(WINAPI *)(LPDWORD lpFlags);

    const auto SetProcessUserModeExceptionPolicy = GetModuleFunctionW<SetProcessUserModeExceptionPolicy_t>(L"kernel32.dll", "SetProcessUserModeExceptionPolicy");
    const auto GetProcessUserModeExceptionPolicy = GetModuleFunctionW<GetProcessUserModeExceptionPolicy_t>(L"kernel32.dll", "GetProcessUserModeExceptionPolicy");
    if (SetProcessUserModeExceptionPolicy && GetProcessUserModeExceptionPolicy) {
        DWORD dwFlags;
        if (GetProcessUserModeExceptionPolicy(&dwFlags)) {
            SetProcessUserModeExceptionPolicy(dwFlags & ~0x1);
        }
    }

    SetUnhandledExceptionFilter(TopLevelExceptionFilter);
    InstallCrtHandlers();
    GW::RegisterPanicHandler(GWCAPanicHandler, nullptr);

    AppendStackTraceToCrashMessage_Func = (AppendStackTraceToCrashMessage_pt)GW::Scanner::ToFunctionStart(GW::Scanner::FindUseOfString("%p  %08x %08x %08x %08x "), 0xfff);
    if (AppendStackTraceToCrashMessage_Func) {
        GW::Hook::CreateHook((void**)&AppendStackTraceToCrashMessage_Func, OnAppendStackTraceToCrashMessage, (void**)&AppendStackTraceToCrashMessage_Ret);
        GW::Hook::EnableHooks(AppendStackTraceToCrashMessage_Func);
    }
#ifdef _DEBUG
    ASSERT(AppendStackTraceToCrashMessage_Func);
#endif
}
