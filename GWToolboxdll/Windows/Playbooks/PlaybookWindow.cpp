#include "stdafx.h"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <format>
#include <limits>
#include <optional>
#include <string_view>
#include <utility>

#include <GWCA/GameContainers/GamePos.h>

#include <ImGuiAddons.h>
#include <Logger.h>
#include <Modules/Resources.h>
#include <Utils/GuiUtils.h>
#include <Windows/Playbooks/ContinentTiles.h>
#include <Windows/Playbooks/PlaybookFile.h>
#include <Windows/Playbooks/PlaybookGeometry.h>
#include <Windows/Playbooks/PlaybookMap.h>
#include <Utils/ProfessionPicker.h>
#include <Utils/SkillPicker.h>
#include <Windows/Pathfinding/PathfindingWindow.h>
#include <Utils/TextUtils.h>
#include <Modules/GwDatModule.h>
#include <Widgets/WorldMapWidget.h>
#include <Windows/Playbooks/PlaybookWindow.h>

#include <GWCA/GameEntities/Map.h>
#include <GWCA/Managers/MapMgr.h>

namespace {
    ImVec4 walkable_tint = ImVec4(70.f / 255.f, 110.f / 255.f, 85.f / 255.f, 150.f / 255.f);

    constexpr float min_zoom = 0.002f;
    constexpr float max_zoom = 8.f;
    constexpr float zoom_step = 1.15f;
    constexpr float rotate_step = 0.01f;

    ImU32 WithEnabledAlpha(const ImU32 color, const bool enabled)
    {
        if (enabled) return color;
        const ImU32 alpha = ((color & IM_COL32_A_MASK) >> IM_COL32_A_SHIFT) / 3;
        return (color & ~IM_COL32_A_MASK) | (alpha << IM_COL32_A_SHIFT);
    }
    constexpr float marker_pick_radius = 10.f;
    constexpr float drag_threshold = 4.f;
    constexpr size_t lines_max_length = 4096;
    constexpr size_t name_max_length = 128;
    constexpr Color default_drawing_color = IM_COL32(255, 200, 60, 230);
    constexpr size_t min_polygon_points = 3;

    struct MapView {
        ImVec2 origin;
        ImVec2 size;
        GW::Vec2f center;
        float zoom = 1.f;
        float rotation = 0.f;

        [[nodiscard]] ImVec2 Middle() const { return {origin.x + size.x * 0.5f, origin.y + size.y * 0.5f}; }

        [[nodiscard]] ImVec2 ToScreen(const float x, const float y) const
        {
            const auto middle = Middle();
            const float vx = x - center.x;
            const float vy = center.y - y;
            const float cos_r = std::cos(rotation);
            const float sin_r = std::sin(rotation);
            return {middle.x + (vx * cos_r - vy * sin_r) * zoom, middle.y + (vx * sin_r + vy * cos_r) * zoom};
        }

        [[nodiscard]] GW::Vec2f ToGame(const ImVec2 screen) const
        {
            const auto middle = Middle();
            const float sx = (screen.x - middle.x) / zoom;
            const float sy = (screen.y - middle.y) / zoom;
            const float cos_r = std::cos(rotation);
            const float sin_r = std::sin(rotation);
            const float vx = sx * cos_r + sy * sin_r;
            const float vy = -sx * sin_r + sy * cos_r;
            return {center.x + vx, center.y - vy};
        }
    };

    float DistanceToSegment(const ImVec2 point, const ImVec2 a, const ImVec2 b)
    {
        const ImVec2 ab{b.x - a.x, b.y - a.y};
        const float length_sq = ab.x * ab.x + ab.y * ab.y;
        const float t = length_sq > 0.f ? std::clamp(((point.x - a.x) * ab.x + (point.y - a.y) * ab.y) / length_sq, 0.f, 1.f) : 0.f;
        return std::hypot(point.x - (a.x + ab.x * t), point.y - (a.y + ab.y * t));
    }

    bool PointInPolygon(const ImVec2 point, const std::vector<ImVec2>& polygon)
    {
        bool inside = false;
        for (size_t i = 0, j = polygon.size() - 1; i < polygon.size(); j = i++) {
            const auto& a = polygon[i];
            const auto& b = polygon[j];
            if ((a.y > point.y) != (b.y > point.y) && point.x < (b.x - a.x) * (point.y - a.y) / (b.y - a.y) + a.x) {
                inside = !inside;
            }
        }
        return inside;
    }

    std::vector<ImVec2> ScreenPoints(const MapView& view, const std::vector<PlaybookFile::Point>& points)
    {
        std::vector<ImVec2> screen;
        screen.reserve(points.size());
        for (const auto& point : points) {
            screen.push_back(view.ToScreen(point.x, point.y));
        }
        return screen;
    }

    std::optional<float> HitDistance(const PlaybookFile::Card& card, const MapView& view, const ImVec2 mouse)
    {
        switch (card.kind) {
            case PlaybookFile::EntryKind::instruction:
            case PlaybookFile::EntryKind::circle: {
                const auto center = view.ToScreen(card.location.x, card.location.y);
                const float distance = std::hypot(center.x - mouse.x, center.y - mouse.y);
                const float reach = std::max(card.radius * view.zoom, marker_pick_radius);
                return distance <= reach ? std::optional{distance} : std::nullopt;
            }
            case PlaybookFile::EntryKind::line: {
                if (card.points.size() < 2) return std::nullopt;
                const float distance = DistanceToSegment(mouse, view.ToScreen(card.points[0].x, card.points[0].y), view.ToScreen(card.points[1].x, card.points[1].y));
                return distance <= marker_pick_radius ? std::optional{distance} : std::nullopt;
            }
            case PlaybookFile::EntryKind::polygon: {
                const auto polygon = ScreenPoints(view, card.points);
                if (polygon.size() < 3) return std::nullopt;
                if (card.filled && PointInPolygon(mouse, polygon)) return 0.f;
                float edge = std::numeric_limits<float>::max();
                const size_t edges = card.filled ? polygon.size() : polygon.size() - 1;
                for (size_t i = 0; i < edges; i++) {
                    edge = std::min(edge, DistanceToSegment(mouse, polygon[i], polygon[(i + 1) % polygon.size()]));
                }
                return edge <= marker_pick_radius ? std::optional{edge} : std::nullopt;
            }
        }
        return std::nullopt;
    }

