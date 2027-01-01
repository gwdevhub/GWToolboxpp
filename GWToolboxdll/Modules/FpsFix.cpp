#include "stdafx.h"

#include <GWCA/Utilities/Hooker.h>
#include <GWCA/Utilities/Scanner.h>
#include <GWCA/Managers/GameThreadMgr.h>
#include <GWCA/Managers/MemoryMgr.h>
#include <GWCA/Managers/RenderMgr.h>

#include "FpsFix.h"

namespace {
    // The game asks for this cap whenever its window loses focus, and for none when it regains it.
    constexpr uint32_t kBackgroundCap = 60;
    int background_fps_limit = static_cast<int>(kBackgroundCap);

    typedef void(__cdecl* SetFrameLimit_pt)(uint32_t frame_limit);
    SetFrameLimit_pt SetFrameLimit_Func = 0, SetFrameLimit_Ret = 0;
    void OnSetFrameLimit(uint32_t frame_limit)
    {
        GW::Hook::EnterHook();

        if (frame_limit == 90) {
            uint32_t monitor_frame_rate = GW::Render::GetGraphicsRendererValue(GW::Render::Metric::MonitorRefreshRate);
            if (monitor_frame_rate > frame_limit) {
                frame_limit = monitor_frame_rate;
            }
        }
        SetFrameLimit_Ret(frame_limit);
        GW::Hook::LeaveHook();
    }

    typedef void(__cdecl* ApplyFrameLimit_pt)(uint32_t focus_cap);
    ApplyFrameLimit_pt ApplyFrameLimit_Func = 0, ApplyFrameLimit_Ret = 0;
    void OnApplyFrameLimit(uint32_t focus_cap)
    {
        GW::Hook::EnterHook();
        if (focus_cap == kBackgroundCap) {
            focus_cap = static_cast<uint32_t>(background_fps_limit);
        }
        ApplyFrameLimit_Ret(focus_cap);
        GW::Hook::LeaveHook();
    }

    void ReapplyFrameLimit()
    {
        if (!ApplyFrameLimit_Func) {
            return;
        }
        GW::GameThread::Enqueue([] {
            OnApplyFrameLimit(GetForegroundWindow() == GW::MemoryMgr::GetGWWindowHandle() ? 0 : kBackgroundCap);
        });
    }
}
void FpsFix::CreateHooks()
{
    SetFrameLimit_Func = (SetFrameLimit_pt)GW::Scanner::ToFunctionStart(GW::Scanner::Find("\x6a\x00\x68\x40\x42\x0f\x00\xe8", "xxxxxxxx", 0));
    if (SetFrameLimit_Func) {
        GW::Hook::CreateHook((void**)&SetFrameLimit_Func, OnSetFrameLimit, (void**)&SetFrameLimit_Ret);
    }
    ApplyFrameLimit_Func = (ApplyFrameLimit_pt)GW::Scanner::Find("\x55\x8b\xec\x56\x8b\x75\x08\x85\xf6\x75\x05\xbe\x90\x01\x00\x00", "xxxxxxxxxxxxxxxx", 0);
    if (ApplyFrameLimit_Func) {
        GW::Hook::CreateHook((void**)&ApplyFrameLimit_Func, OnApplyFrameLimit, (void**)&ApplyFrameLimit_Ret);
    }
    SCAN_ASSERT(SetFrameLimit_Func);
    SCAN_ASSERT(ApplyFrameLimit_Func);
}

void FpsFix::Initialize() {
    ToolboxModule::Initialize();
    if (SetFrameLimit_Func) GW::Hook::EnableHooks(SetFrameLimit_Func);
    if (ApplyFrameLimit_Func) GW::Hook::EnableHooks(ApplyFrameLimit_Func);
    if (ApplyFrameLimit_Func) ReapplyFrameLimit();
}
void FpsFix::Terminate()
{
    ToolboxModule::Terminate();

    if (ApplyFrameLimit_Ret && background_fps_limit != static_cast<int>(kBackgroundCap) && GetForegroundWindow() != GW::MemoryMgr::GetGWWindowHandle()) {
        ApplyFrameLimit_Ret(kBackgroundCap);
    }
    GW::Hook::RemoveHook(SetFrameLimit_Func);
    GW::Hook::RemoveHook(ApplyFrameLimit_Func);
}

int FpsFix::SetBackgroundFrameLimit(const int limit)
{
    const auto applied = limit <= 0 ? 0 : std::clamp(limit, 15, 400);
    if (applied != background_fps_limit) {
        background_fps_limit = applied;
        ReapplyFrameLimit();
    }
    return applied;
}
