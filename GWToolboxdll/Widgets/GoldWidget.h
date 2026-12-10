#pragma once

#include <ToolboxWidget.h>

class GoldWidget : public ToolboxWidget {
    GoldWidget() = default;
    ~GoldWidget() override = default;

public:
    static GoldWidget& Instance()
    {
        static GoldWidget instance;
        return instance;
    }

    [[nodiscard]] const char* Name() const override { return "Gold"; }
    [[nodiscard]] const char* Description() const override { return "Shows the platinum and gold carried by your character and held in storage"; }
    [[nodiscard]] const char* Icon() const override { return ICON_FA_COINS; }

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