    bool FindCornerHandle(const PlaybookFile::Card& card, const MapView& view, const ImVec2 mouse, size_t& index)
    {
        if (card.kind != PlaybookFile::EntryKind::line && card.kind != PlaybookFile::EntryKind::polygon) return false;
        float nearest = marker_pick_radius;
        bool found = false;
        for (size_t i = 0; i < card.points.size(); i++) {
            const auto corner = view.ToScreen(card.points[i].x, card.points[i].y);
            const float distance = std::hypot(corner.x - mouse.x, corner.y - mouse.y);
            if (distance > nearest) continue;
            nearest = distance;
            index = i;
            found = true;
        }
        return found;
    }

    void MoveCard(PlaybookFile::Card& card, const GW::Vec2f delta)
    {
        if (card.kind == PlaybookFile::EntryKind::line || card.kind == PlaybookFile::EntryKind::polygon) {
            for (auto& point : card.points) {
                point.x += delta.x;
                point.y += delta.y;
            }
            return;
        }
        card.location.x += delta.x;
        card.location.y += delta.y;
    }

    const char* KindName(const PlaybookFile::EntryKind kind)
    {
        switch (kind) {
            case PlaybookFile::EntryKind::instruction:
                return "entry";
            case PlaybookFile::EntryKind::line:
                return "line";
            case PlaybookFile::EntryKind::circle:
                return "circle";
            case PlaybookFile::EntryKind::polygon:
                return "polygon";
        }
        return "entry";
    }

    struct TileVertex {
        GW::Vec2f game;
        ImVec2 uv;
    };

    std::vector<TileVertex> ClipPolygon(const std::vector<TileVertex>& input, const bool x_axis, const float bound, const bool keep_greater)
    {
        const auto value = [x_axis](const GW::Vec2f p) { return x_axis ? p.x : p.y; };
        const auto inside = [&](const TileVertex& v) { return keep_greater ? value(v.game) >= bound : value(v.game) <= bound; };
        std::vector<TileVertex> output;
        for (size_t i = 0; i < input.size(); i++) {
            const auto& current = input[i];
            const auto& previous = input[(i + input.size() - 1) % input.size()];
            const bool current_inside = inside(current);
            const bool previous_inside = inside(previous);
            if (current_inside != previous_inside) {
                const float t = (bound - value(previous.game)) / (value(current.game) - value(previous.game));
                output.push_back({
                    {previous.game.x + (current.game.x - previous.game.x) * t, previous.game.y + (current.game.y - previous.game.y) * t},
                    {previous.uv.x + (current.uv.x - previous.uv.x) * t, previous.uv.y + (current.uv.y - previous.uv.y) * t},
                });
            }
            if (current_inside) output.push_back(current);
        }
        return output;
    }

    void DrawTexturedTriangle(ImDrawList* dl, const MapView& view, const ImTextureRef texture, const TileVertex& a, const TileVertex& b, const TileVertex& c)
    {
        const auto pa = view.ToScreen(a.game.x, a.game.y);
        const auto pb = view.ToScreen(b.game.x, b.game.y);
        const auto pc = view.ToScreen(c.game.x, c.game.y);
        dl->AddImageQuad(texture, pa, pb, pc, pc, a.uv, b.uv, c.uv, c.uv);
    }

    struct Editor {
        size_t id = 0;
        std::string file_name;
        bool is_new = false;
        uint32_t new_map_id = 0;
        PlaybookFile::Playbook playbook;
        std::string error_text;
        bool loaded = false;
        std::optional<size_t> selected;
        bool scroll_to_selected = false;
        bool focus_name = false;
        bool focus_window = false;
        bool open = true;
        std::optional<size_t> lines_card;
        std::string lines_text;
        bool dirty = false;
        float control_width = 0.f;
        bool map_dragged = false;
        bool right_dragged = false;
        std::optional<size_t> moving_card;
        std::optional<size_t> moving_point;
        GW::Vec2f move_last_pointer;
        std::optional<PlaybookFile::EntryKind> plot_kind;
        std::vector<PlaybookFile::Point> plot_points;
        bool view_fitted = false;
        GW::Vec2f context_position;
        MapView view;

        void Load();
        void AddCard(const GW::Vec2f& position);
        void AddEntry(PlaybookFile::Card card);
        void RemoveCard(size_t index);
        void StartPlot(PlaybookFile::EntryKind kind);
        void EndPlot();
        void FinishPlot();
        void HandlePlotInput(const ImGuiIO& io);
        void DrawPlotPreview(ImDrawList* dl);
        void DrawDrawingControls(PlaybookFile::Card& card);
        void FitView(const PlaybookMap::Geometry& geometry);
        [[nodiscard]] std::optional<size_t> CardAt(ImVec2 mouse) const;
        void HandleMapInput(const ImGuiIO& io);
        void DrawContinentTiles(ImDrawList* dl, const PlaybookMap::Geometry& geometry, GW::Constants::MapID map_id, uint32_t continent_id);
        void DrawWalkable(ImDrawList* dl, const PlaybookMap::Geometry& geometry);
        void DrawCardMarkers(ImDrawList* dl);
        void DrawMap(const PlaybookMap::Geometry& geometry);
        void DrawCardBody(size_t index);
        void DrawCardList();
        void DrawBody();
        bool Commit();
        void DrawTeamSizeControls();
        void DrawLocationControls(PlaybookFile::Card& card);
        void Draw(ImGuiWindowFlags flags);
    };

    std::vector<Editor> editors;
    size_t next_editor_id = 1;

    void DrawCardTooltip(const PlaybookFile::Card& card)
    {
        ImGui::BeginTooltip();
        ImGui::PushTextWrapPos(ImGui::GetFontSize() * 24.f);
        ImGui::TextUnformatted(card.name.empty() ? "(unnamed)" : card.name.c_str());
        for (const auto& line : card.lines) {
            ImGui::TextUnformatted(line.c_str());
        }
        ImGui::PopTextWrapPos();
        ImGui::EndTooltip();
    }
}

