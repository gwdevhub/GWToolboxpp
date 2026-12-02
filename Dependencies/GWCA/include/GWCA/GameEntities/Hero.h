#pragma once

#include <GWCA/GameContainers/Array.h>
#include <GWCA/GameContainers/GamePos.h>
#include <GWCA/GameEntities/Item.h>

namespace GW {
    typedef uint32_t AgentID;

    namespace Constants {
        enum HeroID : uint32_t;
        enum class Profession : uint32_t;
        enum class SkillID : uint32_t;
    }

    enum class HeroBehavior : uint32_t {
        Fight, Guard, AvoidCombat
    };

    struct HeroFlag { // total: 0x20/36
        /* +h0000 */ GW::Constants::HeroID hero_id;
        /* +h0004 */ AgentID  agent_id;
        /* +h0008 */ uint32_t inventory_id;
        /* +h000C */ HeroBehavior hero_behavior;
        /* +h0010 */ Vec2f flag;
        /* +h0018 */ uint32_t flag_plane; // The plane of flag
        /* +h001C */ uint32_t h001c;
        /* +h0020 */ AgentID locked_target_id;
    };
    static_assert(sizeof(HeroFlag) == 0x24, "struct HeroFlag has incorrect size");

    struct HeroInfo { // total: 0x9C/156
        /* +h0000 */ GW::Constants::HeroID hero_id;
        /* +h0004 */ uint32_t agent_id;
        /* +h0008 */ uint32_t level;
        /* +h000C */ GW::Constants::Profession primary;
        /* +h0010 */ GW::Constants::Profession secondary;
        /* +h0014 */ uint32_t hero_file_id;
        /* +h0018 */ uint32_t model_file_id;
        /* +h001C */ uint32_t h001C;
        /* +h0020 */ uint32_t skill_count;
        /* +h0024 */ GW::Constants::SkillID skills[8];
        /* +h0044 */ uint32_t flags;
        /* +h0048 */ uint32_t appearance_bitmap; // If hero is mercenary, this is the same type as GW::Player->appearance_bitmap. If hero isn't merc, this is empty.
        /* +h004C */ CompositeModel chestpiece;
        /* +h0050 */ CompositeModel leggings;
        /* +h0054 */ CompositeModel headpiece;
        /* +h0058 */ CompositeModel boots;
        /* +h005C */ CompositeModel gloves;
        /* +h0060 */ CompositeDye chestpiece_dye;
        /* +h0064 */ CompositeDye leggings_dye;
        /* +h0068 */ CompositeDye headpiece_dye;
        /* +h006C */ CompositeDye boots_dye;
        /* +h0070 */ CompositeDye gloves_dye;
        /* +h0074 */ wchar_t name[20];
    };
    static_assert(sizeof(HeroInfo) == 0x9C, "struct HeroInfo has incorrect size");

    struct HeroConstData { // total: 0x18/24
        /* +h0000 */ uint32_t h0000;
        /* +h0004 */ uint32_t unlock_cost; // What the unlock vendor asks for the hero
        /* +h0008 */ uint32_t h0008;
        /* +h000C */ uint32_t name_id;
        /* +h0010 */ uint32_t h0010;
        /* +h0014 */ uint32_t description_id;
    };
    static_assert(sizeof(HeroConstData) == 0x18, "struct HeroConstData has incorrect size");

    typedef Array<HeroFlag> HeroFlagArray;
    typedef Array<HeroInfo> HeroInfoArray;
}
