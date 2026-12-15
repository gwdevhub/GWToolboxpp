#include "stdafx.h"

#include <algorithm>
#include <array>
#include <format>
#include <map>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include <GWCA/Constants/Constants.h>
#include <GWCA/Managers/SkillbarMgr.h>

#include <ImGuiAddons.h>
#include <Modules/Resources.h>
#include <Utils/GuiUtils.h>
#include <Utils/SkillPicker.h>
#include <Utils/SkillPlayability.h>
#include <Utils/TextUtils.h>
#include <Utils/ToolboxUtils.h>

namespace {
    constexpr float preview_icon_size = 20.f;
    constexpr size_t preview_icon_limit = 8;
    constexpr float grid_icon_size = 40.f;
    constexpr float popup_width = 540.f;
    constexpr float popup_height = 440.f;
    constexpr float search_width = 200.f;
    constexpr float tooltip_wrap_width = 24.f;

    constexpr GW::Constants::Profession professions[] = {
        GW::Constants::Profession::None, GW::Constants::Profession::Warrior, GW::Constants::Profession::Ranger,
        GW::Constants::Profession::Monk, GW::Constants::Profession::Necromancer, GW::Constants::Profession::Mesmer,
        GW::Constants::Profession::Elementalist, GW::Constants::Profession::Assassin, GW::Constants::Profession::Ritualist,
        GW::Constants::Profession::Paragon, GW::Constants::Profession::Dervish,
    };
    constexpr GW::Constants::Campaign campaigns[] = {
        GW::Constants::Campaign::Core, GW::Constants::Campaign::Prophecies, GW::Constants::Campaign::Factions,
        GW::Constants::Campaign::Nightfall, GW::Constants::Campaign::EyeOfTheNorth, GW::Constants::Campaign::BonusMissionPack,
    };

    enum class Organise { Profession, Campaign };

    struct Option {
        GW::Constants::SkillID id;
        std::string name;
        std::string name_lower;
        GW::Constants::Profession profession;
        GW::Constants::Campaign campaign;
        bool elite;
        GW::Constants::AttributeByte attribute;
        uint16_t title;
    };

    struct PickerState {
        std::array<char, 128> search{};
        Organise organise = Organise::Profession;
        std::vector<GW::Constants::Profession> filter_professions;
        std::vector<GW::Constants::Campaign> filter_campaigns;
    };

    std::vector<Option> options;
    bool options_ready = false;
    std::unordered_map<ImGuiID, PickerState> states;

    void BuildOptions()
    {
        if (!SkillPlayability::IsReady()) return;
        std::vector<Option> built;
        for (const auto skill_id : SkillPlayability::PlayableSkills()) {
            const auto* skill = GW::SkillbarMgr::GetSkillConstantData(skill_id);
            auto label = Resources::GetSkillName(skill_id)->string();
            auto label_lower = TextUtils::ToLower(label);
            built.push_back({skill_id, std::move(label), std::move(label_lower), static_cast<GW::Constants::Profession>(skill->profession), skill->campaign, skill->IsElite(), skill->attribute, skill->title});
        }
        std::ranges::sort(built, {}, &Option::name);
        options = std::move(built);
        options_ready = true;
    }

    const std::vector<Option>& AllOptions()
    {
        if (!options_ready) BuildOptions();
        return options;
    }

    const Option* FindOption(const GW::Constants::SkillID skill_id)
    {
        for (const auto& option : AllOptions()) {
            if (option.id == skill_id) return &option;
        }
        return nullptr;
    }

    bool Matches(const Option& option, const PickerState& state, const std::string& needle)
    {
        if (!state.filter_professions.empty() && std::ranges::find(state.filter_professions, option.profession) == state.filter_professions.end()) return false;
        if (!state.filter_campaigns.empty() && std::ranges::find(state.filter_campaigns, option.campaign) == state.filter_campaigns.end()) return false;
        return needle.empty() || option.name_lower.find(needle) != std::string::npos;
    }

    uint32_t GroupKey(const Option& option, const Organise organise)
    {
        return organise == Organise::Campaign ? std::to_underlying(option.campaign) : std::to_underlying(option.profession);
    }

    std::string GroupName(const Organise organise, const uint32_t key)
    {
        if (organise == Organise::Campaign) return Resources::GetCampaignName(static_cast<GW::Constants::Campaign>(key))->string();
        return ToolboxUtils::GetProfessionName(static_cast<GW::Constants::Profession>(key))->string();
    }

    void DrawSkillImage(ImDrawList* dl, const GW::Constants::SkillID skill_id, const ImVec2& top_left, const float size)
    {
        const ImVec2 bottom_right(top_left.x + size, top_left.y + size);
        if (const auto texture = *Resources::GetSkillImage(skill_id)) {
            dl->AddImage(reinterpret_cast<ImTextureID>(texture), top_left, bottom_right);
        }
        else {
            dl->AddRectFilled(top_left, bottom_right, IM_COL32(50, 50, 50, 255));
        }
    }

