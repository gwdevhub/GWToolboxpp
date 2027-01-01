#include "stdafx.h"

#include <GWCA/GameEntities/Camera.h>

#include <GWCA/Managers/CameraMgr.h>
#include <GWCA/Managers/UIMgr.h>

#include <GWToolbox.h>

#include "CameraUnlockModule.h"
#include <Defines.h>
#include <Keys.h>
#include <Utils/GuiUtils.h>
#include <Utils/TextUtils.h>
#include <GWCA/Utilities/Hooker.h>
#include <GWCA/Utilities/Scanner.h>

namespace {
    const float default_cam_speed = 1000.f;            // 600 units per sec
    const float rotation_speed = DirectX::XM_PI / 3.f; // 6 seconds for full rotation
    const float translation_smoothing_rate = 10.f;
    const float rotation_smoothing_rate = 6.f;

    const float default_max_distance = 900.f;

    CameraUnlockModule::Settings settings;

    GW::HookEntry ChatCmdHookEntry;
    std::vector<GW::Camera*> last_camera_by_mode(10);

    typedef void(__cdecl* OnSetCameraMode_pt)(uint32_t camera_mode, bool enabled);
    OnSetCameraMode_pt OnSetCameraMode_Func = nullptr, OnSetCameraMode_Ret = nullptr;

    typedef void(__cdecl* SetRotationSpeed_pt)(float speed);
    SetRotationSpeed_pt SetRotationSpeed_Func = nullptr, SetRotationSpeed_Ret = nullptr;

    void OnSetRotationSpeed(float speed) {
        GW::Hook::EnterHook();
        SetRotationSpeed_Ret(speed * settings.rotation_speed_multiplier);
        GW::Hook::LeaveHook();
    }

    void ApplyRotationSpeed(float multiplier) {
        if (!SetRotationSpeed_Ret) return;
        const auto preference_speed = static_cast<int32_t>(GW::UI::GetPreference(GW::UI::NumberPreference::CameraRotationSpeed));
        SetRotationSpeed_Ret(static_cast<float>(preference_speed) / 100.f * multiplier);
    }

    void OnSetCameraMode(uint32_t camera_mode, bool enabled) {
        GW::Hook::EnterHook();
        const auto cam = GW::CameraMgr::GetCamera();
        if (!cam) {
            OnSetCameraMode_Ret(camera_mode, enabled);
            return GW::Hook::LeaveHook();
        }
        uint32_t old_mode = cam->camera_mode;
        if (cam->controller && cam->camera_mode != camera_mode) {
            auto cpy = new GW::Camera();
            memcpy(cpy, cam, sizeof(*cam));
            if (last_camera_by_mode[cam->camera_mode]) {
                delete last_camera_by_mode[cam->camera_mode];
            }
            last_camera_by_mode[cam->camera_mode] = cpy;
            
        }
        OnSetCameraMode_Ret(camera_mode, enabled);
        if (cam->camera_mode != old_mode && last_camera_by_mode[cam->camera_mode] && cam->camera_mode == 0) {
            // We can't just do it here because there is further logic in the chain that resets the camera position now that we're alive

        }
        GW::Hook::LeaveHook();
    }

    typedef void(__fastcall* GetCameraEye_pt)(void* cam, void* edx, uint32_t flag, void* out_pos, void* out_look, void* out_fov);
    GetCameraEye_pt GetCameraEye_Func = nullptr, GetCameraEye_Ret = nullptr;

    float SanitizePitch(const float pitch) {
        if (pitch != pitch) return 0.f; // NaN
        return std::clamp(pitch, -1.f, 1.f);
    }

    void __fastcall OnGetCameraEye(void* cam_ptr, void* edx, uint32_t flag, void* out_pos, void* out_look, void* out_fov) {
        GW::Hook::EnterHook();
        const auto cam = GW::CameraMgr::GetCamera();
        if (cam) {
            cam->pitch = SanitizePitch(cam->pitch);
            cam->pitch_to_go = SanitizePitch(cam->pitch_to_go);
            // If an earlier frame already produced a NaN eye position, fall back to the
            // focus point for this frame so the ray-march gets a finite coordinate.
            const auto& p = cam->position;
            if (p.x != p.x || p.y != p.y || p.z != p.z) {
                cam->position = cam->look_at_target;
            }
        }
        GetCameraEye_Ret(cam_ptr, edx, flag, out_pos, out_look, out_fov);
        GW::Hook::LeaveHook();
    }

