#pragma once

#include <ToolboxModule.h>

class FpsFix : public ToolboxModule {
    FpsFix() = default;
    ~FpsFix() override = default;

public:
    static FpsFix& Instance()
    {
        static FpsFix instance;
        return instance;
    }

    [[nodiscard]] const char* Name() const override { return "Fps Fix"; }
    [[nodiscard]] const char* Description() const override { return "Guild Wars limits FPS to 90 even if your monitor refresh rate is higher; this fixes it. Also sets the frame limit Guild Wars uses while its window is in the background."; }

    struct Settings {
        int background_fps_limit = 60;
    };

    void Initialize() override;
    void Terminate() override;
    void LoadSettings(SettingsDoc& doc, ToolboxIni* legacy) override;
    void SaveSettings(SettingsDoc& doc) override;
    void DrawSettingsInternal() override;
};