namespace {
    void Editor::Load()
    {
        playbook = {};
        error_text.clear();
        selected.reset();
        lines_card.reset();
        view_fitted = false;
        if (is_new) {
            playbook = PlaybookFile::NewPlaybook(new_map_id);
            dirty = true;
            loaded = true;
            return;
        }
        dirty = false;
        loaded = PlaybookFile::Load(file_name, playbook, error_text);
        if (!loaded) {
            Log::Error("Playbook %s: %s", file_name.c_str(), error_text.c_str());
        }
    }

    bool Editor::Commit()
    {
        if (!loaded || !dirty) return true;
        error_text = PlaybookFile::TitleProblem(playbook.title, is_new ? std::string() : file_name);
        if (!error_text.empty()) return false;

        const auto stem = PlaybookFile::FileStemFor(playbook.title);
        const auto target = stem + ".json";
        const auto write_name = is_new ? target : file_name;
        if (!PlaybookFile::Save(write_name, playbook, error_text)) {
            Log::Error("Playbook %s: %s", write_name.c_str(), error_text.c_str());
            return false;
        }
        is_new = false;
        file_name = write_name;
        if (target != file_name) {
            std::string new_name;
            if (!PlaybookFile::Rename(file_name, stem, new_name, error_text)) {
                Log::Error("Playbook %s: %s", file_name.c_str(), error_text.c_str());
                return false;
            }
            file_name = new_name;
        }
        dirty = false;
        error_text.clear();
        return true;
    }

    void Editor::AddCard(const GW::Vec2f& position)
    {
        PlaybookFile::Card card;
        card.name = "New entry";
        card.location = {position.x, position.y};
        AddEntry(std::move(card));
    }

    void Editor::AddEntry(PlaybookFile::Card card)
    {
        playbook.cards.push_back(std::move(card));
        selected = playbook.cards.size() - 1;
        scroll_to_selected = true;
        focus_name = true;
        dirty = true;
    }

    void Editor::RemoveCard(const size_t index)
    {
        playbook.cards.erase(playbook.cards.begin() + static_cast<std::ptrdiff_t>(index));
        selected.reset();
        lines_card.reset();
        moving_card.reset();
        dirty = true;
    }

    void Editor::StartPlot(const PlaybookFile::EntryKind kind)
    {
        plot_kind = kind;
        plot_points.clear();
    }

    void Editor::EndPlot()
    {
        plot_kind.reset();
        plot_points.clear();
    }

    void Editor::FinishPlot()
    {
        PlaybookFile::Card card;
        card.kind = *plot_kind;
        card.color = default_drawing_color;
        card.name = std::format("New {}", KindName(*plot_kind));
        switch (*plot_kind) {
            case PlaybookFile::EntryKind::instruction:
                break;
            case PlaybookFile::EntryKind::line:
                card.points = plot_points;
                break;
            case PlaybookFile::EntryKind::circle:
                card.location = plot_points[0];
                card.radius = std::max(1.f, std::hypot(plot_points[1].x - plot_points[0].x, plot_points[1].y - plot_points[0].y));
                break;
            case PlaybookFile::EntryKind::polygon:
                card.points = plot_points;
                break;
        }
        AddEntry(std::move(card));
        EndPlot();
    }

    void Editor::HandlePlotInput(const ImGuiIO& io)
    {
        const bool is_polygon = *plot_kind == PlaybookFile::EntryKind::polygon;
        if (ImGui::IsKeyPressed(ImGuiKey_Escape) || ImGui::IsItemClicked(ImGuiMouseButton_Right)) {
            EndPlot();
            return;
        }
        if (is_polygon && plot_points.size() >= min_polygon_points && ImGui::IsKeyPressed(ImGuiKey_Enter)) {
            FinishPlot();
            return;
        }
        if (!ImGui::IsItemClicked(ImGuiMouseButton_Left)) return;
        if (is_polygon && plot_points.size() >= min_polygon_points) {
            const auto first = view.ToScreen(plot_points[0].x, plot_points[0].y);
            if (std::hypot(first.x - io.MousePos.x, first.y - io.MousePos.y) <= marker_pick_radius) {
                FinishPlot();
                return;
            }
        }
        const auto pointer = view.ToGame(io.MousePos);
        plot_points.push_back({pointer.x, pointer.y});
        if (!is_polygon && plot_points.size() >= 2) FinishPlot();
    }

    void Editor::FitView(const PlaybookMap::Geometry& geometry)
    {
        view_fitted = true;
        view.rotation = 0.f;
        if (geometry.quads.empty()) {
            view.center = {0.f, 0.f};
            view.zoom = 0.05f;
            return;
        }
        const float width = std::max(1.f, geometry.max.x - geometry.min.x);
        const float height = std::max(1.f, geometry.max.y - geometry.min.y);
        view.center = {(geometry.min.x + geometry.max.x) * 0.5f, (geometry.min.y + geometry.max.y) * 0.5f};
        const float fit_zoom = std::min(view.size.x / width, view.size.y / height) * 0.95f;
        view.zoom = std::clamp(fit_zoom, min_zoom, max_zoom);
    }

    std::optional<size_t> Editor::CardAt(const ImVec2 mouse) const
    {
        std::optional<size_t> nearest;
        float best_distance = 0.f;
        for (size_t i = 0; i < playbook.cards.size(); i++) {
            const auto& card = playbook.cards[i];
            const auto distance = HitDistance(card, view, mouse);
            if (distance && (!nearest || *distance < best_distance)) {
                nearest = i;
                best_distance = *distance;
            }
        }
        return nearest;
    }

