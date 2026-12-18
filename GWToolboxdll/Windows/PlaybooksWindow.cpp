#include "stdafx.h"

#include <algorithm>
#include <array>
#include <filesystem>
#include <format>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

#include <GWCA/Constants/Constants.h>

#include <GWCA/GameEntities/Agent.h>
#include <GWCA/GameEntities/Skill.h>

#include <GWCA/Managers/AgentMgr.h>
#include <GWCA/Managers/MapMgr.h>
#include <GWCA/Managers/PartyMgr.h>
#include <GWCA/Managers/SkillbarMgr.h>

#include <ImGuiAddons.h>
#include <Logger.h>
#include <Modules/Resources.h>
#include <Utils/GuiUtils.h>
#include <Utils/TextUtils.h>
#include <Utils/ToolboxUtils.h>
#include <D3DContainers.h>
#include <MinimapPlugin.h>
#include <Timer.h>
#include <Utils/GameWorldCompositor.h>
#include <Widgets/Minimap/GameWorldRenderer.h>
#include <Widgets/Minimap/Minimap.h>
#include <Widgets/MissionMapWidget.h>
#include <Widgets/WorldMapWidget.h>
#include <Windows/Playbooks/PlaybookFile.h>
#include <Windows/Playbooks/PlaybookWindow.h>
#include <Windows/PlaybooksWindow.h>

namespace {
    struct Player {
        GW::Constants::Profession primary = GW::Constants::Profession::None;
        std::array<GW::Constants::SkillID, 8> skills{};
    };

    Player GetPlayer(const GW::AgentLiving& self)
    {
        Player player;
        player.primary = static_cast<GW::Constants::Profession>(self.primary);
        if (const auto* skillbar = GW::SkillbarMgr::GetPlayerSkillbar()) {
            for (size_t i = 0; i < player.skills.size(); i++) {
                player.skills[i] = skillbar->skills[i].skill_id;
            }
        }
        return player;
    }

    bool MatchesProfessions(const std::vector<GW::Constants::Profession>& professions, const Player& player)
    {
        if (professions.empty()) return true;
        return std::ranges::contains(professions, player.primary);
    }

    bool AnySkillOnBar(const std::vector<GW::Constants::SkillID>& skills, const Player& player)
    {
        return std::ranges::any_of(skills, [&player](const GW::Constants::SkillID skill) {
            return std::ranges::contains(player.skills, skill);
        });
    }

    bool MatchesIncludeSkills(const std::vector<GW::Constants::SkillID>& skills, const Player& player)
    {
        return skills.empty() || AnySkillOnBar(skills, player);
    }

    bool MatchesExcludeSkills(const std::vector<GW::Constants::SkillID>& skills, const Player& player)
    {
        return !AnySkillOnBar(skills, player);
    }

    bool MatchesTeamSize(const PlaybookFile::Playbook& playbook)
    {
        const auto team_players = GW::PartyMgr::GetPartyPlayerCount();
        return team_players >= playbook.min_team_size && team_players <= playbook.max_team_size;
    }

    bool MatchesSkills(const PlaybookFile::Playbook& playbook, const Player& player)
    {
        return MatchesIncludeSkills(playbook.include_skills, player) && MatchesExcludeSkills(playbook.exclude_skills, player);
    }

    std::vector<const PlaybookFile::Entry*> FindPlaybooks(const uint32_t map_id, const GW::Constants::InstanceType instance, const Player& player)
    {
        std::vector<const PlaybookFile::Entry*> found;
        if (instance != GW::Constants::InstanceType::Explorable) return found;
        for (const auto& entry : PlaybookFile::Library()) {
            const auto& playbook = entry.playbook;
            if (!playbook.enabled || playbook.map_id != map_id) continue;
            if (!MatchesTeamSize(playbook) || !MatchesProfessions(playbook.professions, player) || !MatchesSkills(playbook, player)) continue;
            found.push_back(&entry);
        }
        return found;
    }

