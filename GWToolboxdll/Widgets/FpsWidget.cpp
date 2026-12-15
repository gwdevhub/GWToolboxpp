#include "stdafx.h"

#include <GWCA/Managers/MapMgr.h>

#include <Utils/FontLoader.h>
#include <Utils/GuiUtils.h>
#include <Widgets/FpsWidget.h>

namespace {
    FpsWidget::Settings settings;
}

void FpsWidget::Initialize()
{
    ToolboxWidget::Initialize();
    SettingsRegistry::Register(this, settings);
}

void FpsWidget::LoadSettings(SettingsDoc& doc, ToolboxIni* legacy)
{
    ToolboxWidget::LoadSettings(doc, legacy);
    doc.GetStruct(Name(), settings);
}

void FpsWidget::SaveSettings(SettingsDoc& doc)
{
    ToolboxWidget::SaveSettings(doc);
    doc.SetStruct(Name(), settings);
}

void FpsWidget::Draw(IDirect3DDevice9*)
{
    if (!visible || !GW::Map::GetIsMapLoaded()) return;

    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0, 0, 0, 0));
    ImGui::SetNextWindowSize(ImVec2(140.f, 60.f), ImGuiCond_FirstUseEver);
    if (ImGui::Begin(Name(), nullptr, GetWinFlags())) {
        const auto text = std::format("{:.0f} FPS", ImGui::GetIO().Framerate);
        ImGui::PushStyleColor(ImGuiCol_Text, settings.text_color);
        ImGui::PushFont(FontLoader::GetFont(), settings.text_size);
        ImGui::TextShadowed(text.c_str());
        ImGui::PopFont();
        ImGui::PopStyleColor();
    }
    ImGui::End();
    ImGui::PopStyleColor();
}

void FpsWidget::DrawSettingsInternal()
{
    ImGui::DragFloat("Text size", &settings.text_size, 1.f, FontLoader::text_size_min, FontLoader::text_size_max, "%.f");
    Colors::DrawSettingHueWheel("Text color", &settings.text_color.value);
}
