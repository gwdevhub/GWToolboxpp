#pragma once

#include <ToolboxWindow.h>

class EnvironmentAndLightingWindow : public ToolboxWindow {
    EnvironmentAndLightingWindow() = default;
    ~EnvironmentAndLightingWindow() override = default;

public:
    static EnvironmentAndLightingWindow& Instance()
    {
        static EnvironmentAndLightingWindow instance;
        return instance;
    }

    [[nodiscard]] const char* Name() const override { return "Environment and Lighting"; }
    [[nodiscard]] const char* Description() const override { return "Brings the game's sky through the hours and relights the world with a day and night cycle, sun and fire shadows, and regional colours."; }
    [[nodiscard]] const char* Icon() const override { return ICON_FA_CLOUD_SUN; }

    void Initialize() override;
    void Terminate() override;
    void Update(float delta) override;
    void Draw(IDirect3DDevice9* device) override;

    void OnDeviceReset(IDirect3DDevice9* device);
};