    std::vector<const PlaybookFile::Entry*> ApplicablePlaybooks()
    {
        const auto instance = GW::Map::GetInstanceType();
        if (instance != GW::Constants::InstanceType::Explorable && instance != GW::Constants::InstanceType::Outpost) return {};
        const auto* self = GW::Agents::GetControlledCharacter();
        if (!self) return {};
        return FindPlaybooks(static_cast<uint32_t>(GW::Map::GetMapID()), instance, GetPlayer(*self));
    }

    GW::GamePos ToGamePos(const PlaybookFile::Point& point)
    {
        return GW::GamePos{point.x, point.y, 0};
    }

    bool ProjectPoint(const MapOverlay::Frame& frame, const GW::GamePos& point, ImVec2& out)
    {
        GW::Vec2f world_map_pos;
        return WorldMapWidget::GamePosToWorldMap(point, world_map_pos) && frame.project(world_map_pos, out);
    }

    bool ProjectPoints(const MapOverlay::Frame& frame, const std::vector<GW::GamePos>& points, std::vector<ImVec2>& out)
    {
        out.clear();
        out.reserve(points.size());
        for (const auto& point : points) {
            ImVec2 screen;
            if (!ProjectPoint(frame, point, screen)) return false;
            out.push_back(screen);
        }
        return true;
    }

    constexpr ImU32 match_color = IM_COL32(40, 160, 70, 120);
    constexpr ImU32 running_color = IM_COL32(40, 160, 70, 70);

    float PixelsPerGameUnit(const MapOverlay::Frame& frame, const GW::GamePos& at)
    {
        ImVec2 origin, unit;
        if (!ProjectPoint(frame, at, origin) || !ProjectPoint(frame, {at.x + 1.f, at.y, 0}, unit)) return 0.f;
        return std::hypot(unit.x - origin.x, unit.y - origin.y);
    }

    std::vector<GW::GamePos> CirclePoints(const GW::GamePos& centre, const float radius)
    {
        constexpr int segments = 48;
        std::vector<GW::GamePos> points;
        points.reserve(segments);
        for (int i = 0; i < segments; i++) {
            const float angle = static_cast<float>(i) * DirectX::XM_2PI / segments;
            points.push_back({centre.x + radius * std::cos(angle), centre.y + radius * std::sin(angle), 0});
        }
        return points;
    }

    bool CardRing(const PlaybookFile::Card& card, std::vector<GW::GamePos>& ring)
    {
        ring.clear();
        switch (card.kind) {
            case PlaybookFile::EntryKind::circle:
                ring = CirclePoints(ToGamePos(card.location), card.radius);
                return true;
            case PlaybookFile::EntryKind::polygon:
                if (card.points.size() < 3) return false;
                for (const auto& point : card.points) ring.push_back(ToGamePos(point));
                return true;
            case PlaybookFile::EntryKind::instruction:
            case PlaybookFile::EntryKind::line:
                return false;
        }
        return false;
    }

    bool CardFill(const PlaybookFile::Card& card, std::vector<GW::GamePos>& fill)
    {
        return card.filled && CardRing(card, fill);
    }

    bool CardOutline(const PlaybookFile::Card& card, std::vector<GW::GamePos>& outline)
    {
        if (card.kind == PlaybookFile::EntryKind::line) {
            if (card.points.size() < 2) return false;
            outline = {ToGamePos(card.points[0]), ToGamePos(card.points[1])};
            return true;
        }
        if (!CardRing(card, outline)) return false;
        outline.push_back(outline.front());
        return true;
    }

