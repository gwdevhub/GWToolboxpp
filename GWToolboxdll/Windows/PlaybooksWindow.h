#pragma once

#include <vector>

#include <ToolboxWindow.h>

#include <Windows/Playbooks/PlaybookFile.h>

class PlaybooksWindow : public ToolboxWindow {
    PlaybooksWindow() = default;
    ~PlaybooksWindow() override = default;

public:
    static PlaybooksWindow& Instance()
    {
        static PlaybooksWindow instance;
        return instance;
    }

    [[nodiscard]] const char* Name() const override { return "Playbooks"; }
    [[nodiscard]] const char* Icon() const override { return ICON_FA_BOOK; }

    bool draw_on_minimap = true;
    bool draw_on_mission_map = false;
    bool draw_on_world_map = false;
    bool draw_in_world = true;

    void Initialize() override;
    void LoadSettings(SettingsDoc& doc, ToolboxIni* legacy) override;
    void DrawSettingsInternal() override;

    void Terminate() override;
    void Draw(IDirect3DDevice9* pDevice) override;

    [[nodiscard]] std::vector<const PlaybookFile::Entry*> GetApplicablePlaybooks() const;
};
