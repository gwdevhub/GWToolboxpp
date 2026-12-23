#include "Color.h"
#include "stdafx.h"

#include <ImGuiAddons.h>
#include <string>
#include <cfloat>
#include <Keys.h>
#include <GWCA/Constants/Maps.h>
#include <GWCA/GameEntities/Map.h>
#include <GWCA/Managers/MapMgr.h>
#include <Modules/Resources.h>
#include <Utils/EncString.h>
#include <Utils/ToolboxUtils.h>

namespace {
    ImGuiID armed_reset = 0;

    template <typename Slider, typename Reset>
    bool SliderWithResetButton(const char* label, const bool at_default, const char* default_text, const ImGuiSliderFlags flags, Slider slider, Reset reset)
    {
        ImGui::PushID(label);
        const auto& style = ImGui::GetStyle();
        const auto button_width = ImGui::GetFrameHeight();
        ImGui::SetNextItemWidth(std::max(1.f, ImGui::CalcItemWidth() - button_width - style.ItemInnerSpacing.x));
        auto changed = slider("##value");
        ImGui::SameLine(0.f, style.ItemInnerSpacing.x);
        const auto button_id = ImGui::GetID("##reset");
        const auto armed = armed_reset == button_id && !at_default;
        ImGui::BeginDisabled(at_default);
        if (ImGui::Button(armed ? ICON_FA_EXCLAMATION "##reset" : ICON_FA_UNDO "##reset", {button_width, 0.f})) {
            if (armed || (flags & ImGuiSliderFlags_NoResetConfirm)) {
                reset();
                changed = true;
                armed_reset = 0;
            }
            else {
                armed_reset = button_id;
            }
        }
        ImGui::EndDisabled();
        const auto hovered = ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled);
        if (armed_reset == button_id && !hovered) armed_reset = 0;
        if (hovered) ImGui::SetTooltip(armed_reset == button_id ? "Click again to confirm reset to %s" : "Reset to %s", default_text);
        if (const auto label_end = ImGui::FindRenderedTextEnd(label); label_end != label) {
            ImGui::SameLine(0.f, style.ItemInnerSpacing.x);
            ImGui::TextUnformatted(label, label_end);
        }
        ImGui::PopID();
        return changed;
    }

    std::string MapPickerLabel(const uint32_t map_id)
    {
        const auto id = static_cast<GW::Constants::MapID>(map_id);
        const auto* area = map_id && map_id < static_cast<uint32_t>(GW::Constants::MapID::Count) ? GW::Map::GetMapInfo(id) : nullptr;
        const auto name = area && area->name_id ? Resources::GetMapName(id)->string() : std::string();
        return name.empty() ? std::format("Map {}", map_id) : std::format("{} ({})", name, map_id);
    }

    bool DrawMapPicker(const char* label, std::vector<uint32_t>& selected, const bool multi_select, const ImGui::MapPickerOptions& options)
    {
        std::string preview;
        if (selected.empty() || (!multi_select && selected.front() == 0))
            preview = multi_select ? options.any_label ? options.any_label : "None" : options.preview_label ? options.preview_label : options.none_label ? options.none_label : "Select map...";
        else
            preview = selected.size() == 1 ? MapPickerLabel(selected.front()) : std::format("{} maps selected", selected.size());
        ImGui::SetNextWindowSizeConstraints(ImVec2(300.f * ImGui::FontScale(), 0), ImVec2(FLT_MAX, FLT_MAX));
        if (!ImGui::BeginCombo(label, preview.c_str(), ImGuiComboFlags_HeightLarge))
            return false;

        static ImGuiTextFilter search;
        const auto appearing = ImGui::IsWindowAppearing();
        if (appearing) {
            search.Clear();
            ImGui::SetKeyboardFocusHere();
        }
        ImGui::SetNextItemWidth(-1.f);
        const auto search_changed = ImGui::InputTextWithHint("##search", "Search name or ID", search.InputBuf, IM_ARRAYSIZE(search.InputBuf));
        search.Build();
        ImGui::Separator();

        auto changed = false;
        if (multi_select && ImGui::Button("Clear selection") && !selected.empty()) {
            selected.clear();
            changed = true;
        }

        std::vector<std::pair<uint32_t, std::string>> maps;
        for (auto i = 1u; i < static_cast<uint32_t>(GW::Constants::MapID::Count); ++i) {
            const auto map_id = static_cast<GW::Constants::MapID>(i);
            const auto* area = GW::Map::GetMapInfo(map_id);
            if (!options.include_unavailable_maps && (!area || !area->name_id || GW::Map::IsExcludedMapInfo(area)
                || area->type == GW::RegionType::Unknown || area->type == GW::RegionType::DevRegion))
                continue;
            if (options.filter && !options.filter(map_id))
                continue;
            maps.emplace_back(i, MapPickerLabel(i));
        }
        if (multi_select) {
            for (const auto map_id : selected) {
                if (std::ranges::none_of(maps, [map_id](const auto& map) { return map.first == map_id; }))
                    maps.emplace_back(map_id, std::format("{} (unavailable)", MapPickerLabel(map_id)));
            }
        }
        std::ranges::sort(maps, [](const auto& lhs, const auto& rhs) {
            return lhs.second == rhs.second ? lhs.first < rhs.first : lhs.second < rhs.second;
        });

        if (ImGui::BeginChild("##maps", ImVec2(0, ImGui::GetTextLineHeightWithSpacing() * 12))) {
            if (appearing || search_changed)
                ImGui::SetScrollY(0);
            auto matches = 0;
            if (!multi_select && options.none_label) {
                const auto none_label = std::format("{} (0)", options.none_label);
                if (search.PassFilter(none_label.c_str())) {
                    ++matches;
                    if (ImGui::Selectable(none_label.c_str(), selected.empty() || selected.front() == 0, ImGuiSelectableFlags_NoAutoClosePopups)) {
                        changed = !selected.empty() && selected.front() != 0;
                        selected.assign(1, 0);
                        ImGui::CloseCurrentPopup();
                    }
                }
            }
            if (multi_select && options.any_label && search.PassFilter(options.any_label)) {
                ++matches;
                if (ImGui::Selectable(options.any_label, selected.empty(), ImGuiSelectableFlags_NoAutoClosePopups)) {
                    changed = !selected.empty();
                    selected.clear();
                }
            }
            for (const auto& [map_id, map_label] : maps) {
                if (!search.PassFilter(map_label.c_str()))
                    continue;
                ++matches;
                const auto is_selected = std::ranges::contains(selected, map_id);
                ImGui::PushID(static_cast<int>(map_id));
                if (ImGui::Selectable(map_label.c_str(), is_selected, ImGuiSelectableFlags_NoAutoClosePopups)) {
                    if (!multi_select) {
                        selected.assign(1, map_id);
                        ImGui::CloseCurrentPopup();
                    }
                    else if (is_selected)
                        std::erase(selected, map_id);
                    else
                        selected.push_back(map_id);
                    changed |= multi_select || !is_selected;
                }
                ImGui::PopID();
            }
            if (!matches)
                ImGui::TextDisabled("No matching maps");
        }
        ImGui::EndChild();
        ImGui::EndCombo();
        return changed;
    }

    void RenderTextRotated(ImDrawList* dl, ImVec2 center, ImU32 col, const char* text, float angle_rad)
    {
        if (!text || !*text)
            return;
        const ImVec2 sz = ImGui::CalcTextSize(text);
        const float cos_a = cosf(angle_rad);
        const float sin_a = sinf(angle_rad);
        const int vtx0 = dl->VtxBuffer.Size;
        dl->AddText({center.x - sz.x * 0.5f, center.y - sz.y * 0.5f}, col, text);
        // CW rotation: (dx, dy) -> (dx*cos + dy*sin, -dx*sin + dy*cos)
        for (int i = vtx0; i < dl->VtxBuffer.Size; i++) {
            ImDrawVert& v = dl->VtxBuffer[i];
            const float dx = v.pos.x - center.x;
            const float dy = v.pos.y - center.y;
            v.pos.x = center.x + dx * cos_a + dy * sin_a;
            v.pos.y = center.y - dx * sin_a + dy * cos_a;
        }
    }

    ImGui::ImGuiContextMenuCallback imguiaddons_context_menu_callback = nullptr;
    void* imguiaddons_context_menu_wparam = nullptr;
    const char* imguiaddons_context_menu_id = "###imguiaddons_context_menu";
    ImGui::ImGuiContextMenuCallback imguiaddons_context_menu_pending = nullptr;

    ImGui::ImGuiConfirmDialogCallback imguiaddons_confirm_dialog_callback = nullptr;
    void* imguiaddons_confirm_dialog_wparam = nullptr;
    const char* imguiaddons_confirm_dialog_id = "###imguiaddons_confirm_dialog";
    ImGui::ImGuiConfirmDialogCallback imguiaddons_confirm_dialog_pending = nullptr;
    std::string imguiaddons_confirm_dialog_message = "Are you sure?";

}

