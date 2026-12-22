#include "stdafx.h"

#include <GWCA/Constants/Constants.h>
#include <GWCA/Context/WorldContext.h>
#include <GWCA/GameEntities/Title.h>
#include <GWCA/GameEntities/Frame.h>
#include <GWCA/Managers/MapMgr.h>
#include <GWCA/Managers/PlayerMgr.h>
#include <GWCA/Managers/GameThreadMgr.h>
#include <GWCA/Managers/UIMgr.h>

#include <Widgets/TitleTrackerWidget.h>

#include "Utils/GuiUtils.h"
#include <Color.h>
#include <Defines.h>
#include <Utils/ToolboxUtils.h>
#include <Constants/EncStrings.h>

namespace {

    TitleTrackerWidget::Settings settings;
    bool pending_title_sort_order = false;
    bool terminating = false;
    Color widget_background_color = IM_COL32(0,0,0,0);
    Color progress_bar_border_color = IM_COL32(80, 80, 80, 255);

    std::vector<GW::Constants::TitleID> title_for_bounty;

    struct TitleProgress {
        GW::Constants::TitleID title_id;
        GuiUtils::EncString title_label;
        GuiUtils::EncString tier_label;
        GuiUtils::EncString next_tier_label;
        std::unique_ptr<GuiUtils::EncString> overlay_label; // Because this can change quickly, we may need to recycle it faster than the frame rate can handle
        float percent = 0.f;
        float secondary_percent = 0.f;
        uint32_t current_rank = 0;
        std::unique_ptr<GuiUtils::EncString> secondary_label;
        bool show = false;
        TitleProgress(GW::Constants::TitleID _title_id) : title_id(_title_id) {
            overlay_label = std::make_unique<GuiUtils::EncString>();
            secondary_label = std::make_unique<GuiUtils::EncString>();
            RefreshLabels();
        };
        ~TitleProgress() = default;
        void RefreshProgress();
        void RefreshLabels();
        bool IsValid() { return overlay_label && !overlay_label->encoded().empty();}
    };

    std::vector<TitleProgress*> title_progress_by_id;
    std::vector<TitleProgress*> title_progress_by_title;
    // The render thread fills, draws and frees these lists while game thread tasks and UI messages sort them.
    std::recursive_mutex titles_mutex;

    const uint32_t GetTitleMax(GW::Constants::TitleID title_id)
    {
        using namespace GW::Constants;
        switch (title_id) {
            case TitleID::Drunkard:
            case TitleID::Party:
            case TitleID::Sweets:
            case TitleID::Champion:
            case TitleID::TreasureHunter:
            case TitleID::Wisdom:
                return 10000;
            case TitleID::Survivor:
                return 1337500;
            case TitleID::KoaBD:
                return 30;
            case TitleID::Lightbringer:
            case TitleID::Sunspear:
                return 50000;
            case TitleID::Asuran:
            case TitleID::Deldrimor:
            case TitleID::Vanguard:
            case TitleID::Norn:
                return 160000;
            case TitleID::MasterOfTheNorth:
                return 1000;
            case TitleID::Codex:
            case TitleID::Gladiator:
                return 200000;
            case TitleID::Gamer:
                return 135000;
            case TitleID::Zaishen:
            case TitleID::Hero:
                return 100000;
            case TitleID::Lucky:
                return 2500000;
            case TitleID::Unlucky:
                return 500000;
            case TitleID::Kurzick:
            case TitleID::Luxon:
                return 10000000;
        }
        return 0; // Fall back to points_needed_next_rank if 0
    }
    float GetTitleProgressRatio(GW::Constants::TitleID title_id, GW::Title* title, bool current_tier = false)
    {
        if (!title) return 0.f;
        if (title->is_percentage_based()) {
            uint32_t capped_points = std::min(title->current_points, 1000u);
            return (float)capped_points / 1000.0f;
        }
        if (title->points_needed_next_rank == 0xFFFFFFFF) {
            return 1.f;
        }
        if (title->current_points == 0) {
            return 0.f;
        }
        uint32_t title_max_points_needed = GetTitleMax(title_id);
        if (!title_max_points_needed || current_tier) {
            title_max_points_needed = title->points_needed_next_rank;
        }
        const auto result = (float)title->current_points / (float)title_max_points_needed;
        return result < 1.f ? result : 1.f;
    }
    
