#include "stdafx.h"

#include <cmath>
#include <format>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include <GWCA/GameEntities/Agent.h>

#include <ImGuiAddons.h>
#include <Utils/FontLoader.h>
#include <Windows/Playbooks/PlaybookFile.h>
#include <Widgets/PlaybookWidget.h>
#include <Windows/PlaybooksWindow.h>

namespace {
    PlaybookWidget::Settings settings;

    constexpr float title_scale = 0.55f;
    constexpr float min_width = 350.f;
    constexpr float description_line_scale = 0.8f;
    constexpr float description_font_scale = 0.7f;
    constexpr size_t button_slots = 3;

    float SquareDistanceTo(const GW::GamePos& from, const PlaybookFile::Point& to)
    {
        return GW::GetSquareDistance(GW::Vec2f{from.x, from.y}, GW::Vec2f{to.x, to.y});
    }

    struct ActiveCard {
        const PlaybookFile::Entry* entry;
        size_t index;
        float square_distance;
    };

    using CardKey = std::pair<std::string, size_t>;

    CardKey KeyOf(const ActiveCard& card)
    {
        return {card.entry->file_name, card.index};
    }

    std::optional<CardKey> selected_card;

    std::vector<ActiveCard> ValidCards(const std::vector<const PlaybookFile::Entry*>& applicable, const GW::GamePos& position)
    {
        std::vector<ActiveCard> valid;
        for (const auto* entry : applicable) {
            const auto& cards = entry->playbook.cards;
            for (size_t i = 0; i < cards.size(); i++) {
                const auto& card = cards[i];
                if (!card.enabled || card.kind != PlaybookFile::EntryKind::instruction) continue;
                const auto distance = SquareDistanceTo(position, card.location);
                if (distance > card.radius * card.radius) continue;
                valid.push_back({entry, i, distance});
            }
        }
        std::ranges::sort(valid, {}, &ActiveCard::square_distance);
        return valid;
    }

    size_t SelectedPosition(const std::vector<ActiveCard>& valid)
    {
        for (size_t i = 0; i < valid.size(); i++) {
            if (selected_card && KeyOf(valid[i]) == *selected_card) return i;
        }
        return 0;
    }

    void CycleSelection(const std::vector<ActiveCard>& valid, const bool forward)
    {
        const auto count = valid.size();
        const auto position = SelectedPosition(valid);
        const auto next = forward ? (position + 1) % count : (position + count - 1) % count;
        selected_card = KeyOf(valid[next]);
    }

    enum class HeaderAction { none, previous, next, playbooks };

    float HeaderItemSize()
    {
        ImGui::PushFont(FontLoader::GetFont(), settings.text_size * title_scale);
        const auto size = ImGui::GetFrameHeight();
        ImGui::PopFont();
        return size;
    }

    float ButtonAreaWidth(const float size)
    {
        const auto spacing = ImGui::GetStyle().ItemSpacing.x;
        return static_cast<float>(button_slots) * size + static_cast<float>(button_slots - 1) * spacing;
    }

    HeaderAction DrawHeaderButtons(const bool show_cycle, const bool show_playbooks, const float top)
    {
        ImGui::PushFont(FontLoader::GetFont(), settings.text_size * title_scale);
        const auto size = ImGui::GetFrameHeight();
        const auto spacing = ImGui::GetStyle().ItemSpacing.x;
        const auto padding = ImGui::GetStyle().WindowPadding.x;
        const auto area_left = ImGui::GetWindowWidth() - padding - ButtonAreaWidth(size);
        auto action = HeaderAction::none;

        const auto button = [&](const size_t slot, const char* icon, const char* tooltip, const HeaderAction on_click) {
            ImGui::SetCursorPos(ImVec2(area_left + static_cast<float>(slot) * (size + spacing), top));
            ImGui::PushID(icon);
            if (ImGui::InvisibleButton("##header", {size, size})) action = on_click;
            ImGui::PopID();
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", tooltip);
            const auto origin = ImGui::GetItemRectMin();
            const auto icon_size = ImGui::CalcTextSize(icon);
            ImGui::SetCursorScreenPos(ImVec2(origin.x + (size - icon_size.x) * 0.5f, origin.y + (size - icon_size.y) * 0.5f));
            ImGui::TextOutlined(icon, 1.f, IM_COL32_BLACK);
        };

        if (show_cycle) {
            button(0, ICON_FA_CHEVRON_LEFT, "Previous instruction", HeaderAction::previous);
            button(1, ICON_FA_CHEVRON_RIGHT, "Next instruction", HeaderAction::next);
        }
        if (show_playbooks) button(2, ICON_FA_COG, "Open playbooks", HeaderAction::playbooks);
        ImGui::PopFont();
        return action;
    }

