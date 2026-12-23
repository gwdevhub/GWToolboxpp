#pragma once

#include <cstdint>
#include <set>
#include <span>
#include <vector>

namespace GW::Constants { enum class MapID : uint32_t; }

namespace ABI::Windows::UI { struct Color; }
using Color = ImU32;

constexpr uint32_t ImGuiButtonFlags_AlignTextLeft = 1 << 20;
// For the *WithDefault sliders: the reset button acts on the first click instead of asking for a second one.
constexpr ImGuiSliderFlags ImGuiSliderFlags_NoResetConfirm = 1 << 20;

namespace ImGui {
    // Return false to close the context menu
    using ImGuiContextMenuCallback = std::function<bool(void* wparam)>;

    using ImGuiConfirmDialogCallback = std::function<void(bool result, void* wparam)>;

    IMGUI_API void SetContextMenu(ImGuiContextMenuCallback callback, void* wparam = nullptr);

    IMGUI_API bool ShowingContextMenu();

    IMGUI_API void DrawContextMenu();

    // Similar to InputPassword, but has a button to show/hide the value
    IMGUI_API bool InputTextSecret(const char* label, char* buf, size_t buf_size, bool* show_password = nullptr, const char* hint = nullptr);

    IMGUI_API void DrawConfirmDialog();

    // Row selection for tables: a plain click selects one row, Ctrl toggles a row, Shift selects from the anchor row.
    struct TableRowSelection {
        std::set<uint64_t> ids;
        uint64_t anchor = 0;
    };
    // visible_ids lists the rows in display order, so a Shift range matches what the user sees.
    IMGUI_API void HandleTableRowClick(TableRowSelection& selection, uint64_t id, const std::vector<uint64_t>& visible_ids);

    // If we're using a draw list that isn't the current window one, we need to explicitly state it
    IMGUI_API void PushFont(ImFont* font, ImDrawList* draw_list, float font_size = 0.f);
    // Remove a font added to an explicit draw list
    IMGUI_API void PopFont(ImDrawList* draw_list);

    // ImDrawList::AddImage, but allows you to scale the added image down to fit.
    IMGUI_API void AddImageScaled(ImDrawList* draw_list, ImTextureID user_texture_id, const ImVec2& p_min, const ImVec2& size, float max_width, float max_height, const ImVec2& uv_min = ImVec2(0, 0), const ImVec2& uv_max = ImVec2(1, 1), ImU32 col = IM_COL32_WHITE);

    // InputText using a std::string. max_length is the maximum number of characters the user can type.
    IMGUI_API bool InputText(const char* label, std::string& buf, size_t max_length, ImGuiInputTextFlags flags = 0, ImGuiInputTextCallback callback = NULL, void* user_data = NULL);
    IMGUI_API bool InputTextMultiline(const char* label, std::string& buf, size_t max_length, const ImVec2& size = ImVec2(0, 0), ImGuiInputTextFlags flags = 0, ImGuiInputTextCallback callback = NULL, void* user_data = NULL);

    IMGUI_API void SetTooltip(std::function<void()> tooltip_callback);

    IMGUI_API float GetIndent();

    // Shorthand for ImGui::GetStyle().FontScaleMain
    IMGUI_API const float& FontScale();
    // Initialise available width etc for adding spaced elements. Must be called before calling NextSpacedElement()
    IMGUI_API void StartSpacedElements(float width, bool include_font_scaling = true);
    // Called before adding an imgui control that needs to be spaced. Call StartSpacedElements() before this.
    IMGUI_API void NextSpacedElement();

    // Sliders with a reset button between the slider and its label that sets the value back to default_value.
    IMGUI_API bool SliderFloatWithDefault(const char* label, float* v, float v_min, float v_max, float default_value, const char* format = "%.3f", ImGuiSliderFlags flags = 0);
    IMGUI_API bool SliderIntWithDefault(const char* label, int* v, int v_min, int v_max, int default_value, const char* format = "%d", ImGuiSliderFlags flags = 0);
    // v is a fraction shown as a percentage, so 1.0 shows as 100 %.
    IMGUI_API bool SliderPercentWithDefault(const char* label, float* v, float v_min, float v_max, float default_value, ImGuiSliderFlags flags = ImGuiSliderFlags_AlwaysClamp);

    // Shows '(?)' and the helptext when hovered
    IMGUI_API void ShowHelp(const char* help);
    IMGUI_API bool CheckboxWithHelp(const char* label, bool* v, const char* help_text);
    // TextColored(), but skips the printf pass for text that's already a plain string
    IMGUI_API void TextColoredUnformatted(const ImVec4& col, const char* text);

    // Shows current text with a drop shadow
    IMGUI_API void TextShadowed(const char* label, ImVec2 offset = {1, 1}, const ImVec4& shadow_color = {0, 0, 0, 1});

    IMGUI_API void TextOutlined(const char* label, float offset, ImU32 outline_color);

    IMGUI_API void SetNextWindowCenter(ImGuiWindowFlags flags);

    IMGUI_API const std::vector<ImGuiKey>& GetPressedKeys();

    IMGUI_API bool MyCombo(const char* label, const char* preview_text, int* current_item,
                           bool (*items_getter)(void* data, int idx, const char** out_text), void* data, int items_count);

    IMGUI_API bool MultiSelectCombo(const char* label, uint32_t* selected, std::span<const char* const> items);