    void DrawCard(const MapOverlay::Frame& frame, const PlaybookFile::Card& card)
    {
        std::vector<GW::GamePos> points;
        std::vector<ImVec2> screen;
        if (CardFill(card, points) && ProjectPoints(frame, points, screen)) {
            frame.draw_list->AddConcavePolyFilled(screen.data(), static_cast<int>(screen.size()), card.color);
        }
        if (!CardOutline(card, points) || !ProjectPoints(frame, points, screen)) return;
        const bool closed = card.kind != PlaybookFile::EntryKind::line;
        if (closed) screen.pop_back();
        const float px = std::max(1.f, card.thickness * PixelsPerGameUnit(frame, points.front()));
        frame.draw_list->AddPolyline(screen.data(), static_cast<int>(screen.size()), card.color, closed ? ImDrawFlags_Closed : ImDrawFlags_None, px);
    }

    void DrawOverlay(const MapOverlay::Frame& frame)
    {
        for (const auto* entry : ApplicablePlaybooks()) {
            for (const auto& card : entry->playbook.cards) {
                if (card.enabled) DrawCard(frame, card);
            }
        }
    }

    void OnMissionMapOverlay(const MapOverlay::Frame& frame)
    {
        if (PlaybooksWindow::Instance().draw_on_mission_map) DrawOverlay(frame);
    }

    void OnWorldMapOverlay(const MapOverlay::Frame& frame)
    {
        if (PlaybooksWindow::Instance().draw_on_world_map) DrawOverlay(frame);
    }

    void AddCardGeometry(std::vector<D3DVertex>& triangles, const PlaybookFile::Card& card)
    {
        std::vector<GW::GamePos> points;
        if (CardFill(card, points)) {
            for (const auto idx : mapbox::earcut<unsigned>(std::vector{{points}})) {
                triangles.emplace_back(points[idx].x, points[idx].y, card.color);
            }
        }
        if (!CardOutline(card, points)) return;
        std::vector<D3DVertex> centre;
        centre.reserve(points.size());
        for (const auto& point : points) {
            centre.emplace_back(point.x, point.y, card.color);
        }
        const auto strip = D3DThickPolyline(centre, card.thickness);
        triangles.insert(triangles.end(), strip.begin(), strip.end());
    }

    std::vector<D3DVertex> BuildMinimapTriangles()
    {
        std::vector<D3DVertex> triangles;
        for (const auto* entry : ApplicablePlaybooks()) {
            for (const auto& card : entry->playbook.cards) {
                if (card.enabled) AddCardGeometry(triangles, card);
            }
        }
        return triangles;
    }

    class PlaybookMinimapRenderer : public MinimapRenderer {
    public:
        void RenderMinimap(IDirect3DDevice9* device, const MinimapRenderContext& context) override
        {
            if (!PlaybooksWindow::Instance().draw_on_minimap || context.view_override) return;
            const auto triangles = BuildMinimapTriangles();
            if (triangles.size() < 3) return;
            const auto identity = DirectX::XMMatrixIdentity();
            device->SetTransform(D3DTS_WORLD, reinterpret_cast<const D3DMATRIX*>(&identity));
            device->SetFVF(D3DFVF_CUSTOMVERTEX);
            device->DrawPrimitiveUP(D3DPT_TRIANGLELIST, static_cast<UINT>(triangles.size() / 3), triangles.data(), sizeof(D3DVertex));
        }
    };

    PlaybookMinimapRenderer minimap_renderer;

    std::vector<GameWorldRenderer::GenericPolyRenderable> world_renderables;
    std::vector<std::string> world_files;
    uint32_t world_revision = std::numeric_limits<uint32_t>::max();
    int world_token = 0;

    void AddCardToWorld(std::vector<GameWorldRenderer::GenericPolyRenderable>& out, const GW::Constants::MapID map_id, const PlaybookFile::Card& card)
    {
        std::vector<GW::GamePos> points;
        if (CardFill(card, points)) out.emplace_back(map_id, points, card.color, true);
        if (!CardOutline(card, points)) return;
        auto& outline = out.emplace_back(map_id, points, card.color, false);
        outline.thickness = card.thickness;
    }

