#include "stdafx.h"

#include <GWCA/Utilities/Scanner.h>

#include "KeyboardLanguageFix.h"

namespace {
    HKL* game_keyboard_layout = nullptr;
}

void KeyboardLanguageFix::CreateHooks()
{
    const auto keyboard_layout_operand = GW::Scanner::Find("\x81\xe6\xff\xff\xff\x7f\x85\xc0", "xxxxxxxx", -0x4);
    game_keyboard_layout = keyboard_layout_operand ? *(HKL**)keyboard_layout_operand : nullptr;
    SCAN_ASSERT(keyboard_layout_operand);
}

void KeyboardLanguageFix::Initialize()
{
    ToolboxModule::Initialize();

    const auto en_us_keyboard_name = "00000409";
    const auto address = game_keyboard_layout;
    if (!address) {
        Log::Error("Failed to find keyboard layout address");
        return;
    }
    Log::Log("Keyboard layout address %p, %p", address, *address);
    if (*address) {
        Log::Log("Failed to intercept keyboard layout override; Guild Wars has already set the keyboard language");
        return;
    }
    HKL loaded_languages[0xff];
    const auto keyboard_languages_count = GetKeyboardLayoutList(_countof(loaded_languages), loaded_languages);
    if (!keyboard_languages_count) {
        Log::Error("Failed to GetKeyboardLayoutList, GetLastError = %#08x", GetLastError());
        return;
    }
    const auto current_keyboard_layout = GetKeyboardLayout(0);
    char layout_name[KL_NAMELENGTH];
    for (auto i = 0; i < keyboard_languages_count; i++) {
        if (!ActivateKeyboardLayout(loaded_languages[i], 0)) {
            Log::Error("Failed to ActivateKeyboardLayout, GetLastError = %#08x", GetLastError());
            return;
        }
        if (!GetKeyboardLayoutNameA(layout_name)) {
            Log::Error("Failed to GetKeyboardLayoutNameA, GetLastError = %#08x", GetLastError());
            return;
        }
        if (strcmp(layout_name, en_us_keyboard_name) == 0) {
            return;
        }
    }
    ActivateKeyboardLayout(current_keyboard_layout, 0);
    *address = current_keyboard_layout;
}