    bool CompareTitleProgress(const TitleProgress* t1, const TitleProgress* t2)
    {
        const auto title_1 = GW::PlayerMgr::GetTitleTrack(t1->title_id);
        const auto title_2 = GW::PlayerMgr::GetTitleTrack(t2->title_id);

        if (!title_1 || !title_2) {
            if (title_1 != title_2) return title_1 != nullptr;
            return t1->title_id < t2->title_id;
        }

        bool unavailable_1 = (title_1->points_needed_next_rank == 0xFFFFFFFF);
        bool unavailable_2 = (title_2->points_needed_next_rank == 0xFFFFFFFF);

        if (unavailable_1 != unavailable_2) {
            return !unavailable_1; // available titles come first
        }

        float ratio_1 = GetTitleProgressRatio(t1->title_id, title_1, settings.show_overall_title_progress);
        float ratio_2 = GetTitleProgressRatio(t2->title_id, title_2, settings.show_overall_title_progress);

        if (ratio_1 != ratio_2) return ratio_1 > ratio_2; // higher progress comes first
            return t1->title_id < t2->title_id;               // stable tiebreaker
    }
    int TitleSortHandler(uint32_t frame_id_1, uint32_t frame_id_2)
    {
        auto GetTitleInfo = [](uint32_t frame_id, GW::Constants::TitleID* title_id_out) -> GW::Title* {
            const auto frame = GW::UI::GetFrameById(frame_id);
            if (!frame) return nullptr;
            const auto title_id = frame->child_offset_id;
            const auto w = GW::GetWorldContext();
            if (!w) return nullptr;
            if (w->titles.size() <= title_id) return nullptr;
            if (title_id_out) *title_id_out = (GW::Constants::TitleID)title_id;
            return &w->titles[title_id];
        };

        auto title_id_1 = (GW::Constants::TitleID)0;
        auto title_id_2 = (GW::Constants::TitleID)0;
        const auto title_1 = GetTitleInfo(frame_id_1, &title_id_1);
        const auto title_2 = GetTitleInfo(frame_id_2, &title_id_2);

        if (!title_1 || !title_2) return 0;

        // Update progress bars as a side effect
        auto update_progress = [](uint32_t frame_id, float ratio) {
            const auto progress = (GW::ProgressBar*)GW::UI::GetChildFrame(GW::UI::GetFrameById(frame_id), 2);
            if (progress) {
                progress->SetMax(1000);
                progress->SetValue(static_cast<uint32_t>(std::floor(ratio * 1000.0f)));
            }
        };
        update_progress(frame_id_1, GetTitleProgressRatio(title_id_1, title_1, settings.show_overall_title_progress));
        update_progress(frame_id_2, GetTitleProgressRatio(title_id_2, title_2, settings.show_overall_title_progress));

        TitleProgress p1(title_id_1), p2(title_id_2);
        return CompareTitleProgress(&p1, &p2) ? 1 : 0;
    }
    GW::SortHandler_pt OriginalSortHandler = 0;
    bool OverrideTitleSortOrder(bool _override = true)
    {
        const auto frame = (GW::ScrollableFrame*)GW::UI::GetChildFrame(GW::UI::GetFrameByLabel(L"Attributes"), 5, 2, 0);
        if (!frame) return false;
        if (!OriginalSortHandler) {
            OriginalSortHandler = frame->GetSortHandler();
        }
        if (_override) frame->SetSortHandler(0);
        return frame->SetSortHandler(_override ? TitleSortHandler : OriginalSortHandler);
    }

    void RefreshTitleProgress()
    {
        const std::lock_guard lock(titles_mutex);
        if (terminating) return;
        OverrideTitleSortOrder(settings.override_title_sort_order);
        for (auto& t : title_progress_by_id) {
            t->RefreshLabels();
            t->RefreshProgress();
        }
        std::ranges::sort(title_progress_by_id, CompareTitleProgress);
        // Reading a label can finish other labels' decodes on this thread, so sort on names read once up front.
        std::vector<std::pair<std::string, TitleProgress*>> by_name;
        by_name.reserve(title_progress_by_title.size());
        for (const auto t : title_progress_by_title) by_name.emplace_back(t->title_label.string(), t);
        std::ranges::sort(by_name);
        for (size_t i = 0; i < by_name.size(); ++i) title_progress_by_title[i] = by_name[i].second;
        title_for_bounty = settings.automatically_show_title_progress_for_current_map ? GW::Map::GetTitlesForMap(GW::Map::GetMapID()) : std::vector<GW::Constants::TitleID>();
    }