    void DrawHeaderTitle(const std::string& title, const float top, const float width)
    {
        ImGui::PushFont(FontLoader::GetFont(), settings.text_size * title_scale);
        const auto size = ImGui::GetFrameHeight();
        const auto window_pos = ImGui::GetWindowPos();
        const auto origin = ImVec2(window_pos.x + ImGui::GetStyle().WindowPadding.x, window_pos.y + top);
        ImGui::PushClipRect(origin, ImVec2(origin.x + width, origin.y + size), true);
        auto* draw_list = ImGui::GetWindowDrawList();
        draw_list->AddText(ImGui::GetFont(), ImGui::GetFontSize(), ImVec2(origin.x + 1.f, origin.y + 1.f), IM_COL32_BLACK, title.c_str());
        draw_list->AddText(ImGui::GetFont(), ImGui::GetFontSize(), origin, ImGui::GetColorU32(ImGuiCol_Text), title.c_str());
        ImGui::PopClipRect();
        ImGui::PopFont();
    }

    void DrawWrappedShadowedText(const std::string& text, const float line_height)
    {
        const auto font = ImGui::GetFont();
        const auto font_size = ImGui::GetFontSize();
        const auto wrap_width = ImGui::GetContentRegionAvail().x;
        const auto origin = ImGui::GetCursorScreenPos();
        const auto text_color = ImGui::GetColorU32(ImGuiCol_Text);
        auto* draw_list = ImGui::GetWindowDrawList();
        float y = 0.f;

        const auto emit = [&](const std::string& line) {
            const auto pos = ImVec2(origin.x, origin.y + y);
            draw_list->AddText(font, font_size, ImVec2(pos.x + 1.f, pos.y + 1.f), IM_COL32_BLACK, line.c_str());
            draw_list->AddText(font, font_size, pos, text_color, line.c_str());
            y += line_height;
        };

        std::string line;
        size_t start = 0;
        while (true) {
            const auto end = text.find_first_of(" \n", start);
            const auto word = text.substr(start, end == std::string::npos ? std::string::npos : end - start);
            const auto candidate = line.empty() ? word : line + " " + word;
            if (!line.empty() && ImGui::CalcTextSize(candidate.c_str()).x > wrap_width) {
                emit(line);
                line = word;
            }
            else {
                line = candidate;
            }
            if (end != std::string::npos && text[end] == '\n') {
                emit(line);
                line.clear();
            }
            if (end == std::string::npos) break;
            start = end + 1;
        }
        if (!line.empty()) emit(line);
        ImGui::Dummy(ImVec2(0.f, y));
    }
}

