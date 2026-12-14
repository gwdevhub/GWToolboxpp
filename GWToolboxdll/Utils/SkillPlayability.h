#pragma once

#include <vector>

#include <GWCA/Constants/Skills.h>

namespace SkillPlayability {
    void Update();
    bool IsUnlockedSkill(GW::Constants::SkillID skill_id);
    bool IsReady();
    bool IsPlayable(GW::Constants::SkillID skill_id);
    const std::vector<GW::Constants::SkillID>& PlayableSkills();
}
