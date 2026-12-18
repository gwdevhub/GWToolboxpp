#pragma once

#include <GWCA/Constants/Constants.h>

#include <ToolboxWidget.h>
#include <Widgets/MapOverlay.h>

namespace GW {
    struct GamePos;
    struct Vec2f;
    namespace Constants {
        enum class MapID : uint32_t;
    }
}

class WorldMapWidget : public ToolboxWidget {
    WorldMapWidget() = default;
    ~WorldMapWidget() override = default;

public:
    static WorldMapWidget& Instance()
    {
        static WorldMapWidget w;
        return w;
    }

    void Initialize() override;

    void SignalTerminate() override;

    void RegisterSettingsContent() override { };

    [[nodiscard]] bool ShowOnWorldMap() const override { return true; }
    [[nodiscard]] const char* Name() const override { return "World Map"; }
    [[nodiscard]] const char* Icon() const override { return ICON_FA_GLOBE; }

    struct Settings {
        bool showing_all_outposts = false;
        bool highlight_locked_areas = false;
        bool show_lines_on_world_map = false;
        Colors::SettingColor locked_area_highlight_color = IM_COL32(255, 160, 0, 96);
        bool hide_captured_elites = false;
        bool show_any_elite_capture_locations = false;
        bool color_elite_icons_by_profession = true;
        // Bitmask backing the per-profession show_elite_capture_locations runtime array
        unsigned int show_elite_capture_locations_val = 0xffffffff;
        // Bitmask backing the per-campaign show_elite_capture_locations_campaign runtime array (bits 0-3: Core, Prophecies, Factions, Nightfall)
        unsigned int show_elite_capture_locations_campaign_val = 0xffffffff;
    };

    void LoadSettings(SettingsDoc& doc, ToolboxIni* legacy) override;
    void SaveSettings(SettingsDoc& doc) override;
    void Draw(IDirect3DDevice9* pDevice) override;
    void DrawSettingsInternal() override;
    bool WndProc(UINT, WPARAM, LPARAM) override;

    static void ShowAllOutposts(bool show);
    static GW::Constants::MapID GetMapIdForLocation(const GW::Vec2f& world_map_pos, GW::Constants::MapID exclude_map_id = (GW::Constants::MapID)0);
    // World-map position where `map_id`'s marker/label is shown (used to point a quest at
    // its destination map when the objective is on another map). False if it has none.
    static bool GetMapMarkerWorldPos(GW::Constants::MapID map_id, GW::Vec2f& out);
    static bool WorldMapToGamePos(const GW::Vec2f& world_map_pos, GW::GamePos& game_map_pos, GW::Constants::MapID map_id = (GW::Constants::MapID)0, GW::Constants::InstanceType instance = GW::Constants::InstanceType::Outpost);
    static bool GamePosToWorldMap(const GW::GamePos& game_map_pos, GW::Vec2f& world_map_pos, GW::Constants::MapID map_id = (GW::Constants::MapID)0, GW::Constants::InstanceType instance = GW::Constants::InstanceType::Outpost);
    static bool& ShowLinesOnWorldMap();

    // Context menu callback system — registered callbacks contribute items to the
    // world map right-click context menu. Return false to close the menu.
    using ContextMenuCallback = bool(*)();
    static void AddContextMenuCallback(ContextMenuCallback cb);
    static void RemoveContextMenuCallback(ContextMenuCallback cb);
    // Panel callback system — registered callbacks draw their options into the top-left panel while the world map is open.
    using PanelCallback = void (*)();
    static void AddPanelCallback(PanelCallback cb);
    static void RemovePanelCallback(PanelCallback cb);
    // World-map coords of the right-click that opened the context menu.
    static GW::Vec2f GetContextMenuWorldMapPos();

    // ImGui overlay callback system — registered callbacks draw into the background
    // draw list each frame the world map is showing, after the built-in markers.
    using OverlayCallback = MapOverlay::Callback;
    static void AddOverlayCallback(OverlayCallback cb);
    static void RemoveOverlayCallback(OverlayCallback cb);
    // Project world-map coords to screen space; false when the world map isn't showing
    // or is viewing a different continent than the current map's.
    static bool WorldMapToScreen(const GW::Vec2f& world_map_pos, ImVec2& out);
    static float GetPxPerWorldMapUnit();
};
