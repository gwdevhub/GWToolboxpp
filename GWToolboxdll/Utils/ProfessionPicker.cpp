#include "stdafx.h"

#include <algorithm>
#include <format>
#include <vector>

#include <GWCA/Constants/Constants.h>

#include <ImGuiAddons.h>
#include <Modules/Resources.h>
#include <Utils/ProfessionPicker.h>
#include <Utils/ToolboxUtils.h>

namespace {
    constexpr float preview_icon_size = 20.f;
    constexpr float grid_icon_size = 32.f;
    constexpr size_t grid_columns = 5;

    constexpr GW::Constants::Profession professions[] = {
        GW::Constants::Profession::Warrior, GW::Constants::Profession::Ranger,
        GW::Constants::Profession::Monk, GW::Constants::Profession::Necromancer, GW::Constants::Profession::Mesmer,
        GW::Constants::Profession::Elementalist, GW::Constants::Profession::Assassin, GW::Constants::Profession::Ritualist,
        GW::Constants::Profession::Paragon, GW::Constants::Profession::Dervish,
    };

    void DrawProfessionImage(ImDrawList* dl, const GW::Constants::Profession profession, const ImVec2& top_left, const float size)
    {
        const ImVec2 bottom_right(top_left.x + size, top_left.y + size);
        if (const auto texture = *Resources::GetProfessionIcon(profession)) {
            dl->AddImage(reinterpret_cast<ImTextureID>(texture), top_left, bottom_right);
        }
        else {
            dl->AddRectFilled(top_left, bottom_right, IM_COL32(50, 50, 50, 255));
        }
    }

    bool DrawProfessionIcon(const GW::Constants::Profession profession, const bool selected, const float size)
    {
        const auto top_left = ImGui::GetCursorScreenPos();
        const bool clicked = ImGui::InvisibleButton("##profession", ImVec2(size, size));
        const bool hovered = ImGui::IsItemHovered();
        const ImVec2 bottom_right(top_left.x + size, top_left.y + size);
        auto* dl = ImGui::GetWindowDrawList();
        DrawProfessionImage(dl, profession, top_left, size);
        if (selected) {
            dl->AddRect(top_left, bottom_right, IM_COL32(255, 200, 60, 255), 0.f, 0, 2.f);
        }
        else {
            dl->AddRectFilled(top_left, bottom_right, IM_COL32(0, 0, 0, 110));
            if (hovered) dl->AddRect(top_left, bottom_right, IM_COL32(255, 255, 255, 160));
        }
        if (hovered) ImGui::SetTooltip("%s", ToolboxUtils::GetProfessionName(profession)->string().c_str());
        return clicked;
    }

    bool DrawPopupContent(std::vector<GW::Constants::Profession>& selected)
    {
        bool changed = false;
        const float size = grid_icon_size * ImGui::FontScale();
        for (size_t i = 0; i < std::size(professions); i++) {
            if (i % grid_columns != 0) ImGui::SameLine();
            const auto profession = professions[i];
            const auto found = std::ranges::find(selected, profession);
            ImGui::PushID(static_cast<int>(profession));
            if (DrawProfessionIcon(profession, found != selected.end(), size)) {
                changed = true;
                if (found != selected.end()) selected.erase(found);
                else selected.push_back(profession);
            }
            ImGui::PopID();
        }
        if (ImGui::Button("Clear") && !selected.empty()) {
            selected.clear();
            changed = true;
        }
        ImGui::SameLine();
        ImGui::TextDisabled("%zu selected", selected.size());
        return changed;
    }
}

namespace ProfessionPicker {
    bool MultiSelect(const char* label, std::vector<GW::Constants::Profession>& selected, const char* empty_preview)
    {
        const auto id = ImGui::GetID(label);
        const std::string popup_id = std::format("##profession_picker_{}", id);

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
        for (const auto profession : professions) {
            if (std::ranges::find(selected, profession) == selected.end()) continue;
            const ImVec2 icon_min(x, icon_top);
            DrawProfessionImage(dl, profession, icon_min, icon_size);
            if (ImGui::IsMouseHoveringRect(icon_min, ImVec2(icon_min.x + icon_size, icon_min.y + icon_size))) {
                ImGui::SetTooltip("%s", ToolboxUtils::GetProfessionName(profession)->string().c_str());
            }
            x += icon_size + ImGui::GetStyle().ItemInnerSpacing.x;
        }
        if (selected.empty()) {
            dl->AddText(ImVec2(x, top_left.y + (height - ImGui::GetTextLineHeight()) * 0.5f), ImGui::GetColorU32(ImGuiCol_Text), empty_preview);
        }

        if (clicked) ImGui::OpenPopup(popup_id.c_str());
        bool changed = false;
        if (ImGui::BeginPopup(popup_id.c_str())) {
            changed = DrawPopupContent(selected);
            ImGui::EndPopup();
        }
        return changed;
    }
}
