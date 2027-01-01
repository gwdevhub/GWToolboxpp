#pragma once

#include <ToolboxModule.h>

class ToolboxIni;

class CameraUnlockModule : public ToolboxModule {
    CameraUnlockModule() = default;
    ~CameraUnlockModule() = default;

public:
    static CameraUnlockModule& Instance()
    {
        static CameraUnlockModule instance;
        return instance;
    }

    static constexpr const char* camera_syntax = "'/camera (lock|unlock)' to lock or unlock the camera.\n"
                                                 "'/camera fog (on|off)' sets game fog effect on or off.\n"
                                                 "'/camera speed [number|default]' sets camera speed when camera is unlocked.\n"
                                                 "'/camera distance [number|default]' sets camera max distance in gwinches.";

    [[nodiscard]] const char* Name() const override { return "Camera Unlock"; }
    [[nodiscard]] const char* Description() const override { return "Allows free-roaming camera functionality via /cam unlock, and other camera related functions"; }
    [[nodiscard]] const char* Icon() const override { return ICON_FA_CAMERA; }
    [[nodiscard]] const char* SettingsName() const override { return "Camera Settings"; }

    struct Settings {
        bool forward_fix_z = true;
        bool camera_smoothing = false;
        float cam_speed = 1000.f;
        float cam_max_distance = 900.f;
        float rotation_speed_multiplier = 1.f;
    };

    void CreateHooks() override;
    void Initialize() override;

    void Terminate() override;

    void Update(float) override;

    void LoadSettings(SettingsDoc& doc, ToolboxIni* legacy) override;

    void SaveSettings(SettingsDoc& doc) override;

    void DrawSettingsInternal() override;

    bool WndProc(UINT Message, WPARAM wParam, LPARAM lParam) override;

};
