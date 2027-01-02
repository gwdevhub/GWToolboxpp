#include "stdafx.h"
#include <atomic>
#include <Xinput.h>
#include "GamepadModule.h"

#include <GWCA/Managers/MemoryMgr.h>
#include <GWCA/Managers/UIMgr.h>
#include <Timer.h>
#include <Defines.h>
#include <Module.h>
#include <ImGuiAddons.h>
#include <GWCA/Utilities/Hooker.h>
#include <Utils/SettingsDoc.h>

namespace {
    std::atomic_bool block_controller_input = false;
    GW::Vec2f last_gamepad_cursor_pos;
    GW::Vec2f gamepad_cursor_pos_client;
    bool was_in_cursor_mode = false;

    using XInputGetState_pt = DWORD(WINAPI*)(DWORD dwUserIndex, XINPUT_STATE* pState);
    XInputGetState_pt XInputGetState_Func = nullptr, XInputGetState_Ret = nullptr;

    clock_t XINPUT_GAMEPAD_A_HELD = 0;

    bool noop_true(void*)
    {
        return true;
    }

    DWORD WINAPI OnXInputGetState(DWORD dwUserIndex, XINPUT_STATE* pState) {
        GW::Hook::EnterHook();
        DWORD ret = ERROR_DEVICE_NOT_CONNECTED;
        if (!block_controller_input.load(std::memory_order_relaxed) && GW::MemoryMgr::GetGWWindowHandle() == GetActiveWindow()) {
            ret = XInputGetState_Ret(dwUserIndex, pState);
        }
        GW::Hook::LeaveHook();
        return ret;
    }

    void HookXInput() {
        if (XInputGetState_Func) return;
        static clock_t last_attempt = 0;
        if (last_attempt && TIMER_DIFF(last_attempt) < 1000) return;
        last_attempt = TIMER_INIT();
        XInputGetState_Func = GetModuleFunctionW<XInputGetState_pt>(L"xinput1_4.dll", "XInputGetState");
        if (XInputGetState_Func) {
            GW::Hook::CreateHook((void**)&XInputGetState_Func, OnXInputGetState, (void**)&XInputGetState_Ret);
            GW::Hook::EnableHooks(XInputGetState_Func);
        }
    }

    bool GetGamepadCursorPos(GW::Vec2f* screen_pos)
    {
        if (!GW::UI::IsInControllerCursorMode()) return false;
        const auto root = GW::UI::GetRootFrame();
        const auto frame = GW::UI::GetChildFrame(root, 0, 0);
        if (!frame) return false;
        const auto top_left = frame->position.GetTopLeftOnScreen(root);
        const auto bottom_right = frame->position.GetBottomRightOnScreen(root);
        const auto height = bottom_right.y - top_left.y;
        *screen_pos = {top_left.x, top_left.y + height};
        return true;
    }

    bool GetGamepadState(_XINPUT_GAMEPAD* gamepad)
    {
        static XINPUT_STATE state;
        memset(&state, 0, sizeof(XINPUT_STATE));
        bool success = false;

        for (DWORD i = 0; i < XUSER_MAX_COUNT; i++) {
            if (!(XInputGetState_Func && XInputGetState_Func(i, &state) == ERROR_SUCCESS)) continue;
            if (!success) {
                memset(gamepad, 0, sizeof(*gamepad));
                success = true;
            }
            gamepad->bLeftTrigger |= state.Gamepad.bLeftTrigger;
            gamepad->bRightTrigger |= state.Gamepad.bRightTrigger;
            gamepad->wButtons |= state.Gamepad.wButtons;
            gamepad->sThumbLX |= state.Gamepad.sThumbLX;
            gamepad->sThumbLY |= state.Gamepad.sThumbLY;
            gamepad->sThumbRX |= state.Gamepad.sThumbRX;
            gamepad->sThumbRY |= state.Gamepad.sThumbRY;
        }
        return success;
    }
}

