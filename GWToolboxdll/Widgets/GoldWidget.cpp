#include "stdafx.h"

#include <GWCA/Managers/ItemMgr.h>
#include <GWCA/Managers/MapMgr.h>

#include <Utils/FontLoader.h>
#include <Utils/GuiUtils.h>
#include <Widgets/GoldWidget.h>

namespace {
    GoldWidget::Settings settings;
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
        const auto gold = GW::Items::GetGoldAmountOnCharacter();
        const auto storage_gold = GW::Items::GetGoldAmountInStorage();
        const auto text = std::format("Carried: {} plat {} gold\nStorage: {} plat {} gold", gold / 1000, gold % 1000, storage_gold / 1000, storage_gold % 1000);
        ImGui::PushStyleColor(ImGuiCol_Text, settings.text_color);
        ImGui::PushFont(FontLoader::GetFont(), settings.text_size);
        ImGui::TextShadowed(text.c_str());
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