    void Editor::HandleMapInput(const ImGuiIO& io)
    {
        if (plot_kind) {
            HandlePlotInput(io);
            return;
        }
        if (ImGui::IsItemActivated()) {
            map_dragged = false;
            size_t corner = 0;
            if (selected && ImGui::IsMouseDown(ImGuiMouseButton_Left) && FindCornerHandle(playbook.cards[*selected], view, io.MousePos, corner)) {
                moving_card = selected;
                moving_point = corner;
                move_last_pointer = view.ToGame(io.MousePos);
            }
            else if (selected && ImGui::IsMouseDown(ImGuiMouseButton_Left) && CardAt(io.MousePos) == selected) {
                moving_card = selected;
                move_last_pointer = view.ToGame(io.MousePos);
            }
        }
        if (moving_card) {
            if (ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
                map_dragged = true;
                ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeAll);
                const auto pointer = view.ToGame(io.MousePos);
                if (moving_point) {
                    playbook.cards[*moving_card].points[*moving_point] = {pointer.x, pointer.y};
                }
                else {
                    MoveCard(playbook.cards[*moving_card], {pointer.x - move_last_pointer.x, pointer.y - move_last_pointer.y});
                }
                move_last_pointer = pointer;
                dirty = true;
            }
            else {
                moving_card.reset();
                moving_point.reset();
            }
        }
        if (ImGui::IsItemActive() && ImGui::IsMouseDragging(ImGuiMouseButton_Left, drag_threshold)) map_dragged = true;

        if (io.MouseWheel != 0.f && ImGui::IsItemHovered()) {
            view.zoom = std::clamp(view.zoom * std::pow(zoom_step, io.MouseWheel), min_zoom, max_zoom);
        }

        const bool panning = !moving_card && ImGui::IsItemActive() && (ImGui::IsMouseDown(ImGuiMouseButton_Left) || ImGui::IsMouseDown(ImGuiMouseButton_Middle));
        if (panning) {
            const auto now = view.ToGame(io.MousePos);
            const auto before = view.ToGame(ImVec2(io.MousePos.x - io.MouseDelta.x, io.MousePos.y - io.MouseDelta.y));
            view.center.x -= now.x - before.x;
            view.center.y -= now.y - before.y;
        }

