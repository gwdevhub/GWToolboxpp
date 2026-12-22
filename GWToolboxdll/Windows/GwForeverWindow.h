#pragma once

#include <ToolboxWindow.h>

class GwForeverWindow : public ToolboxWindow {
    GwForeverWindow() = default;
    ~GwForeverWindow() override = default;

public:
    static GwForeverWindow& Instance()
    {
        static GwForeverWindow instance;
        return instance;
    }

    [[nodiscard]] const char* Name() const override { return "Day and Night"; }
    [[nodiscard]] const char* Description() const override { return "Replaces the sky and relights the world with a day and night cycle, sun and fire shadows, and regional colours."; }
    [[nodiscard]] const char* Icon() const override { return ICON_FA_CLOUD_SUN; }

    void Initialize() override;
    void Terminate() override;
    void Update(float delta) override;
    void Draw(IDirect3DDevice9* device) override;

    void OnDeviceReset(IDirect3DDevice9* device);
};
