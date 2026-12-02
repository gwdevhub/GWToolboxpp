#pragma once

#include <GWCA/GameContainers/Array.h>
#include <GWCA/GameEntities/NPC.h>

namespace GW {
    typedef uint32_t PlayerID;

    struct Player { // total: 0x4C/76
        /* +h0000 */ uint32_t agent_id;
        // From here to level the fields are those of NPC, in its order: the client reads either through one accessor.
        /* +h0004 */ uint32_t model_file_id;
        /* +h0008 */ uint32_t skin_file_id;
        /* +h000C */ CharAdjustment visual_adjustment;
        /* +h0010 */ uint32_t appearance_bitmap;
        /* +h0014 */ uint32_t flags; // Bitwise field
        /* +h0018 */ uint32_t primary;
        /* +h001C */ uint32_t secondary;
        /* +h0020 */ uint32_t level;
        /* +h0024 */ wchar_t *name_enc;
        /* +h0028 */ wchar_t *name;
        /* +h002C */ uint32_t party_leader_player_number;
        /* +h0030 */ uint32_t active_title_tier;
        /* +h0034 */ uint32_t reforged_or_dhuums_flags;
        /* +h0038 */ uint32_t player_number;
        /* +h003C */ uint32_t party_size;
        /* +h0040 */ Array<void*> h0040;
        
        inline bool IsPvP() {
            return (flags & 0x800) != 0;
        }

    };
    static_assert(sizeof(Player) == 0x50, "struct Player has incorrect size");

    typedef Array<Player> PlayerArray;
}