    void TitleProgress::RefreshProgress()
    {
        percent = GetTitleProgressRatio(title_id, GW::PlayerMgr::GetTitleTrack(title_id), settings.show_overall_title_progress);
        std::wstring str_placeholder;
        uint32_t faction_gained = 0;
        uint32_t faction_max = 0;
        const wchar_t* faction_name = nullptr;
        const auto w = GW::GetWorldContext();
        switch (title_id) {
            case GW::Constants::TitleID::Kurzick: {
                faction_gained = w->current_kurzick;
                faction_max = w->max_kurzick;
                faction_name = GW::EncStrings::Faction::Kurzick;
            } break;
            case GW::Constants::TitleID::Luxon: {
                faction_gained = w->current_luxon;
                faction_max = w->max_luxon;
                faction_name = GW::EncStrings::Faction::Luxon;
            } break;
        }
        if (faction_name) {
            secondary_percent = (float)faction_gained / (float)faction_max;
            wchar_t current_points_buf[3];
            GW::UI::UInt32ToEncStr(faction_gained, current_points_buf, _countof(current_points_buf));
            wchar_t points_needed_buf[3];
            GW::UI::UInt32ToEncStr(faction_max, points_needed_buf, _countof(points_needed_buf));
            str_placeholder = std::format(L"{}\x2\x108\x107: \x1\x2\x8101\x29C\x101{}\x102{}", faction_name, current_points_buf, points_needed_buf);
            secondary_label = std::make_unique<GuiUtils::EncString>(str_placeholder.c_str(), false);
        }

        const auto title_info = GW::PlayerMgr::GetTitleTrack(title_id);
        if (!title_info) {
            overlay_label = std::make_unique<GuiUtils::EncString>(L"\x101", false);
        }
        if (title_info && title_info->points_desc && *title_info->points_desc) {

            if (title_info->has_tiers()) {
                // N/N
                const auto points_needed = title_info->points_needed_next_rank == -1 ? title_info->points_needed_current_rank : title_info->points_needed_next_rank;
                wchar_t current_points_buf[3];
                GW::UI::UInt32ToEncStr(title_info->current_points, current_points_buf, _countof(current_points_buf));
                wchar_t points_needed_buf[3];
                GW::UI::UInt32ToEncStr(points_needed, points_needed_buf, _countof(points_needed_buf));
                str_placeholder = std::format(L"{}\x10a\x8101\x29C\x101{}\x102{}\x1", title_info->points_desc, current_points_buf, points_needed_buf);
            }
            else if (title_info->is_percentage_based()) {
                const auto rounded_percent = std::round(percent * 1000) / 10; // Round to 1dp
                const auto integer_part = (uint32_t)rounded_percent;
                const auto fractional_part = (uint32_t)std::round((rounded_percent - integer_part) * 10);

                wchar_t percent_buf[3];
                GW::UI::UInt32ToEncStr(integer_part, percent_buf, _countof(percent_buf));
                wchar_t decimal_buf[3];
                GW::UI::UInt32ToEncStr(fractional_part, decimal_buf, _countof(decimal_buf));

                str_placeholder = std::format(L"{}\x10a\x8101\x379\x101{}\x102{}\x1", title_info->points_desc, percent_buf, decimal_buf);
            }
            else {
                wchar_t current_points_buf[3];
                GW::UI::UInt32ToEncStr(title_info->current_points, current_points_buf, _countof(current_points_buf));
                str_placeholder = std::format(L"{}\x10a\x104\x101{}\x1", title_info->points_desc, current_points_buf);
            }
            if (!str_placeholder.empty()) {
                overlay_label = std::make_unique<GuiUtils::EncString>(str_placeholder.c_str(), false);
            }
        }

    }
    void TitleProgress::RefreshLabels()
    {
        const auto w = GW::GetWorldContext();
        if (!w) return;
        const auto title_data = GW::PlayerMgr::GetTitleData(title_id);
        if (title_data) {
            title_label.reset(title_data->name_id);

        }
        const auto title_info = GW::PlayerMgr::GetTitleTrack(title_id);
        if (!(title_info && w->title_tiers.size() > title_info->current_title_tier_index)) {
            return;
        }
        const auto& current_tier = w->title_tiers[title_info->current_title_tier_index];
        tier_label.reset(current_tier.tier_name_enc);
        current_rank = current_tier.tier_number;
        if (title_info->points_needed_next_rank != 0xFFFFFFFF &&
            w->title_tiers.size() > title_info->next_title_tier_index) {
            next_tier_label.reset(w->title_tiers[title_info->next_title_tier_index].tier_name_enc);
        } else {
            next_tier_label.reset(nullptr);
        }
    }


