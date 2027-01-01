#include <windows.h>

#include <cstdio>
#include <cwchar>

int wmain(int argc, wchar_t** argv)
{
    if (argc != 4) return 10;
    const auto game = argv[1];
    const auto dll = argv[2];
    const auto timeout = static_cast<DWORD>(_wtoi(argv[3])) * 1000;

    STARTUPINFOW startup{sizeof(startup)};
    PROCESS_INFORMATION process{};
    if (!CreateProcessW(game, nullptr, nullptr, nullptr, FALSE, CREATE_SUSPENDED, nullptr, nullptr, &startup, &process)) {
        std::fprintf(stderr, "CreateProcess failed: %lu\n", GetLastError());
        return 11;
    }
    const auto bytes = (std::wcslen(dll) + 1) * sizeof(wchar_t);
    const auto remote = VirtualAllocEx(process.hProcess, nullptr, bytes, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    const auto load = reinterpret_cast<LPTHREAD_START_ROUTINE>(GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "LoadLibraryW"));
    const auto thread = remote && WriteProcessMemory(process.hProcess, remote, dll, bytes, nullptr)
        ? CreateRemoteThread(process.hProcess, nullptr, 0, load, remote, 0, nullptr)
        : nullptr;
    DWORD result = 12;
    if (!thread) {
        std::fprintf(stderr, "Injection failed: %lu\n", GetLastError());
    }
    else if (WaitForSingleObject(process.hProcess, timeout) != WAIT_OBJECT_0) {
        std::fprintf(stderr, "Timed out\n");
        result = 13;
    }
    else {
        GetExitCodeProcess(process.hProcess, &result);
    }
    TerminateProcess(process.hProcess, result);
    return static_cast<int>(result);
}
