#pragma once

#include <cstdint>
#include <vector>

#include <GWCA/Constants/Skills.h>
#include <GWCA/GameEntities/Skill.h>

enum SkillPickerFlags : uint32_t {
    SkillPickerFlags_None = 0,
    SkillPickerFlags_NoSelectedCount = 1 << 0,
};

namespace SkillPicker {
    bool MultiSelect(const char* label, std::vector<GW::Constants::SkillID>& selected, const char* empty_preview, SkillPickerFlags flags = SkillPickerFlags_None);
}