    void DrawTooltip(const Option& option)
    {
        ImGui::BeginTooltip();
        ImGui::PushTextWrapPos(ImGui::GetFontSize() * tooltip_wrap_width);
        ImGui::TextUnformatted(option.name.c_str());
        std::string subtitle = std::format("{} - {}", ToolboxUtils::GetProfessionName(option.profession)->string(), Resources::GetCampaignName(option.campaign)->string());
        if (option.elite) subtitle += " - Elite";
        ImGui::TextDisabled("%s", subtitle.c_str());
        if (const auto* skill = GW::SkillbarMgr::GetSkillConstantData(option.id)) {
            const auto description = Resources::DecodeStringId(skill->description)->string();
            if (!description.empty()) ImGui::TextUnformatted(description.c_str());
        }
        ImGui::PopTextWrapPos();
        ImGui::EndTooltip();
    }

    bool DrawSkillIcon(const Option& option, const bool selected, const float size)
    {
        const auto top_left = ImGui::GetCursorScreenPos();
        const bool clicked = ImGui::InvisibleButton("##skill", ImVec2(size, size));
        const bool hovered = ImGui::IsItemHovered();
        const ImVec2 bottom_right(top_left.x + size, top_left.y + size);
        auto* dl = ImGui::GetWindowDrawList();
        DrawSkillImage(dl, option.id, top_left, size);
        if (selected) {
            dl->AddRect(top_left, bottom_right, IM_COL32(255, 200, 60, 255), 0.f, 0, 2.f);
        }
        else {
            dl->AddRectFilled(top_left, bottom_right, IM_COL32(0, 0, 0, 110));
            if (hovered) dl->AddRect(top_left, bottom_right, IM_COL32(255, 255, 255, 160));
        }
        if (hovered) DrawTooltip(option);
        return clicked;
    }

    void DrawGroupHeader(const Organise organise, const uint32_t key)
    {
        ImGui::TextUnformatted(GroupName(organise, key).c_str());
    }

    bool ByAttributeTitleThenName(const Option* a, const Option* b)
    {
        if (a->attribute != b->attribute) return std::to_underlying(a->attribute) < std::to_underlying(b->attribute);
        if (a->title != b->title) return a->title < b->title;
        return a->name < b->name;
    }

    bool DrawGrid(const PickerState& state, const std::string& needle, std::vector<GW::Constants::SkillID>& selected)
    {
        std::map<uint32_t, std::vector<const Option*>> groups;
        for (const auto& option : AllOptions()) {
            if (Matches(option, state, needle)) groups[GroupKey(option, state.organise)].push_back(&option);
        }
        if (state.organise == Organise::Profession) {
            for (auto& [key, members] : groups) std::ranges::sort(members, ByAttributeTitleThenName);
        }
        if (groups.empty()) {
            ImGui::TextDisabled("No skills match");
            return false;
        }

        const float size = grid_icon_size * ImGui::FontScale();
        const auto columns = std::max<size_t>(1, static_cast<size_t>(ImGui::GetContentRegionAvail().x / (size + ImGui::GetStyle().ItemSpacing.x)));
        bool changed = false;
        for (const auto& [key, members] : groups) {
            if (state.organise == Organise::Campaign) {
                DrawGroupHeader(state.organise, key);
            }
            for (size_t i = 0; i < members.size(); i++) {
                if (i % columns != 0) ImGui::SameLine();
                const auto& option = *members[i];
                const auto found = std::ranges::find(selected, option.id);
                ImGui::PushID(static_cast<int>(option.id));
                if (DrawSkillIcon(option, found != selected.end(), size)) {
                    changed = true;
                    if (found != selected.end()) selected.erase(found);
                    else selected.push_back(option.id);
                }
                ImGui::PopID();
            }
            ImGui::Spacing();
        }
        return changed;
    }

    void DrawOrganiseMenu(PickerState& state)
    {
        if (!ImGui::BeginPopup("##organise")) return;
        if (ImGui::Selectable("Profession", state.organise == Organise::Profession)) state.organise = Organise::Profession;
        if (ImGui::Selectable("Campaign", state.organise == Organise::Campaign)) state.organise = Organise::Campaign;
        ImGui::EndPopup();
    }