namespace ImGui {
    float element_spacing_width = 0.f;
    int element_spacing_cols = 1;
    int element_spacing_col_idx = 0;
    float* element_spacing_indent = nullptr;

    void AddImageScaled(ImDrawList* draw_list, ImTextureID user_texture_id, const ImVec2& p_min, const ImVec2& size, float max_width, float max_height, const ImVec2& uv_min, const ImVec2& uv_max, ImU32 col)
    {
        if ((col & IM_COL32_A_MASK) == 0) return;

        float scale_x = max_width / size.x;
        float scale_y = max_height / size.y;
        float scale = (scale_x < scale_y) ? scale_x : scale_y;

        // Don't upscale, only downscale
        if (scale > 1.0f) scale = 1.0f;

        ImVec2 scaled_size = ImVec2(size.x * scale, size.y * scale);
        ImVec2 p_max = ImVec2(p_min.x + scaled_size.x, p_min.y + scaled_size.y);

        ImTextureRef tex_ref(user_texture_id);
        const bool push_texture = tex_ref.GetTexID() != draw_list->_CmdHeader.TexRef.GetTexID();
        if (push_texture) draw_list->PushTexture(tex_ref);

        draw_list->PrimReserve(6, 4);
        draw_list->PrimRectUV(p_min, p_max, uv_min, uv_max, col);

        if (push_texture) draw_list->PopTexture();
    }

    bool InputText(const char* label, std::string& buf, size_t max_length, ImGuiInputTextFlags flags, ImGuiInputTextCallback callback, void* user_data)
    {
        buf.resize(max_length, '\0');
        const bool changed = InputText(label, buf.data(), max_length + 1, flags, callback, user_data);
        buf.resize(strnlen(buf.data(), max_length));
        return changed;
    }

    bool InputTextMultiline(const char* label, std::string& buf, size_t max_length, const ImVec2& size, ImGuiInputTextFlags flags, ImGuiInputTextCallback callback, void* user_data)
    {
        buf.resize(max_length, '\0');
        const bool changed = InputTextMultiline(label, buf.data(), max_length + 1, size, flags, callback, user_data);
        buf.resize(strnlen(buf.data(), max_length));
        return changed;
    }

    bool MultiSelectCombo(const char* label, uint32_t* selected, std::span<const char* const> items)
    {
        const auto count = std::min(items.size(), size_t{32});
        std::string preview;
        for (size_t i = 0; i < count; ++i) {
            if (!(*selected & (1u << i))) continue;
            if (!preview.empty()) preview += ", ";
            preview += items[i];
        }
        if (preview.empty()) preview = "None";

        bool changed = false;
        if (BeginCombo(label, preview.c_str())) {
            for (size_t i = 0; i < count; ++i) {
                const auto bit = 1u << i;
                if (Selectable(items[i], (*selected & bit) != 0, ImGuiSelectableFlags_NoAutoClosePopups)) {
                    *selected ^= bit;
                    changed = true;
                }
            }
            EndCombo();
        }
        return changed;
    }

    bool MapPicker(const char* label, uint32_t* selected, const MapPickerOptions& options)
    {
        std::vector<uint32_t> maps{*selected};
        if (!DrawMapPicker(label, maps, false, options))
            return false;
        *selected = maps.front();
        return true;
    }

    bool MapPicker(const char* label, GW::Constants::MapID* selected, const MapPickerOptions& options)
    {
        auto map_id = static_cast<uint32_t>(*selected);
        if (!MapPicker(label, &map_id, options))
            return false;
        *selected = static_cast<GW::Constants::MapID>(map_id);
        return true;
    }