    bool ForwardMovement(float amount, bool true_forward)
    {
        const auto cam = GW::CameraMgr::GetCamera();
        if (!(cam && amount != .0f)) return false;
        if (true_forward) {
            float pitchX = sqrtf(1.f - cam->pitch * cam->pitch);
            cam->look_at_target.x += amount * pitchX * cosf(cam->yaw);
            cam->look_at_target.y += amount * pitchX * sinf(cam->yaw);
            cam->look_at_target.z += amount * cam->pitch;
        }
        else {
            cam->look_at_target.x += amount * cosf(cam->yaw);
            cam->look_at_target.y += amount * sinf(cam->yaw);
        }
        return true;
    }

    bool VerticalMovement(float amount)
    {
        const auto cam = GW::CameraMgr::GetCamera();
        return cam ? cam->look_at_target.z += amount, true : false;
    }

    bool SideMovement(float amount)
    {
        const auto cam = GW::CameraMgr::GetCamera();
        if (!(cam && amount != .0f)) return false;
        cam->look_at_target.x += amount * -sinf(cam->yaw);
        cam->look_at_target.y += amount * cosf(cam->yaw);
        return true;
    }



    bool RotateMovement(float angle)
    {
        if (angle == 0.f) return false;
        // rotation with fixed z (vertical axe)
        const auto cam = GW::CameraMgr::GetCamera();
        if (!cam) return false;
        float pos_x = cam->position.x;
        float pos_y = cam->position.y;
        float px = cam->look_at_target.x - pos_x;
        float py = cam->look_at_target.y - pos_y;

        GW::Vec3f newPos;
        newPos.x = pos_x + (cosf(angle) * px - sinf(angle) * py);
        newPos.y = pos_y + (sinf(angle) * px + cosf(angle) * py);
        newPos.z = cam->look_at_target.z;

        cam->SetYaw(cam->yaw + angle);
        cam->look_at_target = newPos;
        return true;
    }

    float SmoothMovement(const float current, const float target, const float delta, const float interpolation_rate)
    {
        return current + (target - current) * std::clamp(delta * interpolation_rate, 0.f, 1.f);
    }

    void CHAT_CMD_FUNC(CmdCamera)
    {
        std::wstring arg1;
        if (argc < 2)
            goto print_warning;
        arg1 = TextUtils::ToLower(argv[1]);
        if (arg1 == L"lock") {
            GW::CameraMgr::UnlockCam(false);
            return;
        }
        if (arg1 == L"unlock") {
            GW::CameraMgr::UnlockCam(true);
            Log::Flash("Use Q/E, A/D, W/S, X/Z, R and arrows for camera movement");
            return;
        }
        if (arg1 == L"fog") {
            if (argc == 3) {
                const std::wstring arg2 = TextUtils::ToLower(argv[2]);
                if (arg2 == L"on") {
                    GW::CameraMgr::SetFog(true);
                    return;
                }
                else if (arg2 == L"off") {
                    GW::CameraMgr::SetFog(false);
                    return;
                }
            }
            goto print_warning;
        }
        if (arg1 == L"speed") {
            if (argc > 2) {
                const std::wstring arg2 = TextUtils::ToLower(argv[2]);
                float speed = 0.0f;
                if (arg2 == L"default") {
                    speed = default_cam_speed;
                }
                else if (!TextUtils::ParseFloat(TextUtils::ToLower(argv[2]).c_str(), &speed)) {
                    goto print_warning;
                }
                settings.cam_speed = speed;
            }
            return Log::Flash("Camera speed is now %f", settings.cam_speed);
        }
        else if (arg1 == L"distance") {
            if (argc > 2) {
                float dist = 900.f;
                const std::wstring arg2 = TextUtils::ToLower(argv[2]);
                if (arg2 == L"default") {
                    dist = default_max_distance;
                }
                else if (!TextUtils::ParseFloat(TextUtils::ToLower(argv[2]).c_str(), &dist)) {
                    goto print_warning;
                }
                GW::CameraMgr::SetMaxDist(dist);
                settings.cam_max_distance = dist;
            }
            return Log::Flash("Camera distance is now %f", settings.cam_max_distance);
        }
    print_warning:
        Log::Warning(CameraUnlockModule::camera_syntax);
    }
}

void CameraUnlockModule::Terminate()
{
    ToolboxModule::Terminate();
    GW::Chat::DeleteCommand(&ChatCmdHookEntry);
    GW::CameraMgr::UnlockCam(false);
    ApplyRotationSpeed(1.f);
    if (OnSetCameraMode_Func) {
        GW::Hook::RemoveHook(OnSetCameraMode_Func);
    }
    if (GetCameraEye_Func) {
        GW::Hook::RemoveHook(GetCameraEye_Func);
    }
    if (SetRotationSpeed_Func) {
        GW::Hook::RemoveHook(SetRotationSpeed_Func);
    }
}