    void DrawFilterMenu(PickerState& state)
    {
        if (!ImGui::BeginPopup("##filter")) return;
        ImGui::TextDisabled("Professions");
        for (const auto profession : professions) {
            bool enabled = std::ranges::find(state.filter_professions, profession) != state.filter_professions.end();
            const auto name = ToolboxUtils::GetProfessionName(profession)->string();
            if (ImGui::Checkbox(name.c_str(), &enabled)) {
                if (enabled) state.filter_professions.push_back(profession);
                else std::erase(state.filter_professions, profession);
            }
        }
        ImGui::Separator();
        ImGui::TextDisabled("Campaigns");
        for (const auto campaign : campaigns) {
            bool enabled = std::ranges::find(state.filter_campaigns, campaign) != state.filter_campaigns.end();
            const auto name = Resources::GetCampaignName(campaign)->string();
            if (ImGui::Checkbox(name.c_str(), &enabled)) {
                if (enabled) state.filter_campaigns.push_back(campaign);
                else std::erase(state.filter_campaigns, campaign);
            }
        }
        ImGui::Separator();
        if (ImGui::Button("Clear filters")) {
            state.filter_professions.clear();
            state.filter_campaigns.clear();
        }
        ImGui::EndPopup();
    }

    bool DrawPopupContent(PickerState& state, std::vector<GW::Constants::SkillID>& selected)
    {
        bool changed = false;
        ImGui::SetNextItemWidth(search_width * ImGui::FontScale());
        ImGui::InputTextWithHint("##skill_search", "Search skills...", state.search.data(), state.search.size());
        ImGui::SameLine();
        if (ImGui::Button(ICON_FA_LAYER_GROUP)) ImGui::OpenPopup("##organise");
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Organise by profession or campaign");
        ImGui::SameLine();
        if (ImGui::Button(ICON_FA_FILTER)) ImGui::OpenPopup("##filter");
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Filter by profession or campaign");
        ImGui::SameLine();
        if (ImGui::Button("Clear") && !selected.empty()) {
            selected.clear();
            changed = true;
        }
        DrawOrganiseMenu(state);
        DrawFilterMenu(state);

        const auto needle = TextUtils::ToLower(std::string_view(state.search.data()));
        const auto& padding = ImGui::GetStyle().WindowPadding;
        const ImVec2 grid_size(popup_width * ImGui::FontScale() - 2.f * padding.x, popup_height * ImGui::FontScale() - ImGui::GetFrameHeightWithSpacing() - ImGui::GetTextLineHeightWithSpacing() - 2.f * padding.y);
        if (ImGui::BeginChild("##skill_grid", grid_size, true)) {
            changed |= DrawGrid(state, needle, selected);
        }
        ImGui::EndChild();
        ImGui::TextDisabled("%zu selected", selected.size());
        return changed;
    }
}

namespace SkillPicker {
    bool MultiSelect(const char* label, std::vector<GW::Constants::SkillID>& selected, const char* empty_preview, const SkillPickerFlags flags)
    {
        const auto id = ImGui::GetID(label);
        auto& state = states[id];
        const std::string popup_id = std::format("##skill_picker_{}", id);

        const float width = ImGui::CalcItemWidth();
        const float height = ImGui::GetFrameHeight();
        const auto top_left = ImGui::GetCursorScreenPos();
        const bool clicked = ImGui::InvisibleButton(label, ImVec2(width, height));
        const bool hovered = ImGui::IsItemHovered();
        auto* dl = ImGui::GetWindowDrawList();
        dl->AddRectFilled(top_left, ImVec2(top_left.x + width, top_left.y + height), ImGui::GetColorU32(hovered ? ImGuiCol_FrameBgHovered : ImGuiCol_FrameBg), ImGui::GetStyle().FrameRounding);

        const float icon_size = preview_icon_size * ImGui::FontScale();
        const float padding = ImGui::GetStyle().FramePadding.x;
        const float icon_top = top_left.y + (height - icon_size) * 0.5f;
        float x = top_left.x + padding;
        size_t shown = 0;
        for (const auto skill_id : selected) {
            if (shown == preview_icon_limit) break;
            if (!FindOption(skill_id)) continue;
            const ImVec2 icon_min(x, icon_top);
            DrawSkillImage(dl, skill_id, icon_min, icon_size);
            if (ImGui::IsMouseHoveringRect(icon_min, ImVec2(icon_min.x + icon_size, icon_min.y + icon_size))) {
                ImGui::SetTooltip("%s", Resources::GetSkillName(skill_id)->string().c_str());
            }
            x += icon_size + ImGui::GetStyle().ItemInnerSpacing.x;
            shown++;
        }
        const bool show_count = !selected.empty() && !(flags & SkillPickerFlags_NoSelectedCount);
        const auto preview = selected.empty() ? std::string(empty_preview) : show_count ? std::format("{} selected", selected.size()) : std::string();
        dl->AddText(ImVec2(x, top_left.y + (height - ImGui::GetTextLineHeight()) * 0.5f), ImGui::GetColorU32(ImGuiCol_Text), preview.c_str());


        if (clicked) ImGui::OpenPopup(popup_id.c_str());
        bool changed = false;
        if (ImGui::BeginPopup(popup_id.c_str())) {
            changed = DrawPopupContent(state, selected);
            ImGui::EndPopup();
        }
        return changed;
    }
}