    std::vector<std::string> ApplicableFileNames(const std::vector<const PlaybookFile::Entry*>& applicable)
    {
        std::vector<std::string> names;
        names.reserve(applicable.size());
        for (const auto* entry : applicable) {
            names.push_back(entry->file_name);
        }
        return names;
    }

    void SyncWorldRenderables()
    {
        const auto applicable = ApplicablePlaybooks();
        const auto names = ApplicableFileNames(applicable);
        const auto revision = PlaybookFile::Revision();
        if (names == world_files && revision == world_revision) return;
        world_files = names;
        world_revision = revision;
        world_renderables.clear();
        for (const auto* entry : applicable) {
            const auto map_id = static_cast<GW::Constants::MapID>(entry->playbook.map_id);
            for (const auto& card : entry->playbook.cards) {
                if (card.enabled) AddCardToWorld(world_renderables, map_id, card);
            }
        }
    }

    void DrawInWorld(IDirect3DDevice9* device)
    {
        if (!PlaybooksWindow::Instance().draw_in_world || GW::UI::GetIsWorldMapShowing()) return;
        SyncWorldRenderables();
        if (world_renderables.empty()) return;

        const D3DStateGuard state_guard(device);
        if (!GameWorldCompositor::SetupPipeline(device, GameWorldRenderer::GetOccludeBehindTerrain(), GameWorldRenderer::GetRenderMaxDistance(), 0.f)) return;

        const auto drape_timer = TIMER_INIT();
        bool drape_budget_spent = false;
        for (auto& renderable : world_renderables) {
            if (renderable.vb == nullptr) {
                if (drape_budget_spent) continue;
                renderable.Draw(device);
                if (TIMER_DIFF(drape_timer) >= 2) drape_budget_spent = true;
            }
            else {
                renderable.Draw(device);
            }
        }
    }

    std::string PlaybookLabel(const PlaybookFile::Entry& entry)
    {
        if (!entry.playbook.title.empty()) return entry.playbook.title;
        return TextUtils::WStringToString(std::filesystem::path(TextUtils::StringToWString(entry.file_name)).stem().wstring());
    }

    void DrawProfessionIcons(const std::vector<GW::Constants::Profession>& professions)
    {
        if (professions.empty()) {
            ImGui::TextUnformatted("Any");
            return;
        }
        const float size = ImGui::GetTextLineHeight();
        for (size_t i = 0; i < professions.size(); i++) {
            if (i > 0) ImGui::SameLine();
            const auto name = ToolboxUtils::GetProfessionName(professions[i])->string();
            if (const auto icon = *Resources::GetProfessionIcon(professions[i])) {
                ImGui::Image(reinterpret_cast<ImTextureID>(icon), ImVec2(size, size));
            }
            else {
                ImGui::TextUnformatted(name.c_str());
            }
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", name.c_str());
        }
    }

    void CreatePlaybookForMap()
    {
        const auto map_id = static_cast<uint32_t>(GW::Map::GetMapID());
        if (map_id == 0) {
            Log::Error("Playbook create: a new playbook needs a map");
            return;
        }
        PlaybookWindow::OpenNew(map_id);
    }

    void MarkIfMatches(const bool matches)
    {
        if (matches) ImGui::TableSetBgColor(ImGuiTableBgTarget_CellBg, match_color);
    }