void PlaybookWidget::Draw(IDirect3DDevice9*)
{
    if (!visible) return;

    const auto* self = GW::Agents::GetControlledCharacter();
    if (!self) return;

    const auto applicable = PlaybooksWindow::Instance().GetApplicablePlaybooks();
    if (applicable.empty() && !settings.show_when_no_playbook) return;

    const auto valid = ValidCards(applicable, self->pos);
    const bool show_cycle = valid.size() > 1;
    const bool show_buttons = show_cycle || settings.show_playbooks_button;

    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0.f, 0.f, 0.f, 0.f));
    ImGui::PushStyleColor(ImGuiCol_Text, settings.text_color);
    ImGui::SetNextWindowSizeConstraints(ImVec2(min_width, 0.f), ImVec2(FLT_MAX, FLT_MAX));
    ImGui::SetNextWindowSize(ImVec2(min_width, 0.f), ImGuiCond_FirstUseEver);
    if (ImGui::Begin(Name(), nullptr, GetWinFlags())) {
        ImGui::PushFont(FontLoader::GetFont(), settings.text_size);
        const auto top = ImGui::GetCursorPosY();
        const auto padding = ImGui::GetStyle().WindowPadding.x;
        const auto spacing = ImGui::GetStyle().ItemSpacing;
        const auto size = HeaderItemSize();
        const auto title_width = ImGui::GetWindowWidth() - 2.f * padding - ButtonAreaWidth(size) - spacing.x;

        auto action = HeaderAction::none;
        if (show_buttons) action = DrawHeaderButtons(show_cycle, settings.show_playbooks_button, top);
        switch (action) {
            case HeaderAction::none:
                break;
            case HeaderAction::previous:
                CycleSelection(valid, false);
                break;
            case HeaderAction::next:
                CycleSelection(valid, true);
                break;
            case HeaderAction::playbooks:
                PlaybooksWindow::Instance().visible = true;
                break;
        }

        const bool has_instruction = !valid.empty();
        const std::optional<ActiveCard> active = has_instruction ? std::optional(valid[SelectedPosition(valid)]) : std::nullopt;
        if (active) DrawHeaderTitle(active->entry->playbook.cards[active->index].name, top, title_width);
        if (show_buttons || has_instruction) {
            ImGui::SetCursorPos(ImVec2(padding, top + size));
        }

        if (applicable.empty()) {
            ImGui::TextShadowed("No playbook for this map or build");
        }
        else if (!has_instruction) {
            ImGui::TextShadowed("No playbook entry");
        }
        else {
            const auto& card = active->entry->playbook.cards[active->index];
            ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(spacing.x, 0.f));
            ImGui::PushFont(FontLoader::GetFont(), settings.text_size * description_font_scale);
            for (const auto& line : card.lines) {
                DrawWrappedShadowedText(line, ImGui::GetFontSize() * description_line_scale);
            }
            ImGui::PopFont();
            if (settings.show_distance) {
                char distance[32];
                snprintf(distance, sizeof(distance), "%.0f away", std::sqrt(active->square_distance));
                ImGui::TextShadowed(distance);
            }
            ImGui::PopStyleVar();
        }
        ImGui::PopFont();
    }
    ImGui::End();
    ImGui::PopStyleColor(2);
}

void PlaybookWidget::DrawSettingsInternal()
{
    ImGui::Checkbox("Show widget even if no playbook is enabled", &settings.show_when_no_playbook);
    ImGui::DragFloat("Text size", &settings.text_size, 1.f, FontLoader::text_size_min, FontLoader::text_size_max, "%.f");
    Colors::DrawSettingHueWheel("Text color", &settings.text_color.value);
    ImGui::Checkbox("Show distance", &settings.show_distance);
    ImGui::Checkbox("Show playbooks button", &settings.show_playbooks_button);
}

void PlaybookWidget::Initialize()
{
    ToolboxWidget::Initialize();
    SettingsRegistry::Register(this, settings);
}

void PlaybookWidget::LoadSettings(SettingsDoc& doc, ToolboxIni* legacy)
{
    ToolboxWidget::LoadSettings(doc, legacy);
    doc.GetStruct(Name(), settings);
}

void PlaybookWidget::SaveSettings(SettingsDoc& doc)
{
    ToolboxWidget::SaveSettings(doc);
    doc.SetStruct(Name(), settings);
}