    bool MapPicker(const char* label, int* selected, const MapPickerOptions& options)
    {
        auto map_id = static_cast<uint32_t>(*selected);
        if (!MapPicker(label, &map_id, options))
            return false;
        *selected = static_cast<int>(map_id);
        return true;
    }

    bool MapPicker(const char* label, std::vector<uint32_t>* selected, const MapPickerOptions& options)
    {
        return DrawMapPicker(label, *selected, true, options);
    }

    void SetTooltip(std::function<void()> tooltip_callback)
    {
        if (!BeginTooltipEx(ImGuiTooltipFlags_OverridePrevious, ImGuiWindowFlags_None))
            return;
        tooltip_callback();
        EndTooltip();
    }

    float GetIndent()
    {
        ImGuiContext& g = *GImGui;
        return g.CurrentWindow->DC.Indent.x;
    }


    void PushFont(ImFont* font, ImDrawList* draw_list, float font_size) {
        ImGui::PushFont(font, font_size);
        if (draw_list && draw_list != ImGui::GetWindowDrawList()) {
            draw_list->PushTexture(GImGui->Font->OwnerAtlas->TexRef);
        }
    }
    void PopFont(ImDrawList* draw_list) {
        if (draw_list && draw_list != ImGui::GetWindowDrawList()) {
            draw_list->PopTexture();
        }
        ImGui::PopFont();
    }

    const float& FontScale()
    {
        return GetStyle().FontScaleMain;
    }

    void StartSpacedElements(const float width, const bool include_font_scaling)
    {
        element_spacing_width = width;
        if (include_font_scaling) {
            element_spacing_width *= FontScale();
        }
        element_spacing_cols = static_cast<int>(std::floor(GetContentRegionAvail().x / element_spacing_width));
        element_spacing_col_idx = 0;
        element_spacing_indent = &GetCurrentWindow()->DC.Indent.x;
    }

    void NextSpacedElement()
    {
        if (element_spacing_col_idx) {
            if (element_spacing_col_idx < element_spacing_cols) {
                SameLine(element_spacing_width * element_spacing_col_idx + *element_spacing_indent);
            }
            else {
                element_spacing_col_idx = 0;
            }
        }
        element_spacing_col_idx++;
    }

    void SetContextMenu(ImGuiContextMenuCallback callback, void* wparam) {
        imguiaddons_context_menu_pending = callback;
        imguiaddons_context_menu_wparam = wparam;

    }

    bool ShowingContextMenu()
    {
        return imguiaddons_context_menu_callback != nullptr;
    }

    void DrawContextMenu() {
        if (imguiaddons_context_menu_pending) {
            if (!ImGui::IsPopupOpen(imguiaddons_context_menu_id)) {
                imguiaddons_context_menu_callback = imguiaddons_context_menu_pending;
                ImGui::OpenPopup(imguiaddons_context_menu_id);
                imguiaddons_context_menu_pending = nullptr;
                return;
            }
            imguiaddons_context_menu_pending = nullptr;
        }
        if (!ImGui::BeginPopup(imguiaddons_context_menu_id)) {
            imguiaddons_context_menu_callback = nullptr;
            return;
        }
        if (!(imguiaddons_context_menu_callback && imguiaddons_context_menu_callback(imguiaddons_context_menu_wparam))) {
            imguiaddons_context_menu_callback = nullptr;
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }

    bool InputTextSecret(const char* label, char* buf, size_t buf_size, bool* show_password, const char* hint)
    {
        bool value_changed = false;

        ImGuiInputTextFlags flags = (show_password  && *show_password) ? ImGuiInputTextFlags_None : ImGuiInputTextFlags_Password;


        if (hint) {
            value_changed = ImGui::InputTextWithHint(label, hint, buf, buf_size, flags);
        }
        else {
            value_changed = ImGui::InputText(label, buf, buf_size, flags);
        }
        if (show_password) {
            ImGui::SameLine(0, 0);
            if (ImGui::Button((*show_password) ? ICON_FA_EYE_SLASH : ICON_FA_EYE)) {
                *show_password = !(*show_password);
            }
        }
        return value_changed;
    }


    bool SliderFloatWithDefault(const char* label, float* v, const float v_min, const float v_max, const float default_value, const char* format, const ImGuiSliderFlags flags)
    {
        char default_text[64];
        ImFormatString(default_text, sizeof(default_text), format, default_value);
        return SliderWithResetButton(label, *v == default_value, default_text, flags, [&](const char* id) { return SliderFloat(id, v, v_min, v_max, format, flags & ~ImGuiSliderFlags_NoResetConfirm); }, [&] { *v = default_value; });
    }

    bool SliderIntWithDefault(const char* label, int* v, const int v_min, const int v_max, const int default_value, const char* format, const ImGuiSliderFlags flags)
    {
        char default_text[64];
        ImFormatString(default_text, sizeof(default_text), format, default_value);
        return SliderWithResetButton(label, *v == default_value, default_text, flags, [&](const char* id) { return SliderInt(id, v, v_min, v_max, format, flags & ~ImGuiSliderFlags_NoResetConfirm); }, [&] { *v = default_value; });
    }

    bool SliderPercentWithDefault(const char* label, float* v, const float v_min, const float v_max, const float default_value, const ImGuiSliderFlags flags)
    {
        char default_text[64];
        ImFormatString(default_text, sizeof(default_text), "%.0f %%", default_value * 100.f);
        const auto slider = [&](const char* id) {
            auto percent = *v * 100.f;
            if (!SliderFloat(id, &percent, v_min * 100.f, v_max * 100.f, "%.0f %%", flags & ~ImGuiSliderFlags_NoResetConfirm)) return false;
            *v = percent * .01f;
            return true;
        };
        return SliderWithResetButton(label, *v == default_value, default_text, flags, slider, [&] { *v = default_value; });
    }

    void ShowHelp(const char* help)
    {
        SameLine();
        TextDisabled("%s", "(?)");
        if (IsItemHovered()) {
            SetTooltip("%s", help);
        }
    }

    bool CheckboxWithHelp(const char* label, bool* v, const char* help_text)
    {
        const bool result = Checkbox(label, v);
        ShowHelp(help_text);
        return result;
    }

    void TextColoredUnformatted(const ImVec4& col, const char* text)
    {
        ImGui::PushStyleColor(ImGuiCol_Text, col);
        TextUnformatted(text);
        ImGui::PopStyleColor();
    }

    void TextShadowed(const char* label, const ImVec2 offset, const ImVec4& shadow_color)
    {
        const ImVec2 pos = GetCursorPos();
        ImGui::PushStyleColor(ImGuiCol_Text, shadow_color);
        SetCursorPos(ImVec2(pos.x + offset.x, pos.y + offset.y));
        TextUnformatted(label);
        ImGui::PopStyleColor();
        SetCursorPos(pos);
        TextUnformatted(label);
    }

    void TextOutlined(const char* label, float offset, ImU32 outline_color)
    {
        ImDrawList* dl = ImGui::GetWindowDrawList();
        const ImVec2 pos = ImGui::GetCursorScreenPos();
        ImFont* font = ImGui::GetFont();
        const float size = ImGui::GetFontSize();

        for (int dx = -1; dx <= 1; dx++) {
            for (int dy = -1; dy <= 1; dy++) {
                if (dx == 0 && dy == 0) continue;
                dl->AddText(font, size, ImVec2(pos.x + dx * offset, pos.y + dy * offset), outline_color, label);
            }
        }

        dl->AddText(font, size, pos, ImGui::GetColorU32(ImGuiCol_Text), label);

        ImGui::Dummy(ImGui::CalcTextSize(label));
    }

    void SetNextWindowCenter(const ImGuiWindowFlags flags)
    {
        const auto& io = GetIO();
        SetNextWindowPos(ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.5f), flags, ImVec2(0.5f, 0.5f));
    }