    struct MapPickerOptions {
        const char* none_label = "Any map";
        std::function<bool(GW::Constants::MapID)> filter;
        const char* preview_label = nullptr;
        bool include_unavailable_maps = false;
        const char* any_label = nullptr;
    };

    IMGUI_API bool MapPicker(const char* label, GW::Constants::MapID* selected, const MapPickerOptions& options = {});
    IMGUI_API bool MapPicker(const char* label, uint32_t* selected, const MapPickerOptions& options = {});
    IMGUI_API bool MapPicker(const char* label, int* selected, const MapPickerOptions& options = {});
    IMGUI_API bool MapPicker(const char* label, std::vector<uint32_t>* selected, const MapPickerOptions& options = {});

    // Show a popup on-screen with a message and yes/no buttons. Returns true if an option has been chosen, with *result as true/false for yes/no
    IMGUI_API void ConfirmDialog(const char* message, ImGui::ImGuiConfirmDialogCallback callback, void* wparam = nullptr);

    IMGUI_API bool SmallConfirmButton(const char* label, const char* confirm_content, ImGui::ImGuiConfirmDialogCallback callback, void* wparam = nullptr);
    IMGUI_API bool ChooseKey(const char* label, char* buf, size_t buf_len, long* key_code);

    // Returns true to draw the content of the confirm
    IMGUI_API bool BeginConfirmTrigger(const char* confirm_id, bool triggered);
    IMGUI_API void EndConfirmTrigger(bool* confirm_bool);
    IMGUI_API bool ConfirmButton(const char* label, bool* confirm_bool, const char* confirm_content = "Are you sure you want to continue?");
    

    // Button with single icon texture
    IMGUI_API bool IconButton(const char* label, ImTextureID icon, const ImVec2& size, ImGuiButtonFlags flags = ImGuiButtonFlags_None, const ImVec2& icon_size = {0.f, 0.f});

    IMGUI_API void ClosePopup(const char* popup_id);

    // Button with 1 or more icon textures overlaid
    IMGUI_API bool CompositeIconButton(const char* label, ImTextureID* icons, size_t icons_len, const ImVec2& size, ImGuiButtonFlags flags = ImGuiButtonFlags_None, const ImVec2& icon_size = {0.f, 0.f}, const ImVec2& uv0 = {0.f, 0.f},
                                       ImVec2 uv1 = {0.f, 0.f});

    IMGUI_API bool ColorButtonPicker(const char*, Color*, ImGuiColorEditFlags = 0);
    // Add cropped image to current window
    IMGUI_API void ImageCropped(ImTextureID user_texture_id, const ImVec2& size);

    IMGUI_API void ImageFit(ImTextureID user_texture_id, const ImVec2& size_of_container);

    // Shim to cast
    IMGUI_API bool IsKeyDown(long key);

    // Shim to new ImageButton definition; an frame_padding isn't needed now.
    IMGUI_API bool ImageButton(ImTextureID user_texture_id, const ImVec2& image_size, const ImVec2& uv0 = ImVec2(0, 0), const ImVec2& uv1 = ImVec2(1, 1), int frame_padding = -1, const ImVec4& bg_col = ImVec4(0, 0, 0, 0),
                               const ImVec4& tint_col = ImVec4(1, 1, 1, 1));

    // Window/context independent check
    IMGUI_API bool IsMouseInRect(const ImVec2& top_left, const ImVec2& bottom_right);
    // Add cropped image to window draw list
    IMGUI_API void AddImageCropped(ImTextureID user_texture_id, const ImVec2& top_left, const ImVec2& bottom_right);
    // Calculate the end position of a crop box for the given texture to fit into the given size
    IMGUI_API ImVec2 CalculateUvCrop(ImTextureID user_texture_id, const ImVec2& size);
    // Fill uv0/uv1 with the square region of the texture that tightly contains its non-transparent pixels (32-bit alpha formats only). False if the texture can't be read, in which case the outputs are untouched.
    IMGUI_API bool GetOpaqueContentUv(ImTextureID user_texture_id, ImVec2* uv0_out, ImVec2* uv1_out);

    IMGUI_API bool ColorPalette(const char* label, size_t* palette_index, const ImVec4* palette, size_t count, size_t max_per_line, ImGuiColorEditFlags flags);

    // call before ImGui::Render() to clamp all windows to screen - pass false to restore original positions
    // e.g. before saving, or if the user doesn't want the windows clamped
    IMGUI_API void ClampAllWindowsToScreen(bool clamp);

    IMGUI_API bool ButtonWithHint(const char* label, const char* tooltip, const ImVec2& size_arg);
    IMGUI_API void DrawTextWithOutline(ImDrawList* draw_list, const char* text, const ImVec2& pos,
                                       ImU32 textColor = IM_COL32(255, 255, 255, 255),
                                       ImU32 outlineColor = IM_COL32(0, 0, 0, 255),
                                       float thickness = 1.0f);

    // Render text rotated clockwise by angle_degrees (default 90°) around its center.
    // Advances the cursor by the axis-aligned bounding box of the rotated text.
    IMGUI_API void TextRotated(const char* text, float angle_degrees = 90.f);

    IMGUI_API bool BeginVerticalTabBar(const char* str_id, const char* const* labels, int labels_count,
                                       int* active_tab, int highlighted_tab = -1, float tab_width = 0.f);
    IMGUI_API void EndVerticalTabBar();
}