    GW::HookEntry OnPostUIMessage_HookEntry;

    void OnPostUIMessage(GW::HookStatus* status, GW::UI::UIMessage message_id, void* wparam, void*)
    {
        if (status->blocked) return;
        switch (message_id) {
            case GW::UI::UIMessage::kExperienceGained: {
                const auto faction_id = (uint32_t)wparam;
                if (faction_id == 1 || faction_id == 3) RefreshTitleProgress();
            } break;
            case GW::UI::UIMessage::kTitleProgressUpdated: {
                RefreshTitleProgress();
            } break;
            case GW::UI::UIMessage::kUIPositionChanged: {
                OverrideTitleSortOrder(settings.override_title_sort_order);
            } break;
        }
    }


}

float TitleTrackerWidget::GetTitleProgressRatio(GW::Constants::TitleID title_id, GW::Title* title, bool current_tier)
{
    return ::GetTitleProgressRatio(title_id, title, current_tier);
}

void TitleTrackerWidget::Initialize()
{
    ToolboxWidget::Initialize();
    SettingsRegistry::Register(this, settings);
    pending_title_sort_order = true;
    GW::GameThread::Enqueue([] {
        OverrideTitleSortOrder(settings.override_title_sort_order);
        pending_title_sort_order = false;
    });
    static constexpr GW::UI::UIMessage ui_messages[] = {GW::UI::UIMessage::kTitleProgressUpdated, GW::UI::UIMessage::kExperienceGained, GW::UI::UIMessage::kUIPositionChanged};
    for (const auto& msg : ui_messages) {
        RegisterUIMessageCallback(&OnPostUIMessage_HookEntry, msg, OnPostUIMessage, 0x8000);
    }
    const std::lock_guard lock(titles_mutex);
    terminating = false;
    for (size_t i = 0; i != (size_t)GW::Constants::TitleID::Codex; i++) {
        const auto title_id = static_cast<GW::Constants::TitleID>(i);
        if (GW::PlayerMgr::IsDeprecatedTitle(title_id)) continue;
        title_progress_by_id.push_back(new TitleProgress(title_id));
        title_progress_by_title.push_back(title_progress_by_id.back());
    }
    GW::GameThread::Enqueue(RefreshTitleProgress, true);
}
void TitleTrackerWidget::SignalTerminate()
{
    ToolboxWidget::SignalTerminate();

    GW::UI::RemoveUIMessageCallback(&OnPostUIMessage_HookEntry);
    terminating = true;
    pending_title_sort_order = true;
    GW::GameThread::Enqueue([]() {
        const std::lock_guard lock(titles_mutex);
        for (auto t : title_progress_by_id) {
            delete t;
        }
        title_progress_by_id.clear();
        title_progress_by_title.clear();
        OverrideTitleSortOrder(false);
        pending_title_sort_order = false;
    });
}
bool TitleTrackerWidget::CanTerminate()
{
    return !pending_title_sort_order;
}

