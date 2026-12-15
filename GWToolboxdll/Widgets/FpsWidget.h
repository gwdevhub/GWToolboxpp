#pragma once

#include <ToolboxWidget.h>

class FpsWidget : public ToolboxWidget {
    FpsWidget() = default;
    ~FpsWidget() override = default;

public:
    static FpsWidget& Instance()
    {
        static FpsWidget instance;
        return instance;
    }

    [[nodiscard]] const char* Name() const override { return "FPS"; }
    [[nodiscard]] const char* Description() const override { return "Shows the client's current frame rate"; }
    [[nodiscard]] const char* Icon() const override { return ICON_FA_TACHOMETER_ALT; }

    struct Settings {
        float text_size = 24.f;
        Colors::SettingColor text_color = IM_COL32_WHITE;
    };

    void Initialize() override;
    void LoadSettings(SettingsDoc& doc, ToolboxIni* legacy) override;
    void SaveSettings(SettingsDoc& doc) override;
    void Draw(IDirect3DDevice9* device) override;
    void DrawSettingsInternal() override;
};