    void DrawFooterButtons()
    {
        if (ImGui::Button("New Playbook")) CreatePlaybookForMap();
        ImGui::SameLine();
        if (ImGui::Button("Open Playbooks Folder")) {
            ShellExecuteW(nullptr, L"open", PlaybookFile::FolderPath().c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        }
    }

    void DrawPlaybookTable()
    {
        const float button_size = ImGui::GetFrameHeight();
        const float spacing = ImGui::GetStyle().ItemSpacing.x;
        const float footer_height = ImGui::GetFrameHeightWithSpacing();

        const auto& library = PlaybookFile::Library();
        const auto applicable = ApplicablePlaybooks();
        const auto* self = GW::Agents::GetControlledCharacter();
        const std::optional<Player> player = self ? std::optional<Player>(GetPlayer(*self)) : std::nullopt;
        const auto current_map = static_cast<uint32_t>(GW::Map::GetMapID());

        const auto table_flags = ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_ScrollY;
        if (!ImGui::BeginTable("##playbook_table", 8, table_flags, ImVec2(0.f, -footer_height))) return;
        ImGui::TableSetupColumn("##enabled", ImGuiTableColumnFlags_WidthFixed, button_size);
        ImGui::TableSetupColumn("Name");
        ImGui::TableSetupColumn("Map");
        ImGui::TableSetupColumn("Team");
        ImGui::TableSetupColumn("Professions");
        ImGui::TableSetupColumn("Skills");
        ImGui::TableSetupColumn("Entries");
        ImGui::TableSetupColumn("##actions", ImGuiTableColumnFlags_WidthFixed, 4.f * button_size + 4.f * spacing);
        ImGui::TableHeadersRow();

        std::vector<std::string> order_names;
        order_names.reserve(library.size());
        for (const auto& entry : library) {
            order_names.push_back(entry.file_name);
        }
        bool reordered = false;
        std::optional<std::string> to_delete;
        std::optional<std::pair<std::string, bool>> enabled_changed;

        for (size_t i = 0; i < library.size(); i++) {
            const auto& entry = library[i];
            const auto& playbook = entry.playbook;
            ImGui::TableNextRow();
            ImGui::PushID(static_cast<int>(i));
            const bool running = std::ranges::any_of(applicable, [&entry](const PlaybookFile::Entry* applied) { return applied->file_name == entry.file_name; });
            if (running) ImGui::TableSetBgColor(ImGuiTableBgTarget_RowBg0, running_color);

            ImGui::TableNextColumn();
            bool enabled = playbook.enabled;
            if (ImGui::Checkbox("##enabled", &enabled)) enabled_changed = std::make_pair(entry.file_name, enabled);

            ImGui::TableNextColumn();
            ImGui::TextUnformatted(PlaybookLabel(entry).c_str());

            ImGui::TableNextColumn();
            MarkIfMatches(playbook.map_id == current_map);
            ImGui::TextUnformatted(Resources::GetMapName(static_cast<GW::Constants::MapID>(playbook.map_id))->string().c_str());

            ImGui::TableNextColumn();
            MarkIfMatches(MatchesTeamSize(playbook));
            ImGui::Text("%u-%u", playbook.min_team_size, playbook.max_team_size);

            ImGui::TableNextColumn();
            MarkIfMatches(player && MatchesProfessions(playbook.professions, *player));
            DrawProfessionIcons(playbook.professions);

            ImGui::TableNextColumn();
            MarkIfMatches(player && MatchesSkills(playbook, *player));
            const auto skills_text = playbook.include_skills.empty() ? std::string("Any") : std::format("{} skills", playbook.include_skills.size());
            ImGui::TextUnformatted(skills_text.c_str());

            ImGui::TableNextColumn();
            ImGui::Text("%zu", playbook.cards.size());

            ImGui::TableNextColumn();
            reordered |= GuiUtils::ReorderButtons(order_names, i, order_names.size(), button_size, spacing, "PLAYBOOK_ROW");
            if (ImGui::Button(ICON_FA_EDIT, {button_size, button_size})) PlaybookWindow::Open(entry.file_name);
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("Edit playbook");
            ImGui::SameLine(0.f, spacing);
            bool confirmed = false;
            if (ImGui::ConfirmButton(ICON_FA_TRASH "##delete_playbook", &confirmed, "Delete this playbook?")) {
                to_delete = entry.file_name;
            }

            ImGui::PopID();
        }
        ImGui::EndTable();

        if (enabled_changed) {
            const auto found = std::ranges::find(library, enabled_changed->first, &PlaybookFile::Entry::file_name);
            if (found != library.end()) {
                auto playbook = found->playbook;
                playbook.enabled = enabled_changed->second;
                std::string error;
                if (!PlaybookFile::Save(enabled_changed->first, playbook, error)) {
                    Log::Error("Playbook %s: %s", enabled_changed->first.c_str(), error.c_str());
                }
            }
        }

        if (reordered) {
            for (size_t position = 0; position < order_names.size(); position++) {
                const auto found = std::ranges::find(library, order_names[position], &PlaybookFile::Entry::file_name);
                if (found == library.end() || found->playbook.order == position) continue;
                auto playbook = found->playbook;
                playbook.order = static_cast<uint32_t>(position);
                std::string error;
                if (!PlaybookFile::Save(order_names[position], playbook, error)) {
                    Log::Error("Playbook %s: %s", order_names[position].c_str(), error.c_str());
                }
            }
        }

        if (to_delete) {
            PlaybookWindow::OnFileDeleted(*to_delete);
            std::string error;
            if (!PlaybookFile::Delete(*to_delete, error)) {
                Log::Error("Playbook delete: %s", error.c_str());
            }
        }
    }
}

std::vector<const PlaybookFile::Entry*> PlaybooksWindow::GetApplicablePlaybooks() const
{
    return ApplicablePlaybooks();
}

void PlaybooksWindow::LoadSettings(SettingsDoc& doc, ToolboxIni* legacy)
{
    ToolboxWindow::LoadSettings(doc, legacy);
    PlaybookFile::Reload();
}

void PlaybooksWindow::Initialize()
{
    ToolboxWindow::Initialize();
    SettingsRegistry::RegisterField(this, "draw_on_minimap", &draw_on_minimap);
    SettingsRegistry::RegisterField(this, "draw_on_mission_map", &draw_on_mission_map);
    SettingsRegistry::RegisterField(this, "draw_on_world_map", &draw_on_world_map);
    SettingsRegistry::RegisterField(this, "draw_in_world", &draw_in_world);
    MinimapRenderer::RegisterRenderer(&minimap_renderer);
    MissionMapWidget::AddOverlayCallback(&OnMissionMapOverlay);
    WorldMapWidget::AddOverlayCallback(&OnWorldMapOverlay);
    if (!world_token) world_token = GameWorldCompositor::RegisterDraw(&DrawInWorld);
}

void PlaybooksWindow::DrawSettingsInternal()
{
    ImGui::Checkbox("Draw playbooks on the minimap", &draw_on_minimap);
    ImGui::Checkbox("Draw playbooks on the mission map", &draw_on_mission_map);
    ImGui::Checkbox("Draw playbooks on the world map", &draw_on_world_map);
    ImGui::Checkbox("Draw playbooks in the game world", &draw_in_world);
    ImGui::ShowHelp("Draws the enabled playbooks for the current map on each surface ticked here.");
}

void PlaybooksWindow::Terminate()
{
    if (world_token) {
        GameWorldCompositor::UnregisterDraw(world_token);
        world_token = 0;
    }
    world_renderables.clear();
    world_files.clear();
    world_revision = std::numeric_limits<uint32_t>::max();
    MinimapRenderer::UnregisterRenderer(&minimap_renderer);
    MissionMapWidget::RemoveOverlayCallback(&OnMissionMapOverlay);
    WorldMapWidget::RemoveOverlayCallback(&OnWorldMapOverlay);
    ToolboxWindow::Terminate();
}

void PlaybooksWindow::Draw(IDirect3DDevice9*)
{
    PlaybookWindow::Draw();
    if (!visible) return;
    ImGui::SetNextWindowSize(ImVec2(760.f, 360.f), ImGuiCond_FirstUseEver);
    if (ImGui::Begin(Name(), GetVisiblePtr(), GetWinFlags())) {
        DrawPlaybookTable();
        DrawFooterButtons();
    }
    ImGui::End();
}