void CameraUnlockModule::CreateHooks()
{
    OnSetCameraMode_Func = (OnSetCameraMode_pt)GW::Scanner::ToFunctionStart(GW::Scanner::FindNthUseOfString("mode < arrsize(s_mode)", 1));
    if (OnSetCameraMode_Func) {
        GW::Hook::CreateHook((void**)&OnSetCameraMode_Func, OnSetCameraMode, (void**)&OnSetCameraMode_Ret);
    }
    SCAN_ASSERT(OnSetCameraMode_Func);

    GetCameraEye_Func = (GetCameraEye_pt)GW::Scanner::ToFunctionStart(GW::Scanner::FindNthUseOfString("*fov != 0.0f", 0));
    if (GetCameraEye_Func) {
        GW::Hook::CreateHook((void**)&GetCameraEye_Func, OnGetCameraEye, (void**)&GetCameraEye_Ret);
    }
    SCAN_ASSERT(GetCameraEye_Func);

    const auto set_rotation_speed_call = GW::Scanner::Find("\xff\xb3\xcc\x04\x00\x00", "xxxxxx", -5);
    SetRotationSpeed_Func = (SetRotationSpeed_pt)GW::Scanner::FunctionFromNearCall(set_rotation_speed_call);
    if (SetRotationSpeed_Func) {
        GW::Hook::CreateHook((void**)&SetRotationSpeed_Func, OnSetRotationSpeed, (void**)&SetRotationSpeed_Ret);
    }
    SCAN_ASSERT(SetRotationSpeed_Func);
}

void CameraUnlockModule::Initialize()
{
    ToolboxModule::Initialize();
    SettingsRegistry::Register(this, settings);
    GW::Chat::CreateCommand(&ChatCmdHookEntry, L"cam", CmdCamera);
    GW::Chat::CreateCommand(&ChatCmdHookEntry, L"camera", CmdCamera);
    if (OnSetCameraMode_Func) GW::Hook::EnableHooks(OnSetCameraMode_Func);
    if (GetCameraEye_Func) GW::Hook::EnableHooks(GetCameraEye_Func);
    if (SetRotationSpeed_Func) GW::Hook::EnableHooks(SetRotationSpeed_Func);
}
void CameraUnlockModule::LoadSettings(SettingsDoc& doc, ToolboxIni* legacy) {
    ToolboxModule::LoadSettings(doc, legacy);
    doc.GetStruct(Name(), settings);
    // Pre-2026 builds persisted these under [Chat Commands]; any newer value wins
    if (legacy && !doc.HasSection(Name()) && !legacy->SectionExists(Name())) {
        settings.cam_speed = static_cast<float>(legacy->GetDoubleValue("Chat Commands", "cam_speed", settings.cam_speed));
        settings.forward_fix_z = legacy->GetBoolValue("Chat Commands", "forward_fix_z", settings.forward_fix_z);
    }
    settings.cam_max_distance = std::clamp(settings.cam_max_distance, 25.f, 5000.f);
    GW::CameraMgr::SetMaxDist(settings.cam_max_distance);
    settings.rotation_speed_multiplier = std::clamp(settings.rotation_speed_multiplier, 0.5f, 5.f);
    ApplyRotationSpeed(settings.rotation_speed_multiplier);
}

void CameraUnlockModule::SaveSettings(SettingsDoc& doc)
{
    ToolboxModule::SaveSettings(doc);
    doc.SetStruct(Name(), settings);
}

void CameraUnlockModule::DrawSettingsInternal()
{
    ToolboxModule::DrawSettingsInternal();
    ImGui::Text("'/cam unlock' options");
    ImGui::Indent();
    ImGui::Checkbox("Fix height when moving forward", &settings.forward_fix_z);
    ImGui::CheckboxWithHelp("Camera movement smoothing", &settings.camera_smoothing, "Smooths camera acceleration and deceleration using Guild Wars' native camera interpolation rate.");
    ImGui::InputFloat("Camera speed", &settings.cam_speed);
    ImGui::Unindent();
    if (ImGui::InputFloat("Camera max distance", &settings.cam_max_distance, 100.f, 100.f, "%.f")) {
        settings.cam_max_distance = std::clamp(settings.cam_max_distance, 25.f, 5000.f);
        GW::CameraMgr::SetMaxDist(settings.cam_max_distance);
    }
    if (ImGui::SliderFloat("Camera speed multiplier", &settings.rotation_speed_multiplier, 0.5f, 5.f, "%.2fx")) {
        ApplyRotationSpeed(settings.rotation_speed_multiplier);
    }
    ImGui::ShowHelp("Scales how fast the camera turns when you drag with the right mouse button.\nMultiplies the Camera Rotate Speed setting in Guild Wars.");
}

