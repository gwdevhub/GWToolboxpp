#pragma once

#include <vector>

#include <GWCA/Constants/Skills.h>
#include <GWCA/GameEntities/Skill.h>

namespace SkillPicker {
    bool MultiSelect(const char* label, std::vector<GW::Constants::SkillID>& selected, const char* empty_preview);
}
