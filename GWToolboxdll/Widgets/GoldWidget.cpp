#include "stdafx.h"

#include <GWCA/Managers/ItemMgr.h>
#include <GWCA/Managers/MapMgr.h>

#include <Modules/GwDatModule.h>
#include <Utils/FontLoader.h>
#include <Utils/GuiUtils.h>
#include <Widgets/GoldWidget.h>

namespace {
    GoldWidget::Settings settings;

    constexpr uint32_t kCurrencySpritesFileId = 0x1df32;
    constexpr ImVec2 kIngotUv0 = {0.f, 0.f};
    constexpr ImVec2 kIngotUv1 = {0.5f, 1.f};
    constexpr ImVec2 kCoinsUv0 = {0.5f, 0.f};
    constexpr ImVec2 kCoinsUv1 = {1.f, 1.f};

    void DrawCurrencyAmount(IDirect3DTexture9** sprite, const ImVec2 uv0, const ImVec2 uv1, const uint32_t amount)
    {
        const float icon_size = ImGui::GetTextLineHeight();
        if (sprite && *sprite) {
            ImGui::Image(*sprite, {icon_size, icon_size}, uv0, uv1);
            ImGui::SameLine(0, 4.f);
        }
        ImGui::TextShadowed(std::to_string(amount).c_str());
    }

    void DrawCurrencyRow(const char* label, IDirect3DTexture9** sprite, const uint32_t amount)
    {
        ImGui::TextShadowed(label);
        ImGui::SameLine(0, 8.f);
        DrawCurrencyAmount(sprite, kIngotUv0, kIngotUv1, amount / 1000);
        ImGui::SameLine(0, 12.f);
        DrawCurrencyAmount(sprite, kCoinsUv0, kCoinsUv1, amount % 1000);
    }
}

void GoldWidget::Initialize()
{
    ToolboxWidget::Initialize();
    SettingsRegistry::Register(this, settings);
}

void GoldWidget::LoadSettings(SettingsDoc& doc, ToolboxIni* legacy)
{
    ToolboxWidget::LoadSettings(doc, legacy);
    doc.GetStruct(Name(), settings);
}

void GoldWidget::SaveSettings(SettingsDoc& doc)
{
    ToolboxWidget::SaveSettings(doc);
    doc.SetStruct(Name(), settings);
}

void GoldWidget::Draw(IDirect3DDevice9*)
{
    if (!visible || !GW::Map::GetIsMapLoaded()) return;

    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0, 0, 0, 0));
    ImGui::SetNextWindowSize(ImVec2(360.f, 90.f), ImGuiCond_FirstUseEver);
    if (ImGui::Begin(Name(), nullptr, GetWinFlags())) {
        IDirect3DTexture9** sprite = GwDatModule::LoadTextureFromFileId(kCurrencySpritesFileId);
        ImGui::PushStyleColor(ImGuiCol_Text, settings.text_color);
        ImGui::PushFont(FontLoader::GetFont(), settings.text_size);
        DrawCurrencyRow("Carried:", sprite, GW::Items::GetGoldAmountOnCharacter());
        DrawCurrencyRow("Storage:", sprite, GW::Items::GetGoldAmountInStorage());
        ImGui::PopFont();
        ImGui::PopStyleColor();
    }
    ImGui::End();
    ImGui::PopStyleColor();
}

void GoldWidget::DrawSettingsInternal()
{
    ImGui::DragFloat("Text size", &settings.text_size, 1.f, FontLoader::text_size_min, FontLoader::text_size_max, "%.f");
    Colors::DrawSettingHueWheel("Text color", &settings.text_color.value);
}