void TitleTrackerWidget::Draw(IDirect3DDevice9*)
{
    if (!visible) {
        return;
    }
    static float calculated_widget_height = 0.0f;
    ImGui::PushStyleColor(ImGuiCol_WindowBg, widget_background_color);
    ImGui::SetNextWindowSize(ImVec2(300.f, 0.0f), ImGuiCond_FirstUseEver);
    if (ImGui::Begin(Name(), nullptr, GetWinFlags(0, true))) {
        settings.progress_bar_height = std::max(settings.progress_bar_height, ImGui::GetTextLineHeight());
        const float available_width = std::max(ImGui::GetContentRegionAvail().x,280.f);
        ImVec2 bar_size(available_width, settings.progress_bar_height);
        const auto draw_list = ImGui::GetWindowDrawList();

        const ImVec4 base_color = ImGui::ColorConvertU32ToFloat4(settings.progress_bar_foreground_color);
        const float lighten_factor = 1.5f; // Adjust to control how much lighter
        ImVec4 light_color(std::min(base_color.x * lighten_factor, 1.0f), std::min(base_color.y * lighten_factor, 1.0f), std::min(base_color.z * lighten_factor, 1.0f), base_color.w);

        ImU32 color_start = settings.progress_bar_foreground_color;
        ImU32 color_end = ImGui::ColorConvertFloat4ToU32(light_color);

        const std::lock_guard lock(titles_mutex);
        for (const auto p : title_progress_by_id) {
            if (p->percent == 1.f && settings.hide_completed_titles) continue;
            if (!p->show && std::ranges::find(title_for_bounty.begin(), title_for_bounty.end(), p->title_id) == title_for_bounty.end()) {
                continue;
            }
            if (p->overlay_label->encoded().empty()) continue;
            const auto& title_text = p->title_label.string();
            auto sub_title_text = p->tier_label.string();
            if (p->current_rank > 0)
                sub_title_text += std::format(" ({})", p->current_rank);
            const auto& overlay_text = p->overlay_label->string();

            // Draw title label (left aligned) and sub-title label (right aligned) on same line
            
            ImVec2 label_pos = ImGui::GetCursorPos();
            if (Colors::IsVisible(settings.title_label_color)) {
                ImGui::PushStyleColor(ImGuiCol_Text, settings.title_label_color);
                ImGui::TextShadowed(title_text.c_str());
                ImGui::PopStyleColor();
            }

            if (Colors::IsVisible(settings.tier_label_color)) {
                const auto sub_title_size = ImGui::CalcTextSize(sub_title_text.c_str());
                ImGui::SetCursorPos({available_width - sub_title_size.x, label_pos.y});
                ImGui::PushStyleColor(ImGuiCol_Text, settings.tier_label_color);
                ImGui::TextShadowed(sub_title_text.c_str());
                ImGui::PopStyleColor();
            }

            ImVec2 bar_pos = ImGui::GetCursorScreenPos();
            ImVec2 bar_pos_max = ImVec2(bar_pos.x + bar_size.x, bar_pos.y + bar_size.y);
            draw_list->AddRectFilled(bar_pos, bar_pos_max, settings.progress_bar_background_color);

            float fill_width = bar_size.x * p->percent;
            draw_list->AddRectFilledMultiColor(bar_pos, ImVec2(bar_pos.x + fill_width, bar_pos.y + bar_size.y), color_start, color_end, color_end, color_start);

            // Secondary progress bar (faction progress)
            if (p->secondary_percent > 0.f) {
                const float secondary_height = bar_size.y / 6.0f;
                ImVec2 secondary_bar_pos(bar_pos.x, bar_pos_max.y - secondary_height);
                float secondary_fill_width = bar_size.x * p->secondary_percent;

                ImU32 secondary_color;
                if (p->secondary_percent >= 1.0f) {
                    secondary_color = IM_COL32(255, 0, 0, 150); // Red when full
                }
                else if (p->secondary_percent >= 0.7f) {
                    secondary_color = IM_COL32(255, 255, 0, 150); // Yellow at 70%+
                }
                else {
                    secondary_color = IM_COL32(0, 255, 0, 150); // Green below 70%
                }

                draw_list->AddRectFilled(secondary_bar_pos, ImVec2(secondary_bar_pos.x + secondary_fill_width, secondary_bar_pos.y + secondary_height), secondary_color);
            }

            draw_list->AddRect(bar_pos, bar_pos_max, progress_bar_border_color);

            if (Colors::IsVisible(settings.progress_overlay_label_color)) {
                ImVec2 overlay_size = ImGui::CalcTextSize(overlay_text.c_str());
                ImVec2 overlay_pos(bar_pos.x + (bar_size.x - overlay_size.x) * 0.5f, bar_pos.y + (bar_size.y - overlay_size.y) * 0.5f);

                draw_list->AddText(overlay_pos, IM_COL32_BLACK, overlay_text.c_str());
                draw_list->AddText({overlay_pos.x + 1.f, overlay_pos.y + 1.f}, settings.progress_overlay_label_color, overlay_text.c_str());
            }
            if (ImGui::IsMouseHoveringRect(bar_pos, bar_pos_max)) {
                auto label = std::format("{}\n{}\n{}", p->title_label.string(), sub_title_text, p->overlay_label->string());
                if (!p->next_tier_label.encoded().empty()) {
                    const auto title_info = GW::PlayerMgr::GetTitleTrack(p->title_id);
                    if (title_info && title_info->points_needed_next_rank != 0xFFFFFFFF) {
                        label += std::format("\nNext: {} at {}", p->next_tier_label.string(), title_info->points_needed_next_rank);
                    }
                }
                if (!p->secondary_label->encoded().empty()) {
                    label += "\n\n";
                    label += p->secondary_label->string();
                }
                ImGui::SetTooltip("%s", label.c_str());
            }

            // Move cursor past the progress bar
            ImGui::Dummy(bar_size);
            ImGui::Spacing();
        }
    }
    ImGui::End();
    ImGui::PopStyleColor();
}

