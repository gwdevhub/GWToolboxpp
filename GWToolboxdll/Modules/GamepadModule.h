#pragma once

#include <ToolboxModule.h>

class GamepadModule : public ToolboxModule {
    GamepadModule() = default;
    ~GamepadModule() override = default;

public:
    static GamepadModule& Instance()
    {
        static GamepadModule instance;
        return instance;
    }

    [[nodiscard]] const char* Name() const override { return "Gamepad Module"; }
    [[nodiscard]] const char* SettingsName() const override { return "Game Settings"; }
    [[nodiscard]] const char* Description() const override { return "Enables gamepad interaction with toolbox"; }
    [[nodiscard]] const char* Icon() const override { return ICON_FA_GAMEPAD; }

    void LoadSettings(SettingsDoc& doc, ToolboxIni* legacy) override;
    void SaveSettings(SettingsDoc& doc) override;
    void DrawSettingsInternal() override;
    void SignalTerminate() override;
    void Update(float delta) override;
};