bool CameraUnlockModule::WndProc(const UINT Message, const WPARAM wParam, const LPARAM) {
    if (!GW::CameraMgr::GetCameraUnlock()) {
        return false;
    }
    if (GW::Chat::GetIsTyping()) {
        return false;
    }
    if (ImGui::GetIO().WantTextInput) {
        return false;
    }

    switch (Message) {
        case WM_KEYDOWN:
        case WM_KEYUP:
            switch (wParam) {
                case VK_A:
                case VK_D:
                case VK_E:
                case VK_Q:
                case VK_R:
                case VK_S:
                case VK_W:
                case VK_X:
                case VK_Z:

                case VK_ESCAPE:
                case VK_UP:
                case VK_DOWN:
                case VK_LEFT:
                case VK_RIGHT:
                    return true;
            }
    }
    return false;

}

void CameraUnlockModule::Update(float delta) {
    static float smoothed_forward = 0.f;
    static float smoothed_vertical = 0.f;
    static float smoothed_rotate = 0.f;
    static float smoothed_side = 0.f;

    if (delta == 0.f) {
        return;
    }
    // Update runs on the game thread, which outlives the ImGui context; no context means no text input
    if (GW::CameraMgr::GetCameraUnlock() && !GW::Chat::GetIsTyping() && !(ImGui::GetCurrentContext() && ImGui::GetIO().WantTextInput)) {
        static bool keep_forward;

        float forward = 0;
        float vertical = 0;
        float rotate = 0;
        float side = 0;
        if (ImGui::IsKeyDown(ImGuiKey_W) || ImGui::IsKeyDown(ImGuiKey_UpArrow) || keep_forward) {
            forward += 1.0f;
        }
        if (ImGui::IsKeyDown(ImGuiKey_S) || ImGui::IsKeyDown(ImGuiKey_DownArrow)) {
            forward -= 1.0f;
        }
        if (ImGui::IsKeyDown(ImGuiKey_Q)) {
            side += 1.0f;
        }
        if (ImGui::IsKeyDown(ImGuiKey_E)) {
            side -= 1.0f;
        }
        if (ImGui::IsKeyDown(ImGuiKey_Z)) {
            vertical -= 1.0f;
        }
        if (ImGui::IsKeyDown(ImGuiKey_X)) {
            vertical += 1.0f;
        }
        if (ImGui::IsKeyDown(ImGuiKey_A) || ImGui::IsKeyDown(ImGuiKey_LeftArrow)) {
            rotate += 1.0f;
        }
        if (ImGui::IsKeyDown(ImGuiKey_D) || ImGui::IsKeyDown(ImGuiKey_RightArrow)) {
            rotate -= 1.0f;
        }
        if (ImGui::IsKeyDown(ImGuiKey_R)) {
            keep_forward = true;
        }

        if (ImGui::IsKeyDown(ImGuiKey_W) || ImGui::IsKeyDown(ImGuiKey_UpArrow) || ImGui::IsKeyDown(ImGuiKey_S) || ImGui::IsKeyDown(ImGuiKey_DownArrow) || ImGui::IsKeyDown(ImGuiKey_Escape)) {
            keep_forward = false;
        }

        if (GWToolbox::Instance().right_mouse_down && rotate != 0.f) {
            side = rotate;
            rotate = 0.f;
        }

        if (settings.camera_smoothing) {
            smoothed_forward = SmoothMovement(smoothed_forward, forward, delta, translation_smoothing_rate);
            smoothed_vertical = SmoothMovement(smoothed_vertical, vertical, delta, translation_smoothing_rate);
            smoothed_rotate = SmoothMovement(smoothed_rotate, rotate, delta, rotation_smoothing_rate);
            smoothed_side = SmoothMovement(smoothed_side, side, delta, translation_smoothing_rate);
            forward = smoothed_forward;
            vertical = smoothed_vertical;
            rotate = smoothed_rotate;
            side = smoothed_side;
        }
        else {
            smoothed_forward = forward;
            smoothed_vertical = vertical;
            smoothed_rotate = rotate;
            smoothed_side = side;
        }

        ForwardMovement(forward * delta * settings.cam_speed, !settings.forward_fix_z);
        VerticalMovement(vertical * delta * settings.cam_speed);
        RotateMovement(rotate * delta * rotation_speed);
        SideMovement(side * delta * settings.cam_speed);
        GW::CameraMgr::UpdateCameraPos();
    }
    else {
        smoothed_forward = 0.f;
        smoothed_vertical = 0.f;
        smoothed_rotate = 0.f;
        smoothed_side = 0.f;
    }
}
