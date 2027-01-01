#include <windows.h>

#include <cstdio>

namespace {
    using Report = void(__cdecl*)(const char* kind, const char* message);
    using TestHooks = int(__cdecl*)(const wchar_t* gwca_path, Report report);

    FILE* report_file;

    void __cdecl OnReport(const char* kind, const char* message)
    {
        std::fprintf(report_file, "%s %s\n", kind, message);
        std::fflush(report_file);
    }

    DWORD WINAPI Run(void*)
    {
        report_file = _wfopen(_wgetenv(L"GWTOOLBOX_TEST_REPORT"), L"w");
        if (!report_file) ExitProcess(4);
        const auto toolbox = LoadLibraryW(_wgetenv(L"GWTOOLBOX_TEST_DLL"));
        const auto test = toolbox ? reinterpret_cast<TestHooks>(GetProcAddress(toolbox, "TestHooks")) : nullptr;
        if (!test) {
            OnReport("ERROR", "could not load GWToolboxdll.dll, or it is not a debug build");
            ExitProcess(4);
        }
        ExitProcess(test(_wgetenv(L"GWTOOLBOX_TEST_GWCA"), OnReport));
    }
}

BOOL WINAPI DllMain(HINSTANCE instance, DWORD reason, LPVOID)
{
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(instance);
        CloseHandle(CreateThread(nullptr, 0, Run, nullptr, 0, nullptr));
    }
    return TRUE;
}
