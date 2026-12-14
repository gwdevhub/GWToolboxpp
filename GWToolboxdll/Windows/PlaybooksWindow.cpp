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
#include <Widgets/Minimap/Minimap.h>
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

    bool MatchesProfessions(const std::vector<std::string>& professions, const Player& player)
    {
        if (professions.empty()) return true;
        return std::ranges::any_of(professions, [&player](const std::string& name) {
            const auto profession = PlaybookFile::ProfessionByName(name);
            return profession != GW::Constants::Profession::None && profession == player.primary;
        });
    }

    std::unordered_map<std::string, std::optional<std::vector<GW::Constants::SkillID>>> decoded_builds;

    const std::optional<std::vector<GW::Constants::SkillID>>& DecodedBuild(const std::string& code)
    {
        const auto found = decoded_builds.find(code);
        if (found != decoded_builds.end()) return found->second;
        return decoded_builds.emplace(code, PlaybookFile::DecodeBuildCode(code)).first->second;
    }

    bool BuildOnBar(const std::vector<GW::Constants::SkillID>& build, const Player& player)
    {
        return std::ranges::all_of(build, [&player](const GW::Constants::SkillID skill) {
            return std::ranges::find(player.skills, skill) != player.skills.end();
        });
    }

    bool AnyBuildOnBar(const std::vector<std::string>& codes, const Player& player)
    {
        return std::ranges::any_of(codes, [&player](const std::string& code) {
            const auto& build = DecodedBuild(code);
            return build && BuildOnBar(*build, player);
        });
    }

    bool HasBuildCode(const std::vector<std::string>& codes)
    {
        return std::ranges::any_of(codes, [](const std::string& code) { return !code.empty(); });
    }

    bool MatchesIncludeBuilds(const std::vector<std::string>& codes, const Player& player)
    {
        return !HasBuildCode(codes) || AnyBuildOnBar(codes, player);
    }

    bool MatchesExcludeBuilds(const std::vector<std::string>& codes, const Player& player)
    {
        return !AnyBuildOnBar(codes, player);
    }

    bool MatchesTeamSize(const PlaybookFile::Playbook& playbook)
    {
        const auto team_players = GW::PartyMgr::GetPartyPlayerCount();
        return team_players >= playbook.min_team_size && team_players <= playbook.max_team_size;
    }

    bool MatchesBuilds(const PlaybookFile::Playbook& playbook, const Player& player)
    {
        return MatchesIncludeBuilds(playbook.include_builds, player) && MatchesExcludeBuilds(playbook.exclude_builds, player);
    }

    std::vector<const PlaybookFile::Entry*> FindPlaybooks(const uint32_t map_id, const GW::Constants::InstanceType instance, const Player& player)
    {
        std::vector<const PlaybookFile::Entry*> found;
        if (instance != GW::Constants::InstanceType::Explorable) return found;
        for (const auto& entry : PlaybookFile::Library()) {
            const auto& playbook = entry.playbook;
            if (!playbook.enabled || playbook.map_id != map_id) continue;
            if (!MatchesTeamSize(playbook) || !MatchesProfessions(playbook.professions, player) || !MatchesBuilds(playbook, player)) continue;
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

    std::vector<std::string> drawn_files;
    uint32_t drawn_revision = std::numeric_limits<uint32_t>::max();

    GW::GamePos ToGamePos(const PlaybookFile::Point& point)
    {
        return GW::GamePos{point.x, point.y, 0};
    }

    constexpr ImU32 match_color = IM_COL32(40, 160, 70, 120);
    constexpr ImU32 running_color = IM_COL32(40, 160, 70, 70);

    uint32_t Owner()
    {
        return static_cast<uint32_t>(reinterpret_cast<uintptr_t>(&PlaybooksWindow::Instance()));
    }

    void PushDrawings(const std::vector<const PlaybookFile::Entry*>& applicable)
    {
        auto& renderer = Minimap::Instance().custom_renderer;
        renderer.ClearExternalShapes(Owner());
        for (const auto* entry : applicable) {
            const auto map_id = static_cast<GW::Constants::MapID>(entry->playbook.map_id);
            for (const auto& card : entry->playbook.cards) {
                if (!card.enabled) continue;
                const Color color = card.color;
                switch (card.kind) {
                    case PlaybookFile::EntryKind::instruction:
                        break;
                    case PlaybookFile::EntryKind::line:
                        if (card.points.size() >= 2) renderer.AddExternalLine(ToGamePos(card.points[0]), ToGamePos(card.points[1]), color, map_id, Owner());
                        break;
                    case PlaybookFile::EntryKind::circle:
                        renderer.AddExternalCircle(ToGamePos(card.location), card.radius, color, card.filled, map_id, Owner());
                        break;
                    case PlaybookFile::EntryKind::polygon: {
                        if (card.points.size() < 3) break;
                        std::vector<GW::GamePos> points;
                        for (const auto& point : card.points) points.push_back(ToGamePos(point));
                        renderer.AddExternalPolygon(points, color, card.filled, map_id, Owner());
                        break;
                    }
                }
            }
        }
        renderer.CommitExternalShapes();
    }

    std::string PlaybookLabel(const PlaybookFile::Entry& entry)
    {
        if (!entry.playbook.title.empty()) return entry.playbook.title;
        return TextUtils::WStringToString(std::filesystem::path(TextUtils::StringToWString(entry.file_name)).stem().wstring());
    }

    void DrawProfessionIcons(const std::vector<std::string>& professions)
    {
        if (professions.empty()) {
            ImGui::TextUnformatted("Any");
            return;
        }
        const float size = ImGui::GetTextLineHeight();
        for (size_t i = 0; i < professions.size(); i++) {
            if (i > 0) ImGui::SameLine();
            const auto profession = PlaybookFile::ProfessionByName(professions[i]);
            if (const auto icon = *Resources::GetProfessionIcon(profession)) {
                ImGui::Image(reinterpret_cast<ImTextureID>(icon), ImVec2(size, size));
            }
            else {
                ImGui::TextUnformatted(professions[i].c_str());
            }
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", professions[i].c_str());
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

    void DrawPlaybookTable()
    {
        const float button_size = ImGui::GetFrameHeight();
        const float spacing = ImGui::GetStyle().ItemSpacing.x;

        if (ImGui::Button(ICON_FA_PLUS, {button_size, button_size})) CreatePlaybookForMap();
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Create a playbook for this map");
        ImGui::SameLine();

        const auto& library = PlaybookFile::Library();
        const auto applicable = ApplicablePlaybooks();
        const auto* self = GW::Agents::GetControlledCharacter();
        const std::optional<Player> player = self ? std::optional<Player>(GetPlayer(*self)) : std::nullopt;
        const auto current_map = static_cast<uint32_t>(GW::Map::GetMapID());

        if (!ImGui::BeginTable("##playbook_table", 8, ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchProp)) return;
        ImGui::TableSetupColumn("##enabled", ImGuiTableColumnFlags_WidthFixed, button_size);
        ImGui::TableSetupColumn("Name");
        ImGui::TableSetupColumn("Map");
        ImGui::TableSetupColumn("Team");
        ImGui::TableSetupColumn("Professions");
        ImGui::TableSetupColumn("Builds");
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
            MarkIfMatches(player && MatchesBuilds(playbook, *player));
            const auto build_count = std::ranges::count_if(playbook.include_builds, [](const std::string& code) { return !code.empty(); });
            const auto builds_text = build_count == 0 ? std::string("Any") : std::format("{} builds", build_count);
            ImGui::TextUnformatted(builds_text.c_str());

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

void PlaybooksWindow::Update(float)
{
    const auto applicable = ApplicablePlaybooks();
    std::vector<std::string> files;
    for (const auto* entry : applicable) {
        files.push_back(entry->file_name);
    }
    const auto revision = PlaybookFile::Revision();
    if (files == drawn_files && revision == drawn_revision) return;
    drawn_files = std::move(files);
    drawn_revision = revision;
    PushDrawings(applicable);
}

void PlaybooksWindow::Terminate()
{
    drawn_files.clear();
    drawn_revision = std::numeric_limits<uint32_t>::max();
    PushDrawings({});
    ToolboxWindow::Terminate();
}

void PlaybooksWindow::Draw(IDirect3DDevice9*)
{
    PlaybookWindow::Draw();
    if (!visible) return;
    ImGui::SetNextWindowSize(ImVec2(760.f, 360.f), ImGuiCond_FirstUseEver);
    if (ImGui::Begin(Name(), GetVisiblePtr(), GetWinFlags())) {
        DrawPlaybookTable();
    }
    ImGui::End();
}