void GamepadModule::LoadSettings(SettingsDoc& doc, ToolboxIni* legacy)
{
    ToolboxModule::LoadSettings(doc, legacy);
    auto block = false;
    doc.Get(Name(), VAR_NAME(block_controller_input), block);
    block_controller_input.store(block, std::memory_order_relaxed);
}

void GamepadModule::SaveSettings(SettingsDoc& doc)
{
    ToolboxModule::SaveSettings(doc);
    doc.Set(Name(), VAR_NAME(block_controller_input), block_controller_input.load(std::memory_order_relaxed));
}

void GamepadModule::DrawSettingsInternal()
{
    auto block = block_controller_input.load(std::memory_order_relaxed);
    if (ImGui::CheckboxWithHelp("Block controller input", &block, "Ignore controller input even when Guild Wars has focus.")) {
        block_controller_input.store(block, std::memory_order_relaxed);
    }
}

void GamepadModule::SignalTerminate()
{
    block_controller_input.store(false, std::memory_order_relaxed);
}

void GamepadModule::Update(float delta)
{
    (void)delta;
    HookXInput();
    // Update runs on the game thread, which outlives the ImGui context; everything below touches it
    if (!ImGui::GetCurrentContext()) {
        return;
    }
    static XINPUT_GAMEPAD prev_state;
    const auto controller_input_blocked = block_controller_input.load(std::memory_order_relaxed);
    if (controller_input_blocked || !GetGamepadCursorPos(&gamepad_cursor_pos_client)) {
        if (was_in_cursor_mode && ImGui::ShowingContextMenu()) {
            ImGui::SetContextMenu(noop_true);
        }
        if (controller_input_blocked) {
            prev_state = {};
        }
        XINPUT_GAMEPAD_A_HELD = 0;
        was_in_cursor_mode = false;
        return;
    }
    was_in_cursor_mode = true;

    auto& io = ImGui::GetIO();
    io.MousePos = gamepad_cursor_pos_client;

    bool cursor_moved = last_gamepad_cursor_pos != gamepad_cursor_pos_client;
    last_gamepad_cursor_pos = gamepad_cursor_pos_client;

    if (cursor_moved) {
        XINPUT_GAMEPAD_A_HELD = 0;
    }
    if (XINPUT_GAMEPAD_A_HELD && TIMER_DIFF(XINPUT_GAMEPAD_A_HELD) > 500) {
        const LPARAM mouse_lparam = MAKELPARAM(static_cast<int>(gamepad_cursor_pos_client.x), static_cast<int>(gamepad_cursor_pos_client.y));
        auto hwnd = GW::MemoryMgr::GetGWWindowHandle();
        SendMessage(hwnd, WM_GW_RBUTTONCLICK, 0, mouse_lparam);
        XINPUT_GAMEPAD_A_HELD = 0;
    }

    static XINPUT_GAMEPAD state;
    if (GetGamepadState(&state)) {
        const auto current_buttons_held = state.wButtons;
        const auto prev_buttons_held = prev_state.wButtons;
        if (current_buttons_held != prev_buttons_held) {
            if ((current_buttons_held & XINPUT_GAMEPAD_A) != (prev_buttons_held & XINPUT_GAMEPAD_A)) {
                if ((current_buttons_held & XINPUT_GAMEPAD_A)) {
                    if (!XINPUT_GAMEPAD_A_HELD) {
                        XINPUT_GAMEPAD_A_HELD = TIMER_INIT();
                    }
                }
                else if (XINPUT_GAMEPAD_A_HELD != 0) {
                    const LPARAM mouse_lparam = MAKELPARAM(static_cast<int>(gamepad_cursor_pos_client.x), static_cast<int>(gamepad_cursor_pos_client.y));
                    auto hwnd = GW::MemoryMgr::GetGWWindowHandle();
                    SendMessage(hwnd, WM_LBUTTONDOWN, 0, mouse_lparam);
                    SendMessage(hwnd, WM_LBUTTONUP, 0, mouse_lparam);
                    XINPUT_GAMEPAD_A_HELD = 0;
                }
            }
            prev_state = state;
        }

    }
}
