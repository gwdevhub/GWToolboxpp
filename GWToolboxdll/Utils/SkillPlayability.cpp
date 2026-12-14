#include "stdafx.h"

#include <atomic>
#include <string>
#include <unordered_set>
#include <utility>
#include <vector>

#include <GWCA/Constants/Constants.h>
#include <GWCA/GameEntities/Skill.h>
#include <GWCA/Managers/SkillbarMgr.h>

#include <Modules/Resources.h>
#include <Utils/GuiUtils.h>
#include <Utils/SkillPlayability.h>

namespace {
    constexpr uint32_t kUnlockedSkills[] = {0xFFEFEFE6u, 0xEFFFFFFFu, 0xFFFFFF3Eu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFDu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFDFFFFu, 0x9BFDFFFFu, 0xFFFFFFC0u,
                                            0x3DFFFFFFu, 0x00000000u, 0x00000000u, 0x1C000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x58000000u, 0x8FFFFFBEu, 0xDFFFFF7Fu, 0xDC7FFFFDu, 0x3BFFF0EFu,
                                            0xEBFEFFFCu, 0xEFFDEFFFu, 0xFEFFE01Fu, 0xFC00003Fu, 0xF33F7FFFu, 0x7EF8FC6Bu, 0xEE000FEDu, 0x0563EF4Bu, 0x00000000u, 0xBA6FFD80u, 0xF1FFFFFEu, 0x003FFEBEu, 0x00000000u, 0xFFE00000u,
                                            0xFFFDDFFFu, 0xFFFFC07Fu, 0x000001FFu, 0xFE000000u, 0xDFAFFFDFu, 0xFFFFFF7Fu, 0xFFFFFFFFu, 0xFFFFBFFFu, 0x0000003Fu, 0xFFFFFFFEu, 0xFFF80001u, 0xFF80007Fu, 0xFFFBFF7Fu, 0x01FFFFFFu,
                                            0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0xFFFFFFDCu, 0x00000007u, 0x0FFFFFF0u, 0x00000000u, 0xFF800000u, 0x0000007Fu, 0xFFFFFC00u, 0x70000007u};

    constexpr uint16_t unassigned_title = 48;
    constexpr uint8_t unassigned_attribute = 51;

    std::vector<GW::Constants::SkillID> playable_skills;
    std::vector<bool> playable_lookup;
    std::atomic<bool> ready = false;

    bool IsPlaceholderName(const std::string& label)
    {
        return label == "..." || label == "REMOVE";
    }

    GuiUtils::EncString* EnglishName(const GW::Skill& skill)
    {
        return Resources::DecodeStringId(skill.name, GW::Constants::Language::English);
    }

    GuiUtils::EncString* EnglishDescription(const GW::Skill& skill)
    {
        return Resources::DecodeStringId(skill.description, GW::Constants::Language::English);
    }

    bool IsMonsterOnly(const GW::Skill& skill)
    {
        return EnglishDescription(skill)->string().find("(monster only)") != std::string::npos;
    }

    bool IsPlayerSkill(const GW::Skill& skill)
    {
        if (!skill.IsPlayable() || skill.IsPvP()) return false;
        if (skill.type == GW::Constants::SkillType::Disguise) return false;
        if (!skill.IsPvE() && !SkillPlayability::IsUnlockedSkill(skill.skill_id)) return false;
        const auto attribute = std::to_underlying(skill.attribute);
        const bool has_title_or_attribute = skill.title < unassigned_title
            || (attribute != unassigned_attribute && attribute <= std::to_underlying(GW::Constants::AttributeByte::Mysticism));
        const bool has_profession = std::to_underlying(skill.profession) != 0;
        return has_title_or_attribute || has_profession || skill.skill_id == GW::Constants::SkillID::Resurrection_Signet;
    }
}

namespace SkillPlayability {
    void Update()
    {
        if (ready) return;
        const auto count = GW::SkillbarMgr::GetSkillCount();
        if (count == 0) return;

        std::vector<GW::Constants::SkillID> candidates;
        bool names_pending = false;
        for (uint32_t id = 1; id < count; id++) {
            const auto skill_id = static_cast<GW::Constants::SkillID>(id);
            const auto* skill = GW::SkillbarMgr::GetSkillConstantData(skill_id);
            if (!skill || !IsPlayerSkill(*skill)) continue;
            candidates.push_back(skill_id);
            auto* name = EnglishName(*skill);
            if (name->string().empty() && name->IsDecoding()) names_pending = true;
            auto* description = EnglishDescription(*skill);
            if (description->string().empty() && description->IsDecoding()) names_pending = true;
        }
        if (names_pending) return;

        std::unordered_set<std::string> seen_names;
        std::vector<GW::Constants::SkillID> playable;
        std::vector<bool> lookup(count, false);
        for (const auto skill_id : candidates) {
            const auto* skill = GW::SkillbarMgr::GetSkillConstantData(skill_id);
            const auto& label = EnglishName(*skill)->string();
            if (label.empty() || IsPlaceholderName(label) || IsMonsterOnly(*skill)) continue;
            if (!seen_names.insert(label).second) continue;
            playable.push_back(skill_id);
            lookup[std::to_underlying(skill_id)] = true;
        }
        playable_skills = std::move(playable);
        playable_lookup = std::move(lookup);
        ready = true;
    }

    bool IsUnlockedSkill(const GW::Constants::SkillID skill_id)
    {
        const auto id = std::to_underlying(skill_id);
        const auto idx = id / 32;
        if (idx >= std::size(kUnlockedSkills)) return false;
        return (kUnlockedSkills[idx] & (1u << (id % 32))) != 0;
    }

    bool IsReady()
    {
        return ready;
    }

    bool IsPlayable(const GW::Constants::SkillID skill_id)
    {
        const auto index = std::to_underlying(skill_id);
        return index < playable_lookup.size() && playable_lookup[index];
    }

    const std::vector<GW::Constants::SkillID>& PlayableSkills()
    {
        return playable_skills;
    }
}
