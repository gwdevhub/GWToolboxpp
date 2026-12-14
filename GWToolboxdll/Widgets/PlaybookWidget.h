#pragma once

#include <string>
#include <vector>

#include <ToolboxWidget.h>

class PlaybookWidget : public ToolboxWidget {
    PlaybookWidget()
    {
        lock_move = false;
        auto_size = true;
    }

    ~PlaybookWidget() override = default;

public:
    static PlaybookWidget& Instance()
    {
        static PlaybookWidget instance;
        return instance;
    }

    [[nodiscard]] const char* Name() const override { return "Current Playbook"; }

    [[nodiscard]] const char* Icon() const override { return ICON_FA_ADDRESS_CARD; }

    struct Settings {
        bool show_when_no_playbook = false;
        bool show_distance = false;
        bool show_playbooks_button = false;
        float text_size = 18.f;
        Colors::SettingColor text_color = IM_COL32_WHITE;
    };

    void Initialize() override;
    void LoadSettings(SettingsDoc& doc, ToolboxIni* legacy) override;
    void SaveSettings(SettingsDoc& doc) override;

    void Draw(IDirect3DDevice9* pDevice) override;

    void DrawSettingsInternal() override;
};