    void DrawConfirmDialog() {
        if (imguiaddons_confirm_dialog_pending) {
            if (!ImGui::IsPopupOpen(imguiaddons_confirm_dialog_id)) {
                imguiaddons_confirm_dialog_callback = imguiaddons_confirm_dialog_pending;
                ImGui::OpenPopup(imguiaddons_confirm_dialog_id);
                imguiaddons_confirm_dialog_pending = nullptr;
                return;
            }
            imguiaddons_confirm_dialog_pending = nullptr;
        }
        if (!ImGui::BeginPopupModal(imguiaddons_confirm_dialog_id, nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
            if (imguiaddons_confirm_dialog_callback) {
                imguiaddons_confirm_dialog_callback(false, imguiaddons_confirm_dialog_wparam);
                imguiaddons_confirm_dialog_callback = nullptr;
            }
            return;
        }
        static bool was_enter_down = true, was_escape_down = true;
        if (ImGui::IsWindowAppearing()) {
            was_enter_down = ImGui::IsKeyDown(ImGuiKey_Enter);
            was_escape_down = ImGui::IsKeyDown(ImGuiKey_Escape);
        }
        bool is_enter_down = ImGui::IsKeyDown(ImGuiKey_Enter);
        bool is_escape_down = ImGui::IsKeyDown(ImGuiKey_Escape);
        ImGui::TextUnformatted(imguiaddons_confirm_dialog_message.c_str());

        if (ImGui::Button("Yes", ImVec2(120, 0)) || (!was_enter_down && is_enter_down)) {
            ImGui::CloseCurrentPopup();
            imguiaddons_confirm_dialog_callback(true, imguiaddons_confirm_dialog_wparam);
            imguiaddons_confirm_dialog_callback = nullptr;
        }
        ImGui::SameLine();
        if (ImGui::Button("No", ImVec2(120, 0)) || (!was_escape_down && is_escape_down)) {
            ImGui::CloseCurrentPopup();
            imguiaddons_confirm_dialog_callback(false, imguiaddons_confirm_dialog_wparam);
            imguiaddons_confirm_dialog_callback = nullptr;
        }
        was_escape_down = is_escape_down;
        was_enter_down = is_enter_down;
        ImGui::EndPopup();
    }

    void ConfirmDialog(const char* message, ImGui::ImGuiConfirmDialogCallback callback, void* wparam)
    {
        imguiaddons_confirm_dialog_message = message;
        imguiaddons_confirm_dialog_pending = callback;
        imguiaddons_confirm_dialog_wparam = wparam;
    }

    bool SmallConfirmButton(const char* label, const char* confirm_content, ImGui::ImGuiConfirmDialogCallback callback, void* wparam)
    {
        if (SmallButton(label)) {
            ConfirmDialog(confirm_content, callback, wparam);
            return true;
        }
        return false;
    }

    bool ChooseKey(const char* label, char* buf, size_t buf_len, long* output_key_code)
    {
        ImGui::InputText(label, buf, buf_len, ImGuiInputTextFlags_AlwaysOverwrite | ImGuiInputTextFlags_AutoSelectAll);
        if (ImGui::IsItemFocused()) {
            const auto keys = GetPressedKeys();
            if (!keys.empty()) {
                strncpy(buf, KeyName(keys[0]), buf_len);
                *output_key_code = keys[0];
            }
            return true;
        }
        ImGui::SameLine();
        if (ImGui::SmallButton(ICON_FA_TIMES "##clearkeyinput")) {
            strcpy(buf, "None");
            *output_key_code = 0;
            return true;
        }
        return false;
    }

    const std::vector<ImGuiKey>& GetPressedKeys()
    {
        static std::vector<ImGuiKey> pressedKeys;
        static int frameCount = -1;

        int newFrameCount = ImGui::GetFrameCount();
        if (frameCount != newFrameCount) {
            frameCount = newFrameCount;

            pressedKeys.clear();
            for (int key = ImGuiKey_NamedKey_BEGIN; key < ImGuiKey_NamedKey_END; ++key)
                if (ImGui::IsKeyPressed((ImGuiKey)key))
                    pressedKeys.push_back((ImGuiKey)key);
        }

        return pressedKeys;
    }

    bool BeginConfirmTrigger(const char* confirm_id, bool triggered)
    {
        if (triggered) {
            OpenPopup(confirm_id);
        }
        if (BeginPopupModal(confirm_id, nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
            return true;
        }
        return false;
    }

    void EndConfirmTrigger(bool* confirm_bool)
    {
        if (Button("OK", ImVec2(120, 0)) || IsKeyReleased(ImGuiKey_Enter)) {
            *confirm_bool = true;
            CloseCurrentPopup();
        }
        SameLine();
        if (Button("Cancel", ImVec2(120, 0))) {
            CloseCurrentPopup();
        }
        EndPopup();
    }
    bool ConfirmButton(const char* label, bool* confirm_bool, const char* confirm_content)
    {
        static char id_buf[128];
        const ImGuiID h = ImHashStr(confirm_content, 0, ImHashStr(label));
        snprintf(id_buf, sizeof(id_buf), "%s###confirm_popup_%u", label, h);

        const bool triggered = Button(label);
        if (BeginConfirmTrigger(id_buf, triggered)) {
            Text(confirm_content);
            EndConfirmTrigger(confirm_bool);
        }
        return *confirm_bool;
    }

    void ClosePopup(const char* popup_id)
    {
        if (IsPopupOpen(popup_id))
            CloseCurrentPopup();
    }

    bool CompositeIconButton(const char* label, ImTextureID* icons, size_t icons_len, const ImVec2& size, const ImGuiButtonFlags flags, const ImVec2& icon_size, const ImVec2& uv0, ImVec2 uv1)
    {
        const ImVec2 pos = GetCursorScreenPos();
        const bool has_label = label && *label && strncmp(label,"##",2);
        const ImVec2 textsize = has_label ? CalcTextSize(label) : ImVec2(0.f, 0.f);

        char button_id[128];
        snprintf(button_id, sizeof(button_id), "###icon_button_%s", label ? label : "");
        const bool clicked = ButtonEx(button_id, size, flags);

        ImGuiContext& g = *GImGui;
        const auto clip_rect = g.LastItemData.Rect.ToVec4();
        const ImVec2 button_size = GetItemRectSize();
        const ImGuiStyle& style = GetStyle();

        const float available_h = button_size.y - style.FramePadding.y;
        const float available_w = button_size.x - style.FramePadding.x;

        float img_h = icon_size.y > 0.f ? icon_size.y : available_h;
        float img_w = icon_size.x > 0.f ? icon_size.x : img_h;

        // Scale down if icon is larger than the button interior, preserving aspect ratio
        if (img_h > available_h || img_w > available_w) {
            const float scale = std::min(available_w / img_w, available_h / img_h);
            img_w *= scale;
            img_h *= scale;
        }

        float img_x;
        if (has_label) {
            const float content_width = img_w + style.ItemSpacing.x + textsize.x;
            float content_x = pos.x + style.FramePadding.x;
            if (content_width < button_size.x - style.FramePadding.x * 2.f) content_x += (button_size.x - style.FramePadding.x * 2.f - content_width) * style.ButtonTextAlign.x;
            img_x = content_x;
        }
        else {
            img_x = pos.x + (button_size.x - img_w) / 2.f;
        }
        const float img_y = pos.y + (button_size.y - img_h) / 2.f;

        const float text_x = img_x + img_w + style.ItemSpacing.x;
        const float text_y = pos.y + (button_size.y - textsize.y) * style.ButtonTextAlign.y;

        ImDrawList* draw_list = GetWindowDrawList();
        const bool use_custom_uv = uv0.x != uv1.x || uv0.y != uv1.y;
        for (size_t i = 0; i < icons_len; i++) {
            ImTextureID tex = icons[i];
            if (!tex) continue;
            draw_list->AddImage(tex, ImVec2(img_x, img_y), ImVec2(img_x + img_w, img_y + img_h), uv0, use_custom_uv ? uv1 : CalculateUvCrop(tex, ImVec2(img_w, img_h)));
        }
        if (has_label) draw_list->AddText(nullptr, 0.f, ImVec2(text_x, text_y), ImColor(style.Colors[ImGuiCol_Text]), label, nullptr, 0.f, &clip_rect);

        return clicked;
    }

    bool IconButton(const char* label, ImTextureID icon, const ImVec2& size, const ImGuiButtonFlags flags, const ImVec2& icon_size)
    {
        return CompositeIconButton(label, &icon, 1, size, flags, icon_size);
    }

    bool ColorButtonPicker(const char* label, Color* imcol, const ImGuiColorEditFlags flags)
    {
        auto swatch = Colors::DrawSettingHueWheel(label, imcol, flags | ImGuiColorEditFlags_NoLabel | ImGuiColorEditFlags_NoInputs);
        if (ImGui::IsItemHovered() && label && *label) {
            ImGui::SetTooltip(label);
        }
        return swatch;
    }

    bool MyCombo(const char* label, const char* preview_text, int* current_item, bool (*items_getter)(void*, int, const char**),
                 void* data, const int items_count)
    {
        ImGuiContext& g = *GImGui;
        constexpr float word_building_delay = .5f; // after this many seconds, typing will make a new search

        if (*current_item >= 0 && *current_item < items_count) {
            items_getter(data, *current_item, &preview_text);
        }

        static int keyboard_selected = -1;

        if (!BeginCombo(label, preview_text)) {
            return false;
        }

        GetIO().WantTextInput = true;
        GetIO().WantCaptureKeyboard = true;
        static char word[64] = "";
        static float time_since_last_update = 0.0f;
        time_since_last_update += g.IO.DeltaTime;
        bool update_keyboard_match = false;
        for (auto n = 0; n < g.IO.InputQueueCharacters.size() && g.IO.InputQueueCharacters[n]; n++) {
            if (const auto c = static_cast<unsigned int>(g.IO.InputQueueCharacters[n])) {
                if (c == ' '
                    || (c >= '0' && c <= '9')
                    || (c >= 'A' && c <= 'Z')
                    || (c >= 'a' && c <= 'z')) {
                    if (time_since_last_update < word_building_delay) {
                        const size_t i = strnlen(word, 64);
                        if (i + 1 < 64) {
                            word[i] = static_cast<char>(c);
                            word[i + 1] = '\0';
                        }
                    }
                    else {
                        word[0] = static_cast<char>(c);
                        word[1] = '\0';
                    }
                    time_since_last_update = 0.0f;
                    update_keyboard_match = true;
                }
            }
        }

        // find best keyboard match
        int best = -1;
        bool keyboard_selected_now = false;
        if (update_keyboard_match) {
            for (auto i = 0; i < items_count; i++) {
                const char* item_text;
                if (items_getter(data, i, &item_text)) {
                    int j = 0;
                    while (word[j] && item_text[j] && tolower(item_text[j]) == tolower(word[j])) {
                        ++j;
                    }
                    if (best < j) {
                        best = j;
                        keyboard_selected = i;
                        keyboard_selected_now = true;
                    }
                }
            }
        }

        if (IsKeyPressed(ImGuiKey_Enter) && keyboard_selected >= 0) {
            *current_item = keyboard_selected;
            keyboard_selected = -1;
            CloseCurrentPopup();
            EndCombo();
            return true;
        }
        if (IsKeyPressed(ImGuiKey_UpArrow) && keyboard_selected > 0) {
            --keyboard_selected;
            keyboard_selected_now = true;
        }
        if (IsKeyPressed(ImGuiKey_DownArrow) && keyboard_selected < items_count - 1) {
            ++keyboard_selected;
            keyboard_selected_now = true;
        }

        bool value_changed = false;
        for (auto i = 0; i < items_count; i++) {
            PushID(reinterpret_cast<void*>(i));
            const bool item_selected = i == *current_item;
            const bool item_keyboard_selected = i == keyboard_selected;
            const char* item_text;
            if (!items_getter(data, i, &item_text)) {
                item_text = "*Unknown item*";
            }
            if (Selectable(item_text, item_selected || item_keyboard_selected)) {
                value_changed = true;
                *current_item = i;
                keyboard_selected = -1;
            }
            if (item_selected && IsWindowAppearing()) {
                SetScrollHereY();
            }
            if (item_keyboard_selected && keyboard_selected_now) {
                SetScrollHereY();
            }
            PopID();
        }

        EndCombo();
        return value_changed;
    }
    

    // Get float ratio for height/width of image, e.g. image 200px x 100px would be 2.0f ratio
    float GetImageRatio(ImTextureID user_texture_id) {
        if (!user_texture_id)
            return .0f;
        const auto texture = static_cast<IDirect3DTexture9*>(user_texture_id);
        D3DSURFACE_DESC desc;
        const HRESULT res = texture->GetLevelDesc(0, &desc);
        if (!SUCCEEDED(res))
            return .0f;
        return static_cast<float>(desc.Width) / static_cast<float>(desc.Height);
    }


    ImVec2 CalculateUvCrop(ImTextureID user_texture_id, const ImVec2& size)
    {
        ImVec2 uv1 = {1.f, 1.f};
        float image_ratio = GetImageRatio(user_texture_id);
        if (image_ratio == 0.f)
            return uv1;
        float container_ratio = size.x / size.y;
        if (image_ratio < container_ratio) {
            // Image is taller than the required crop; remove bottom of image to fit.
            uv1.y = container_ratio * image_ratio;
        }
        else if (image_ratio > container_ratio) {
            // Image is wider than the required crop; remove right of image to fit.
            uv1.x = container_ratio / image_ratio;
        }
        return uv1;
    }

    // Given a texture, sprite size in px and the offset of the sprite we want, fill out uv0 and uv1 coords for percentage offsets. False on failure.
    bool GetSpriteUvCoords(ImTextureID user_texture_id, const ImVec2& single_sprite_size, uint32_t sprite_offset[2], ImVec2* uv0_out, ImVec2* uv1_out)
    {
        if (!user_texture_id)
            return false;
        const auto texture = static_cast<IDirect3DTexture9*>(user_texture_id);
        D3DSURFACE_DESC desc;
        const HRESULT res = texture->GetLevelDesc(0, &desc);
        if (!SUCCEEDED(res)) {
            return false; // Don't throw anything into the log here; this function is called every frame by modules that use it!
        }

        ImVec2 img_dimensions = {static_cast<float>(desc.Width), static_cast<float>(desc.Height)};

        ImVec2 start_px_offset = {single_sprite_size.x * sprite_offset[0], single_sprite_size.y * sprite_offset[1]};
        if (start_px_offset.x >= img_dimensions.x
            || start_px_offset.y >= img_dimensions.y) {
            return false;
        }
        ImVec2 end_px_offset = {start_px_offset.x + single_sprite_size.x, start_px_offset.y + single_sprite_size.y};
        if (end_px_offset.x >= img_dimensions.x
            || end_px_offset.y >= img_dimensions.y) {
            return false;
        }
        uv0_out->x = start_px_offset.x / img_dimensions.x;
        uv0_out->y = end_px_offset.y / img_dimensions.y;

        uv1_out->x = end_px_offset.x / img_dimensions.x;
        uv1_out->x = end_px_offset.y / img_dimensions.y;
        return true;
    }

    bool GetOpaqueContentUv(ImTextureID user_texture_id, ImVec2* uv0_out, ImVec2* uv1_out)
    {
        if (!user_texture_id)
            return false;
        const auto texture = static_cast<IDirect3DTexture9*>(user_texture_id);
        D3DSURFACE_DESC desc;
        if (FAILED(texture->GetLevelDesc(0, &desc)) || !desc.Width || !desc.Height)
            return false;
        if (desc.Format != D3DFMT_A8R8G8B8 && desc.Format != D3DFMT_A8B8G8R8)
            return false; // no alpha in the top byte
        D3DLOCKED_RECT locked;
        if (FAILED(texture->LockRect(0, &locked, nullptr, D3DLOCK_READONLY)) || !locked.pBits)
            return false;
        constexpr uint8_t alpha_threshold = 16;
        UINT min_x = desc.Width, min_y = desc.Height, max_x = 0, max_y = 0;
        for (UINT y = 0; y < desc.Height; y++) {
            const auto row = reinterpret_cast<const uint32_t*>(static_cast<const uint8_t*>(locked.pBits) + static_cast<size_t>(y) * locked.Pitch);
            for (UINT x = 0; x < desc.Width; x++) {
                if ((row[x] >> 24) <= alpha_threshold)
                    continue;
                min_x = std::min(min_x, x);
                max_x = std::max(max_x, x);
                min_y = std::min(min_y, y);
                max_y = std::max(max_y, y);
            }
        }
        texture->UnlockRect(0);
        if (min_x > max_x || min_y > max_y)
            return false; // fully transparent

        const float w = static_cast<float>(desc.Width);
        const float h = static_cast<float>(desc.Height);
        const float side = static_cast<float>(std::max(max_x + 1 - min_x, max_y + 1 - min_y));
        // Square centered on the content, shifted back inside the texture if it overhangs.
        const float x0 = std::clamp((min_x + max_x + 1 - side) * 0.5f, 0.f, std::max(0.f, w - side));
        const float y0 = std::clamp((min_y + max_y + 1 - side) * 0.5f, 0.f, std::max(0.f, h - side));
        *uv0_out = {x0 / w, y0 / h};
        *uv1_out = {std::min(x0 + side, w) / w, std::min(y0 + side, h) / h};
        return true;
    }

    void ImageCropped(ImTextureID user_texture_id, const ImVec2& size)
    {
        Image(user_texture_id, size, {0, 0}, CalculateUvCrop(user_texture_id, size));
    }
    void ImageFit(ImTextureID user_texture_id, const ImVec2& size_of_container) {
        const auto texture_ratio = GetImageRatio(user_texture_id);
        if (texture_ratio == .0f) return;

        const auto container_ratio = size_of_container.x / size_of_container.y;

        ImVec2 image_size;  // Final image size
        ImVec2 offset = { 0.0f, 0.0f };  // Offset for centering the image

        if (texture_ratio > container_ratio) {
            image_size.x = size_of_container.x;
            image_size.y = size_of_container.x / texture_ratio;
            offset.y = (size_of_container.y - image_size.y) * 0.5f;
        }
        else {
            image_size.y = size_of_container.y;
            image_size.x = size_of_container.y * texture_ratio;
            offset.x = (size_of_container.x - image_size.x) * 0.5f;
        }

        ImVec2 current_cursor_pos = ImGui::GetCursorPos();
        ImGui::SetCursorPos(ImVec2(current_cursor_pos.x + offset.x, current_cursor_pos.y + offset.y));
        ImGui::Image(user_texture_id, image_size);        // Render the image
    }

    bool ImageButton(ImTextureID user_texture_id, const ImVec2& image_size, const ImVec2& uv0, const ImVec2& uv1, int, const ImVec4& bg_col, const ImVec4& tint_col) {
        ImGuiContext& g = *GImGui;
        ImGuiWindow* window = g.CurrentWindow;
        if (window->SkipItems)
            return false;

        const auto id_ptr = user_texture_id ? user_texture_id : window;
        return ImageButtonEx(window->GetID(id_ptr), ImTextureRef(user_texture_id), image_size, uv0, uv1, bg_col, tint_col);
    }
    bool IsKeyDown(long key) {
        return IsKeyDown(static_cast<ImGuiKey>(key));
    }

    bool IsMouseInRect(const ImVec2& top_left, const ImVec2& bottom_right)
    {
        const ImRect rect(top_left, bottom_right);
        return rect.Contains(GetIO().MousePos);
    }

    void AddImageCropped(ImTextureID user_texture_id, const ImVec2& top_left, const ImVec2& bottom_right)
    {
        const ImVec2 size = {bottom_right.x - top_left.x, bottom_right.y - top_left.y};
        GetWindowDrawList()->AddImage(user_texture_id, top_left, bottom_right, {0, 0}, CalculateUvCrop(user_texture_id, size));
    }

    bool ColorPalette(const char* label, size_t* palette_index, const ImVec4* palette, const size_t count, const size_t max_per_line, const ImGuiColorEditFlags flags)
    {
        PushID(label);
        BeginGroup();

        bool value_changed = false;
        for (size_t i = 0; i < count; i++) {
            PushID(i);
            if (ColorButton("", palette[i], flags)) {
                *palette_index = i;
                value_changed = true;
            }
            PopID();
            if ((i + 1) % max_per_line != 0) {
                SameLine();
            }
        }

        if (!(flags & ImGuiColorEditFlags_AlphaOpaque)) {
            constexpr ImVec4 col;
            PushID(count);
            if (ColorButton("", col, flags)) {
                *palette_index = count;
                value_changed = true;
            }
            PopID();
        }

        EndGroup();
        PopID();
        return value_changed;
    }

    std::unordered_map<ImGuiID, ImVec2> original_positions;

    void ClampWindowToScreen(ImGuiWindow* window)
    {
        ImVec2 window_pos = window->Pos;
        ImVec2 window_size = window->Size;
        const ImVec2 display_size = ImGui::GetMainViewport()->Size;

        const auto stored = original_positions.empty() ? original_positions.end() : original_positions.find(window->ID);
        const ImVec2 original_pos = stored == original_positions.end() ? window_pos : stored->second;

        const bool needs_clamping = original_pos.x + window_size.x > display_size.x ||
                                    original_pos.y + window_size.y > display_size.y ||
                                    original_pos.x < 0 ||
                                    original_pos.y < 0;

        if (needs_clamping) {
            const auto entry = original_positions.try_emplace(window->ID, window_pos).first;

            if (window_pos.x + window_size.x > display_size.x) window_pos.x = display_size.x - window_size.x;
            if (window_pos.x < 0) window_pos.x = 0;
            if (window_pos.y + window_size.y > display_size.y) window_pos.y = display_size.y - window_size.y;
            if (window_pos.y < 0) window_pos.y = 0;

            ImGui::SetWindowPos(window, window_pos, ImGuiCond_Always);
            if (window->Collapsed) {
                entry->second = window_pos;
            }
            if (window_size.x > display_size.x
                || window_size.y > display_size.y) {
                window_size.x = std::min(window_size.x, display_size.x);
                window_size.y = std::min(window_size.y, display_size.y);
                ImGui::SetWindowSize(window, window_size);
            }
        }
        else if (stored != original_positions.end()) {
            const bool is_moving_window = ImGui::GetIO().WantCaptureMouse && ImGui::IsMouseDown(ImGuiMouseButton_Left);
            if (!is_moving_window && (window_pos.x != original_pos.x || window_pos.y != original_pos.y)) {
                ImGui::SetWindowPos(window, original_pos, ImGuiCond_Always);
                original_positions.erase(stored);
            }
        }
    }

    void ClampAllWindowsToScreen(const bool clamp)
    {
        if (clamp) {
            for (const auto window : ImGui::GetCurrentContext()->Windows) {
                // Collapsed windows still need clamping - their title bar is what stays on screen.
                if (!window->Active) continue;
                ClampWindowToScreen(window);
            }
        }
        else {
            for (const auto& [window_id, original_pos] : original_positions) {
                if (const auto window = ImGui::FindWindowByID(window_id)) {
                    ImGui::SetWindowPos(window, original_pos, ImGuiCond_Always);
                }
            }
            original_positions.clear();
        }
    }

    bool ButtonWithHint(const char* label, const char* tooltip, const ImVec2& size_arg)
    {
        bool clicked = ButtonEx(label, size_arg, ImGuiButtonFlags_None);
        if (IsItemHovered() && tooltip)
            SetTooltip(tooltip);
        return clicked;
    }


    void DrawTextWithOutline(ImDrawList* draw_list, const char* text, const ImVec2& label_pos,
                            ImU32 textColor,
                            ImU32 outlineColor,
                            float thickness)
    {

        draw_list->AddText(ImVec2(label_pos.x - thickness, label_pos.y), outlineColor, text);
        draw_list->AddText(ImVec2(label_pos.x + thickness, label_pos.y), outlineColor, text);
        draw_list->AddText(ImVec2(label_pos.x, label_pos.y - thickness), outlineColor, text);
        draw_list->AddText(ImVec2(label_pos.x, label_pos.y + thickness), outlineColor, text);

        draw_list->AddText(label_pos, textColor, text);
    }

    void DrawTextWithOutline(const char* text,
                            ImU32 textColor,
                            ImU32 outlineColor,
                            float thickness)
    {
        DrawTextWithOutline(GetWindowDrawList(), text, GetCursorScreenPos(), textColor, outlineColor, thickness);
        ImVec2 textSize = CalcTextSize(text);
        SetCursorPosY(GetCursorPosY() + textSize.y);
    }

    void TextRotated(const char* text, float angle_degrees)
    {
        if (!text || !*text) {
            Dummy({0.f, 0.f});
            return;
        }
        ImDrawList* dl = GetWindowDrawList();
        const ImVec2 sz = CalcTextSize(text);
        const float angle_rad = angle_degrees * IM_PI / 180.f;
        const float abs_cos = fabsf(cosf(angle_rad));
        const float abs_sin = fabsf(sinf(angle_rad));
        const float rotated_w = sz.x * abs_cos + sz.y * abs_sin;
        const float rotated_h = sz.x * abs_sin + sz.y * abs_cos;
        const ImVec2 pos = GetCursorScreenPos();
        const ImVec2 center = {pos.x + rotated_w * 0.5f, pos.y + rotated_h * 0.5f};
        RenderTextRotated(dl, center, GetColorU32(ImGuiCol_Text), text, angle_rad);
        Dummy({rotated_w, rotated_h});
    }

    bool BeginVerticalTabBar(const char* str_id, const char* const* labels, const int labels_count,
                              int* active_tab, const int highlighted_tab, const float tab_width_hint)
    {
        const ImGuiStyle& style = GetStyle();
        const float font_sz = GetFontSize();
        const float tab_w   = tab_width_hint > 0.f ? tab_width_hint : font_sz + style.FramePadding.x * 4.f;

        if (!BeginTable(str_id, 2, ImGuiTableFlags_BordersInnerV))
            return false;

        TableSetupColumn("##vtabs",    ImGuiTableColumnFlags_WidthFixed,   tab_w);
        TableSetupColumn("##vcontent", ImGuiTableColumnFlags_WidthStretch);
        TableNextRow();
        TableSetColumnIndex(0);

        ImDrawList* const dl = GetWindowDrawList();
        PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0.f, 0.f));

        for (int i = 0; i < labels_count; i++) {
            const char* label    = labels[i];
            const bool  selected = (*active_tab == i);
            const float text_w   = CalcTextSize(label).x;
            const float btn_h    = text_w + style.FramePadding.y * 4.f;

            PushID(i);
            PushStyleColor(ImGuiCol_Button,
                selected ? style.Colors[ImGuiCol_ButtonActive] : ImVec4(0.f, 0.f, 0.f, 0.f));
            PushStyleColor(ImGuiCol_ButtonHovered,
                selected ? style.Colors[ImGuiCol_ButtonActive] : style.Colors[ImGuiCol_ButtonHovered]);

            const ImVec2 tl = GetCursorScreenPos();
            if (ButtonEx("##vtab", {tab_w, btn_h}, ImGuiButtonFlags_None))
                *active_tab = i;

            PopStyleColor(2);

            RenderTextRotated(dl, {tl.x + tab_w * 0.5f, tl.y + btn_h * 0.5f},
                GetColorU32(selected ? ImGuiCol_Text : ImGuiCol_TextDisabled), label, IM_PI * 0.5f);

            // Small dot on the right edge marks the currently-active mode tab
            if (i == highlighted_tab) {
                constexpr float r = 3.f;
                dl->AddCircleFilled(
                    {tl.x + tab_w - style.FramePadding.x - r, tl.y + btn_h * 0.5f},
                    r, GetColorU32(ImGuiCol_CheckMark));
            }

            if (IsItemHovered())
                SetTooltip("%s", label);

            PopID();
        }

        PopStyleVar(); // ItemSpacing

        TableSetColumnIndex(1);
        return true;
    }

    void EndVerticalTabBar()
    {
        EndTable();
    }

}

namespace ImGui {
    void HandleTableRowClick(TableRowSelection& selection, const uint64_t id, const std::vector<uint64_t>& visible_ids)
    {
        const auto& io = GetIO();
        const auto anchor = std::ranges::find(visible_ids, selection.anchor);
        const auto clicked = std::ranges::find(visible_ids, id);
        if (io.KeyShift && anchor != visible_ids.end() && clicked != visible_ids.end()) {
            if (!io.KeyCtrl) selection.ids.clear();
            const auto [first, last] = std::minmax(anchor, clicked);
            for (auto it = first; it != std::next(last); ++it) selection.ids.insert(*it);
            return;
        }
        if (io.KeyCtrl) {
            if (!selection.ids.erase(id)) selection.ids.insert(id);
        }
        else if (selection.ids.contains(id)) {
            selection.ids.erase(id);
        }
        else {
            selection.ids.clear();
            selection.ids.insert(id);
        }
        selection.anchor = id;
    }
}
