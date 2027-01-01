#include "stdafx.h"

#ifdef _DEBUG

#include <GWCA/GWCA.h>
#include <GWCA/Utilities/Debug.h>

#include <GWToolbox.h>
#include <Logger.h>
#include <Utils/GameWorldCompositor.h>
#include <Utils/TryCatch.h>

namespace {
    using Report = void(__cdecl*)(const char* kind, const char* message);

    Report report = nullptr;
    const char* current_step = "";

    void __cdecl OnPanic(void*, const char* expr, const char* file, const unsigned line, const char*)
    {
        report("ASSERT", std::format("{} ({}:{}) in {}", expr, file, line, current_step).c_str());
        ExitProcess(2);
    }

    LONG __cdecl OnFault(EXCEPTION_POINTERS* pointers)
    {
        const auto code = pointers->ExceptionRecord->ExceptionCode;
        if (code < 0xC0000000) return EXCEPTION_CONTINUE_SEARCH;
        const auto address = pointers->ExceptionRecord->ExceptionAddress;
        MEMORY_BASIC_INFORMATION memory{};
        VirtualQuery(address, &memory, sizeof(memory));
        char module[MAX_PATH] = "?";
        GetModuleFileNameA(static_cast<HMODULE>(memory.AllocationBase), module, sizeof(module));
        const auto offset = static_cast<uintptr_t>(static_cast<char*>(address) - static_cast<char*>(memory.AllocationBase));
        report("CRASH", std::format("{}: {:#010x} at {}+{:#x}", current_step, code, module, offset).c_str());
        return EXCEPTION_EXECUTE_HANDLER;
    }
}

// Runs every scan in a client whose own code has not started. Returns 0 if all resolved, 1 if not, 3 on a crash.
extern "C" __declspec(dllexport) int __cdecl TestHooks(const wchar_t* gwca_path, const Report on_report)
{
    report = on_report;
    if (!GW::Runtime::LoadGWCA(gwca_path)) return 4;
    GW::RegisterPanicHandler(OnPanic, nullptr);
    if (!GW::Initialize()) return 4;

    auto crashed = false;
    auto steps = 0;
    const auto run = [&](const char* name, auto step) {
        current_step = name;
        ++steps;
        if (!RunWithFaultFilter(step, OnFault)) crashed = true;
    };
    run("Logger", [] { Log::CreateHooks(); });
    run("GameWorldCompositor", [] { GameWorldCompositor::CreateHooks(); });
    for (const auto module : GWToolbox::GetEveryModule()) {
        run(module->Name(), [module] { module->CreateHooks(); });
    }

    report("checked", std::format("{} modules and utilities", steps).c_str());
    const auto failures = Log::GetScanFailures();
    if (!failures.empty()) report("FAILURES", failures.c_str());
    return crashed ? 3 : failures.empty() ? 0 : 1;
}

#endif