        if (ImGui::IsItemDeactivated() && !map_dragged && ImGui::IsMouseReleased(ImGuiMouseButton_Left)) {
            if (const auto hit = CardAt(io.MousePos)) {
                selected = hit;
                scroll_to_selected = true;
            }
        }
        if (ImGui::IsItemHovered() && ImGui::IsMouseClicked(ImGuiMouseButton_Right)) right_dragged = false;
        if (ImGui::IsItemActive() && ImGui::IsMouseDown(ImGuiMouseButton_Right) && io.MouseDelta.x != 0.f) {
            view.rotation += io.MouseDelta.x * rotate_step;
            right_dragged = true;
        }
        if (ImGui::IsItemHovered() && ImGui::IsMouseReleased(ImGuiMouseButton_Right) && !right_dragged) {
            context_position = view.ToGame(io.MousePos);
            ImGui::OpenPopup("##playbook_add_entry");
        }
        if (ImGui::BeginPopup("##playbook_add_entry")) {
            if (ImGui::MenuItem("Add entry")) AddCard(context_position);
            if (ImGui::MenuItem("Draw line")) StartPlot(PlaybookFile::EntryKind::line);
            if (ImGui::MenuItem("Draw circle")) StartPlot(PlaybookFile::EntryKind::circle);
            if (ImGui::MenuItem("Draw polygon")) StartPlot(PlaybookFile::EntryKind::polygon);
            ImGui::EndPopup();
        }
    }

    void Editor::DrawContinentTiles(ImDrawList* dl, const PlaybookMap::Geometry& geometry, const GW::Constants::MapID map_id, const uint32_t continent_id)
    {
        const auto tiles = ContinentTiles::ForContinent(continent_id);
        if (tiles.empty()) return;

        GW::GamePos origin, unit;
        const auto instance = GW::Constants::InstanceType::Explorable;
        if (!(WorldMapWidget::WorldMapToGamePos({0.f, 0.f}, origin, map_id, instance) && WorldMapWidget::WorldMapToGamePos({1.f, 1.f}, unit, map_id, instance))) return;
        const GW::Vec2f game_per_world_unit = {unit.x - origin.x, unit.y - origin.y};

        const auto to_game = [&](const float world_x, const float world_y) {
            return GW::Vec2f{origin.x + world_x * game_per_world_unit.x, origin.y + world_y * game_per_world_unit.y};
        };
        for (const auto& tile : tiles) {
            const auto texture = GwDatModule::LoadTextureFromFileId(tile.file_id);
            if (!(texture && *texture)) continue;
            const float left = static_cast<float>(tile.x * ContinentTiles::tile_size);
            const float top = static_cast<float>(tile.y * ContinentTiles::tile_size);
            const float right = left + ContinentTiles::tile_size;
            const float bottom = top + ContinentTiles::tile_size;
            std::vector<TileVertex> polygon = {
                {to_game(left, top), {0.f, 0.f}},
                {to_game(right, top), {1.f, 0.f}},
                {to_game(right, bottom), {1.f, 1.f}},
                {to_game(left, bottom), {0.f, 1.f}},
            };
            polygon = ClipPolygon(polygon, true, geometry.min.x, true);
            polygon = ClipPolygon(polygon, true, geometry.max.x, false);
            polygon = ClipPolygon(polygon, false, geometry.min.y, true);
            polygon = ClipPolygon(polygon, false, geometry.max.y, false);
            for (size_t i = 1; i + 1 < polygon.size(); i++) {
                DrawTexturedTriangle(dl, view, *texture, polygon[0], polygon[i], polygon[i + 1]);
            }
        }
    }

    void Editor::DrawWalkable(ImDrawList* dl, const PlaybookMap::Geometry& geometry)
    {
        const ImVec2 view_max(view.origin.x + view.size.x, view.origin.y + view.size.y);
        GW::Vec2f visible_min = {std::numeric_limits<float>::max(), std::numeric_limits<float>::max()};
        GW::Vec2f visible_max = {-std::numeric_limits<float>::max(), -std::numeric_limits<float>::max()};
        for (const auto corner : {view.origin, ImVec2(view_max.x, view.origin.y), view_max, ImVec2(view.origin.x, view_max.y)}) {
            const auto game = view.ToGame(corner);
            visible_min = {std::min(visible_min.x, game.x), std::min(visible_min.y, game.y)};
            visible_max = {std::max(visible_max.x, game.x), std::max(visible_max.y, game.y)};
        }
        const auto walkable_color = ImGui::ColorConvertFloat4ToU32(walkable_tint);
        const auto saved_flags = dl->Flags;
        dl->Flags &= ~(ImDrawListFlags_AntiAliasedFill | ImDrawListFlags_AntiAliasedLines);
        for (const auto& quad : geometry.quads) {
            const auto& first = quad.corners[0];
            const auto& third = quad.corners[2];
            if (std::max(first.x, third.x) < visible_min.x || std::min(first.x, third.x) > visible_max.x) continue;
            if (std::max(first.y, third.y) < visible_min.y || std::min(first.y, third.y) > visible_max.y) continue;
            ImVec2 points[4];
            for (size_t c = 0; c < 4; c++) {
                points[c] = view.ToScreen(quad.corners[c].x, quad.corners[c].y);
            }
            dl->AddConvexPolyFilled(points, 4, walkable_color);
        }
        dl->Flags = saved_flags;
    }

    void Editor::DrawCardMarkers(ImDrawList* dl)
    {
        constexpr ImU32 marker_color = IM_COL32(255, 200, 60, 230);
        constexpr ImU32 selected_color = IM_COL32(255, 90, 60, 255);
        constexpr ImU32 label_color = IM_COL32(255, 255, 255, 255);
        for (size_t i = 0; i < playbook.cards.size(); i++) {
            const auto& card = playbook.cards[i];
            const bool is_selected = selected == i;
            const auto tint = [visible = card.enabled && PlaybookFile::IsDrawn(card)](const ImU32 color) { return WithEnabledAlpha(color, visible); };
            if (card.kind == PlaybookFile::EntryKind::instruction) {
                const float thickness = is_selected ? 2.5f : 1.f;
                const auto center = view.ToScreen(card.location.x, card.location.y);
                const ImU32 color = tint(is_selected ? selected_color : marker_color);
                dl->AddCircle(center, card.radius * view.zoom, color, 48, thickness);
                dl->AddCircleFilled(center, is_selected ? 5.f : 3.f, color);
                dl->AddText(ImVec2(center.x + 6.f, center.y - 6.f), label_color, card.name.c_str());
                continue;
            }
            for (const auto& triangle : PlaybookGeometry::BuildCardTriangles(card, view.zoom > 0.f ? 1.f / view.zoom : 0.f)) {
                dl->AddTriangleFilled(view.ToScreen(triangle.corners[0].x, triangle.corners[0].y), view.ToScreen(triangle.corners[1].x, triangle.corners[1].y),
                                      view.ToScreen(triangle.corners[2].x, triangle.corners[2].y), tint(card.color));
            }
            if (is_selected && (card.kind == PlaybookFile::EntryKind::line || card.kind == PlaybookFile::EntryKind::polygon)) {
                for (const auto& corner : card.points) {
                    dl->AddCircleFilled(view.ToScreen(corner.x, corner.y), 4.f, selected_color);
                }
            }
        }
    }

    void Editor::DrawPlotPreview(ImDrawList* dl)
    {
        if (!plot_kind) return;
        constexpr ImU32 preview_color = IM_COL32(255, 255, 255, 220);
        constexpr ImU32 hint_color = IM_COL32(255, 255, 255, 255);
        const auto mouse = ImGui::GetIO().MousePos;
        const auto points = ScreenPoints(view, plot_points);
        switch (*plot_kind) {
            case PlaybookFile::EntryKind::instruction:
                break;
            case PlaybookFile::EntryKind::line:
                if (points.size() == 1) dl->AddLine(points[0], mouse, preview_color, 1.5f);
                break;
            case PlaybookFile::EntryKind::circle:
                if (points.size() == 1) dl->AddCircle(points[0], std::hypot(mouse.x - points[0].x, mouse.y - points[0].y), preview_color, 48);
                break;
            case PlaybookFile::EntryKind::polygon:
                for (size_t i = 0; i + 1 < points.size(); i++) {
                    dl->AddLine(points[i], points[i + 1], preview_color, 1.5f);
                }
                if (!points.empty()) dl->AddLine(points.back(), mouse, preview_color, 1.f);
                break;
        }
        const char* hint = "";
        switch (*plot_kind) {
            case PlaybookFile::EntryKind::instruction:
                break;
            case PlaybookFile::EntryKind::line:
                hint = "Click the start and end of the line. Esc cancels.";
                break;
            case PlaybookFile::EntryKind::circle:
                hint = "Click the centre, then a point on the edge. Esc cancels.";
                break;
            case PlaybookFile::EntryKind::polygon:
                hint = "Click each corner. Click the first corner or press Enter to finish. Esc cancels.";
                break;
        }
        dl->AddText(ImVec2(view.origin.x + 8.f, view.origin.y + 8.f), hint_color, hint);
    }

    void Editor::DrawMap(const PlaybookMap::Geometry& geometry)
    {
        const ImVec2 pane_size{std::max(1.f, ImGui::GetContentRegionAvail().x), std::max(1.f, ImGui::GetContentRegionAvail().y)};
        if (view_fitted && view.size.x > 0.f && view.size.y > 0.f) {
            const float resize_scale = std::min(pane_size.x / view.size.x, pane_size.y / view.size.y);
            view.zoom = std::clamp(view.zoom * resize_scale, min_zoom, max_zoom);
        }
        view.size = pane_size;
        view.origin = ImGui::GetCursorScreenPos();
        if (!view_fitted) FitView(geometry);

        ImGui::SetNextItemAllowOverlap();
        ImGui::InvisibleButton("##playbook_map_input", view.size, ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight | ImGuiButtonFlags_MouseButtonMiddle);
        const auto& io = ImGui::GetIO();
        HandleMapInput(io);
        if (!plot_kind && ImGui::IsItemHovered() && !ImGui::IsMouseDragging(ImGuiMouseButton_Left) && !ImGui::IsMouseDragging(ImGuiMouseButton_Middle)) {
            if (const auto hovered = CardAt(io.MousePos)) DrawCardTooltip(playbook.cards[*hovered]);
        }

        auto* dl = ImGui::GetWindowDrawList();
        dl->PushClipRect(view.origin, ImVec2(view.origin.x + view.size.x, view.origin.y + view.size.y), true);
        dl->AddRectFilled(view.origin, ImVec2(view.origin.x + view.size.x, view.origin.y + view.size.y), IM_COL32(18, 22, 18, 255));
        if (const auto map_info = GW::Map::GetMapInfo(static_cast<GW::Constants::MapID>(playbook.map_id))) {
            DrawContinentTiles(dl, geometry, static_cast<GW::Constants::MapID>(playbook.map_id), std::to_underlying(map_info->continent));
        }
        DrawWalkable(dl, geometry);
        DrawCardMarkers(dl);
        DrawPlotPreview(dl);
        if (geometry.quads.empty()) {
            dl->AddText(ImVec2(view.origin.x + 8.f, view.origin.y + 8.f), IM_COL32(255, 120, 120, 255), "No walkable data found for this map");
        }
        dl->PopClipRect();
        const float swatch_size = ImGui::GetFrameHeight();
        ImGui::SetCursorScreenPos(ImVec2(view.origin.x + 8.f, view.origin.y + view.size.y - swatch_size - 8.f));
        ImGui::SetNextItemAllowOverlap();
        ImGui::ColorEdit4("##map_colour", &walkable_tint.x, ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_AlphaBar | ImGuiColorEditFlags_AlphaPreviewHalf);
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Map colour and opacity");
        ImGui::SetCursorScreenPos(ImVec2(view.origin.x + 8.f + swatch_size + ImGui::GetStyle().ItemInnerSpacing.x, view.origin.y + view.size.y - swatch_size - 8.f));
        if (ImGui::Button(ICON_FA_UNDO, ImVec2(swatch_size, swatch_size))) FitView(geometry);
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Reset zoom and rotation");
    }

    void Editor::DrawCardBody(const size_t index)
    {
        auto& card = playbook.cards[index];

        if (focus_name) {
            ImGui::SetKeyboardFocusHere();
            focus_name = false;
        }
        ImGui::SetNextItemWidth(control_width);
        if (ImGui::InputText("Name", card.name, name_max_length)) dirty = true;
        ImGui::ShowHelp("The heading shown for this entry in the widget, and the label on the map.");
        bool draw = PlaybookFile::IsDrawn(card);
        if (ImGui::Checkbox("Draw on map", &draw)) {
            card.draw = draw;
            dirty = true;
        }
        ImGui::ShowHelp("Entries are drawn on the map by default, except instructions. Untick to keep this entry in the file but off the map.");
        if (card.kind != PlaybookFile::EntryKind::instruction) {
            DrawDrawingControls(card);
            return;
        }

        DrawLocationControls(card);

        if (lines_card != index) {
            lines_text = TextUtils::Join(card.lines, "\n");
            lines_card = index;
        }
        ImGui::TextUnformatted("Instructions (one per line)");
        if (ImGui::InputTextMultiline("##playbook_lines", lines_text, lines_max_length, ImVec2(control_width, ImGui::GetTextLineHeight() * 5.f))) {
            card.lines = TextUtils::Split(lines_text, "\n");
            dirty = true;
        }
    }

    void Editor::DrawDrawingControls(PlaybookFile::Card& card)
    {
        const float input_width = 72.f * ImGui::FontScale();
        switch (card.kind) {
            case PlaybookFile::EntryKind::instruction:
                break;
            case PlaybookFile::EntryKind::circle:
                ImGui::TextUnformatted("Centre");
                ImGui::SameLine();
                ImGui::SetNextItemWidth(input_width);
                if (ImGui::InputFloat("##circle_x", &card.location.x, 0.f, 0.f, "%.0f")) dirty = true;
                ImGui::SameLine();
                ImGui::SetNextItemWidth(input_width);
                if (ImGui::InputFloat("##circle_y", &card.location.y, 0.f, 0.f, "%.0f")) dirty = true;
                ImGui::SameLine();
                ImGui::TextUnformatted("radius");
                ImGui::SameLine();
                ImGui::SetNextItemWidth(input_width);
                if (ImGui::DragFloat("##circle_radius", &card.radius, 10.f, 1.f, 10000.f, "%.0f")) dirty = true;
                break;
            case PlaybookFile::EntryKind::line:
                for (size_t i = 0; i < card.points.size() && i < 2; i++) {
                    ImGui::PushID(static_cast<int>(i));
                    ImGui::TextUnformatted(i == 0 ? "Start" : "End");
                    ImGui::SameLine();
                    ImGui::SetNextItemWidth(input_width);
                    if (ImGui::InputFloat("##line_x", &card.points[i].x, 0.f, 0.f, "%.0f")) dirty = true;
                    ImGui::SameLine();
                    ImGui::SetNextItemWidth(input_width);
                    if (ImGui::InputFloat("##line_y", &card.points[i].y, 0.f, 0.f, "%.0f")) dirty = true;
                    ImGui::PopID();
                }
                break;
            case PlaybookFile::EntryKind::polygon: {
                std::optional<size_t> remove;
                for (size_t i = 0; i < card.points.size(); i++) {
                    ImGui::PushID(static_cast<int>(i));
                    ImGui::TextUnformatted("Corner");
                    ImGui::SameLine();
                    ImGui::SetNextItemWidth(input_width);
                    if (ImGui::InputFloat("##polygon_x", &card.points[i].x, 0.f, 0.f, "%.0f")) dirty = true;
                    ImGui::SameLine();
                    ImGui::SetNextItemWidth(input_width);
                    if (ImGui::InputFloat("##polygon_y", &card.points[i].y, 0.f, 0.f, "%.0f")) dirty = true;
                    ImGui::SameLine();
                    if (ImGui::Button("x##remove_corner") && card.points.size() > 3) remove = i;
                    ImGui::PopID();
                }
                if (remove) {
                    card.points.erase(card.points.begin() + static_cast<std::ptrdiff_t>(*remove));
                    dirty = true;
                }
                if (ImGui::Button("Add corner")) {
                    card.points.push_back(card.points.empty() ? PlaybookFile::Point{} : card.points.back());
                    dirty = true;
                }
                break;
            }
        }
        if (card.kind == PlaybookFile::EntryKind::circle || card.kind == PlaybookFile::EntryKind::polygon) {
            if (ImGui::Checkbox("Filled", &card.filled)) dirty = true;
        }
        if (card.kind == PlaybookFile::EntryKind::line || (card.kind == PlaybookFile::EntryKind::polygon && !card.filled)) {
            if (ImGui::Checkbox("Direction arrows", &card.direction)) dirty = true;
            ImGui::ShowHelp("Draws arrows along the path, pointing from each corner toward the next.");
            if (card.direction) {
                ImGui::TextUnformatted("Arrow size");
                ImGui::SameLine();
                ImGui::SetNextItemWidth(input_width);
                if (ImGui::DragFloat("##arrow_size", &card.arrow_size, 1.f, 0.f, 1000.f, "%.0f")) dirty = true;
                ImGui::ShowHelp("Arrow length in gwinches. 0 uses three times the line thickness.");
                ImGui::TextUnformatted("Arrow spacing");
                ImGui::SameLine();
                ImGui::SetNextItemWidth(input_width);
                if (ImGui::DragFloat("##arrow_spacing", &card.arrow_spacing, 10.f, 0.f, 10000.f, "%.0f")) dirty = true;
                ImGui::ShowHelp("Distance between arrows along the path, in gwinches. 0 puts one arrow on each segment.");
            }
        }
        if (card.kind == PlaybookFile::EntryKind::circle || card.kind == PlaybookFile::EntryKind::line || card.kind == PlaybookFile::EntryKind::polygon) {
            ImGui::TextUnformatted("Thickness");
            ImGui::SameLine();
            ImGui::SetNextItemWidth(input_width);
            constexpr uint32_t min_thickness = 1;
            constexpr uint32_t max_thickness = 200;
            if (ImGui::DragScalar("##card_thickness", ImGuiDataType_U32, &card.thickness, 0.5f, &min_thickness, &max_thickness, "%u")) dirty = true;
            ImGui::ShowHelp("Line width in gwinches, the same units as the radius. It scales with the map's zoom.");
        }
        Color colour = card.color;
        if (ImGui::ColorButtonPicker("Colour", &colour)) {
            card.color = colour;
            dirty = true;
        }
    }

    void Editor::DrawCardList()
    {
        std::optional<size_t> remove;
        for (size_t i = 0; i < playbook.cards.size(); i++) {
            auto& card = playbook.cards[i];
            ImGui::PushID(static_cast<int>(i));
            if (ImGui::Checkbox("##enabled", &card.enabled)) dirty = true;
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("Enabled");
            ImGui::SameLine();
            ImGui::SetNextItemOpen(selected == i, ImGuiCond_Always);
            const bool open_card = ImGui::CollapsingHeader(card.name.empty() ? "(unnamed)" : card.name.c_str());
            if (ImGui::IsItemClicked()) {
                selected = selected == i ? std::nullopt : std::optional{i};
                scroll_to_selected = false;
            }
            if (scroll_to_selected && selected == i) {
                ImGui::SetScrollHereY(0.3f);
                scroll_to_selected = false;
            }
            if (open_card) {
                DrawCardBody(i);
                if (ImGui::Button("Remove entry")) remove = i;
            }
            ImGui::PopID();
        }
        if (remove) RemoveCard(*remove);
    }

    void Editor::DrawTeamSizeControls()
    {
        const float input_width = 60.f * ImGui::FontScale();
        ImGui::TextUnformatted("...party size is between");
        ImGui::SameLine();
        ImGui::SetNextItemWidth(input_width);
        int min_team = static_cast<int>(playbook.min_team_size);
        if (ImGui::InputInt("##min_team_size", &min_team, 0, 0)) {
            playbook.min_team_size = static_cast<uint32_t>(std::clamp(min_team, 1, static_cast<int>(playbook.max_team_size)));
            dirty = true;
        }
        ImGui::SameLine();
        ImGui::TextUnformatted("and");
        ImGui::SameLine();
        ImGui::SetNextItemWidth(input_width);
        int max_team = static_cast<int>(playbook.max_team_size);
        if (ImGui::InputInt("##max_team_size", &max_team, 0, 0)) {
            playbook.max_team_size = static_cast<uint32_t>(std::clamp(max_team, static_cast<int>(playbook.min_team_size), static_cast<int>(PlaybookFile::max_team_players)));
            dirty = true;
        }
        ImGui::SameLine();
        ImGui::TextUnformatted("players");
    }

    void Editor::DrawLocationControls(PlaybookFile::Card& card)
    {
        const float input_width = 72.f * ImGui::FontScale();
        ImGui::TextUnformatted("Within");
        ImGui::SameLine();
        ImGui::SetNextItemWidth(input_width);
        if (ImGui::DragFloat("##entry_radius", &card.radius, 10.f, 1.f, 10000.f, "%.0f")) dirty = true;
        ImGui::SameLine();
        ImGui::TextUnformatted("gwinches of");
        ImGui::SameLine();
        ImGui::SetNextItemWidth(input_width);
        if (ImGui::InputFloat("##entry_location_x", &card.location.x, 0.f, 0.f, "%.0f")) dirty = true;
        ImGui::SameLine();
        ImGui::SetNextItemWidth(input_width);
        if (ImGui::InputFloat("##entry_location_y", &card.location.y, 0.f, 0.f, "%.0f")) dirty = true;
        ImGui::ShowHelp("The entry shows when you are within the radius of the location, measured in gwinches. The location is the centre point, in game coordinates.");
    }

    void Editor::DrawBody()
    {
        control_width = std::min(300.f * ImGui::FontScale(), ImGui::GetContentRegionAvail().x);
        const auto problem = PlaybookFile::TitleProblem(playbook.title, is_new ? std::string() : file_name);
        if (!problem.empty()) {
            ImGui::TextColored(ImVec4(1.f, 0.4f, 0.4f, 1.f), "%s", problem.c_str());
        }
        else if (!error_text.empty()) {
            ImGui::TextColored(ImVec4(1.f, 0.4f, 0.4f, 1.f), "%s", error_text.c_str());
        }
        ImGui::PushStyleVar(ImGuiStyleVar_CellPadding, ImVec2(12.f * ImGui::FontScale(), ImGui::GetStyle().CellPadding.y));
        if (ImGui::BeginTable("##playbook_header", 2, ImGuiTableFlags_None)) {
            ImGui::TableSetupColumn("##playbook_fields", ImGuiTableColumnFlags_WidthFixed, 400.f * ImGui::FontScale());
            ImGui::TableSetupColumn("##playbook_trigger", ImGuiTableColumnFlags_WidthStretch);
            ImGui::TableNextColumn();
            const float button_size = ImGui::GetFrameHeight();
            ImGui::SetCursorPosX(ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x - button_size);
            const float spacing = ImGui::GetStyle().ItemSpacing.x;
            ImGui::SetCursorPosX(ImGui::GetCursorPosX() - button_size - spacing);
            ImGui::BeginDisabled(!dirty);
            bool reset_confirmed = false;
            if (ImGui::ConfirmButton(ICON_FA_UNDO "##reset_playbook", &reset_confirmed, "Discard unsaved changes?")) Load();
            ImGui::EndDisabled();
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
                ImGui::SetTooltip("Discard unsaved changes and reload this playbook from disk");
            }
            ImGui::SameLine();
            ImGui::BeginDisabled(!dirty || !problem.empty());
            if (ImGui::Button(ICON_FA_SAVE, ImVec2(button_size, button_size))) Commit();
            ImGui::EndDisabled();
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
                ImGui::SetTooltip("Save this playbook to disk");
            }
            ImGui::SetNextItemWidth(control_width);
            if (ImGui::InputText("Title", playbook.title, name_max_length)) dirty = true;
            ImGui::ShowHelp("The name shown in the playbook table. Changing it renames the file.");
            ImGui::SetNextItemWidth(control_width);
            if (ImGui::InputText("Author", playbook.author, name_max_length)) dirty = true;
            ImGui::ShowHelp("Who made this playbook.");
            uint32_t picked_map = playbook.map_id;
            ImGui::SetNextItemWidth(control_width);
            ImGui::MapPickerOptions map_options;
            map_options.filter = [](const GW::Constants::MapID map_id) { return PathfindingWindow::GetMapFileId(map_id, GW::Constants::InstanceType::Explorable) != 0; };
            if (ImGui::MapPicker("Map", &picked_map, map_options) && picked_map != 0) {
                playbook.map_id = picked_map;
                view_fitted = false;
                dirty = true;
            }
            ImGui::ShowHelp("The map this playbook applies to.");

            ImGui::TableNextColumn();
            ImGui::TextUnformatted("Trigger playbook when:");
            ImGui::Separator();
            DrawTeamSizeControls();
            const auto profession_label = "...and when your primary profession is";
            const auto skills_label = "...when you have these skills on your skillbar";
            const auto no_skills_label = "...but you don't have any of these skills on your skill bar";
            const float label_width = std::max({ImGui::CalcTextSize(profession_label).x, ImGui::CalcTextSize(skills_label).x, ImGui::CalcTextSize(no_skills_label).x}) + 16.f * ImGui::FontScale();
            const float picker_width = 200.f * ImGui::FontScale();
            ImGui::TextUnformatted(profession_label);
            ImGui::SameLine(label_width);
            ImGui::SetNextItemWidth(picker_width);
            if (ProfessionPicker::MultiSelect("##professions", playbook.professions, "Any")) dirty = true;
            ImGui::TextUnformatted(skills_label);
            ImGui::SameLine(label_width);
            ImGui::SetNextItemWidth(picker_width);
            if (SkillPicker::MultiSelect("##include_skills", playbook.include_skills, "Any", SkillPickerFlags_NoSelectedCount)) dirty = true;
            ImGui::TextUnformatted(no_skills_label);
            ImGui::SameLine(label_width);
            ImGui::SetNextItemWidth(picker_width);
            if (SkillPicker::MultiSelect("##exclude_skills", playbook.exclude_skills, "None", SkillPickerFlags_NoSelectedCount)) dirty = true;
            ImGui::EndTable();
        }
        ImGui::PopStyleVar();
        ImGui::Text("%zu entries", playbook.cards.size());
        const float list_width = ImGui::GetContentRegionAvail().x * 0.4f;
        if (ImGui::BeginChild("##playbook_cards", ImVec2(list_width, 0.f), true)) {
            DrawCardList();
        }
        ImGui::EndChild();
        ImGui::SameLine();
        if (ImGui::BeginChild("##playbook_map", ImVec2(0.f, 0.f), true, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)) {
            DrawMap(*PlaybookMap::Get(playbook.map_id));
        }
        ImGui::EndChild();
    }

    void Editor::Draw(const ImGuiWindowFlags flags)
    {
        if (focus_window) {
            ImGui::SetNextWindowFocus();
            focus_window = false;
        }
        ImGui::SetNextWindowSize(ImVec2(980.f, 580.f), ImGuiCond_FirstUseEver);
        const auto shown_title = loaded && !playbook.title.empty() ? playbook.title : file_name;
        const auto title = std::format("Playbook: {}###playbook_editor_{}", shown_title, id);
        if (ImGui::Begin(title.c_str(), &open, flags)) {
            if (loaded) {
                DrawBody();
                if (selected && !plot_kind && !ImGui::GetIO().WantTextInput && ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) && ImGui::IsKeyPressed(ImGuiKey_Delete)) {
                    RemoveCard(*selected);
                }
            }
            else {
                ImGui::TextColored(ImVec4(1.f, 0.4f, 0.4f, 1.f), "%s", error_text.c_str());
            }
        }
        ImGui::End();

    }
}

void PlaybookWindow::Open(const std::string& name)
{
    if (const auto open_editor = std::ranges::find(editors, name, &Editor::file_name); open_editor != editors.end()) {
        open_editor->focus_window = true;
    }
    else {
        auto& editor = editors.emplace_back();
        editor.id = next_editor_id++;
        editor.file_name = name;
        editor.Load();
    }
}

void PlaybookWindow::OpenNew(const uint32_t map_id)
{
    auto& editor = editors.emplace_back();
    editor.id = next_editor_id++;
    editor.is_new = true;
    editor.new_map_id = map_id;
    editor.Load();
}

void PlaybookWindow::OnFileDeleted(const std::string& file_name)
{
    std::erase_if(editors, [&file_name](const Editor& editor) { return editor.file_name == file_name; });
}

void PlaybookWindow::Draw()
{
    for (auto& editor : editors) {
        editor.Draw(ImGuiWindowFlags_None);
        if (!editor.open && !editor.Commit()) editor.open = true;
    }
    std::erase_if(editors, [](const Editor& editor) { return !editor.open; });
}
