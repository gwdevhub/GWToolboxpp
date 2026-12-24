#include "stdafx.h"

#include <GWCA/Utilities/Hooker.h>
#include <GWCA/Utilities/Scanner.h>
#include <GWCA/Managers/GameThreadMgr.h>
#include <GWCA/Managers/MemoryMgr.h>
#include <GWCA/Managers/RenderMgr.h>

#include <Utils/SettingsRegistry.h>

#include "FpsFix.h"

namespace {
    FpsFix::Settings settings;
    // The game asks for this cap whenever its window loses focus, and for none when it regains it.
    constexpr uint32_t kBackgroundCap = 60;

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
            focus_cap = static_cast<uint32_t>(settings.background_fps_limit);
        }
        ApplyFrameLimit_Ret(focus_cap);
        GW::Hook::LeaveHook();
    }

    int ClampBackgroundLimit(const int limit)
    {
        return limit <= 0 ? 0 : std::clamp(limit, 15, 400);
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
void FpsFix::Initialize() {
    ToolboxModule::Initialize();
    SettingsRegistry::Register(this, settings);

    SetFrameLimit_Func = (SetFrameLimit_pt)GW::Scanner::ToFunctionStart(GW::Scanner::Find("\x6a\x00\x68\x40\x42\x0f\x00\xe8", "xxxxxxxx", 0));
    if (SetFrameLimit_Func) {
        GW::Hook::CreateHook((void**)&SetFrameLimit_Func, OnSetFrameLimit, (void**)&SetFrameLimit_Ret);
        GW::Hook::EnableHooks(SetFrameLimit_Func);
    }
    ApplyFrameLimit_Func = (ApplyFrameLimit_pt)GW::Scanner::Find("\x55\x8b\xec\x56\x8b\x75\x08\x85\xf6\x75\x05\xbe\x90\x01\x00\x00", "xxxxxxxxxxxxxxxx", 0);
    if (ApplyFrameLimit_Func) {
        GW::Hook::CreateHook((void**)&ApplyFrameLimit_Func, OnApplyFrameLimit, (void**)&ApplyFrameLimit_Ret);
        GW::Hook::EnableHooks(ApplyFrameLimit_Func);
    }
#ifdef _DEBUG
    ASSERT(SetFrameLimit_Func);
    ASSERT(ApplyFrameLimit_Func);
#endif
}
void FpsFix::Terminate()
{
    ToolboxModule::Terminate();

    if (ApplyFrameLimit_Ret && settings.background_fps_limit != static_cast<int>(kBackgroundCap) && GetForegroundWindow() != GW::MemoryMgr::GetGWWindowHandle()) {
        ApplyFrameLimit_Ret(kBackgroundCap);
    }
    GW::Hook::RemoveHook(SetFrameLimit_Func);
    GW::Hook::RemoveHook(ApplyFrameLimit_Func);
}

void FpsFix::LoadSettings(SettingsDoc& doc, ToolboxIni* legacy)
{
    ToolboxModule::LoadSettings(doc, legacy);
    doc.GetStruct(Name(), settings);
    settings.background_fps_limit = ClampBackgroundLimit(settings.background_fps_limit);
    ReapplyFrameLimit();
}

void FpsFix::SaveSettings(SettingsDoc& doc)
{
    ToolboxModule::SaveSettings(doc);
    doc.SetStruct(Name(), settings);
}

void FpsFix::DrawSettingsInternal()
{
    ImGui::SetNextItemWidth(120.f * ImGui::FontScale());
    if (ImGui::InputInt("Background frame limit", &settings.background_fps_limit, 5, 30)) {
        settings.background_fps_limit = ClampBackgroundLimit(settings.background_fps_limit);
        ReapplyFrameLimit();
    }
    ImGui::ShowHelp("The frame limit Guild Wars uses while its window is not focused, from 15 to 400.\nThe game's own is 60. Set 0 to keep your normal frame limit in the background.");
}