void TitleTrackerWidget::DrawSettingsInternal()
{
    if (ImGui::Checkbox("Override title sort order in Hero Panel", &settings.override_title_sort_order)) RefreshTitleProgress();
    if (ImGui::Checkbox("Show progress by overall title, or by current tier", &settings.show_overall_title_progress)) RefreshTitleProgress();
    ImGui::Separator();
    ImGui::TextUnformatted("Widget settings");
    ImGui::Checkbox("Hide completed titles", &settings.hide_completed_titles);
    if (ImGui::Checkbox("Automatically show title progress for current map", &settings.automatically_show_title_progress_for_current_map)) {
        RefreshTitleProgress();
    }
    ImGui::ShowHelp("e.g. when in an Asuran area, display title progress for the Asuran title track");
    ImGui::InputFloat("Progress bar height", &settings.progress_bar_height, 1.f, 4.f, "%.f");
    ImGui::Text("Show/Hide Titles:");
    ImGui::Indent();
    ImGui::StartSpacedElements(240.f);
    std::unique_lock titles_lock(titles_mutex);
    for (auto p : title_progress_by_title) {
        if (!p->IsValid()) continue;
        const auto& str = p->title_label.string();
        if (str.empty()) continue;
        ImGui::NextSpacedElement();
        ImGui::Checkbox(str.c_str(), &p->show);
    }
    titles_lock.unlock();
    ImGui::Unindent();

    ImGui::TextUnformatted("Widget colors");
    ImGui::StartSpacedElements(240.f);
    ImGui::Indent();
    ImGui::NextSpacedElement();
    Colors::DrawSettingHueWheel("Widget background color", &settings.progress_bar_background_color.value, ImGuiColorEditFlags_NoInputs);
    ImGui::NextSpacedElement();
    Colors::DrawSettingHueWheel("Title label color", &settings.title_label_color.value, ImGuiColorEditFlags_NoInputs);
    ImGui::NextSpacedElement();
    Colors::DrawSettingHueWheel("Tier label color", &settings.tier_label_color.value, ImGuiColorEditFlags_NoInputs);
    ImGui::NextSpacedElement();
    Colors::DrawSettingHueWheel("Progress bar background color", &settings.progress_bar_background_color.value, ImGuiColorEditFlags_NoInputs);
    ImGui::NextSpacedElement();
    Colors::DrawSettingHueWheel("Progress bar foreground color", &settings.progress_bar_foreground_color.value, ImGuiColorEditFlags_NoInputs);
    ImGui::NextSpacedElement();
    Colors::DrawSettingHueWheel("Progress bar overlay text color", &settings.progress_overlay_label_color.value, ImGuiColorEditFlags_NoInputs);
    ImGui::Unindent();
}

void TitleTrackerWidget::SaveSettings(SettingsDoc& doc)
{
    std::vector<uint32_t> show_title_progress_widgets;
    const std::lock_guard lock(titles_mutex);
    for (auto p : title_progress_by_id) {
        if (p->show) {
            show_title_progress_widgets.push_back(std::to_underlying(p->title_id));
        }
    }
    GuiUtils::ArrayToIni(show_title_progress_widgets.data(), show_title_progress_widgets.size(), &settings.show_title_progress_widgets_str);
    ToolboxWidget::SaveSettings(doc);
    doc.SetStruct(Name(), settings);
}

void TitleTrackerWidget::LoadSettings(SettingsDoc& doc, ToolboxIni* legacy)
{
    ToolboxWidget::LoadSettings(doc, legacy);
    doc.GetStruct(Name(), settings);
    std::vector<uint32_t> show_title_progress_widgets;
    GuiUtils::IniToArray(settings.show_title_progress_widgets_str, show_title_progress_widgets);
    const std::lock_guard lock(titles_mutex);
    for (auto p : title_progress_by_id) {
        p->show = std::ranges::find(show_title_progress_widgets, std::to_underlying(p->title_id)) != show_title_progress_widgets.end();
    }
}
