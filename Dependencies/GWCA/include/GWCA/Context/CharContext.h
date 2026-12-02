#pragma once
#include <GWCA/Runtime.h>

#include <GWCA/GameContainers/Array.h>
#include <GWCA/GameContainers/List.h>
#include <GWCA/GameContainers/Hash.h>

#include <GWCA/Utilities/Export.h>

namespace GW {
    namespace Constants {
        enum class Language;
        enum class MapID : uint32_t;
        enum class InstanceType;
    }
    struct CharContext;
    CharContext* GetCharContext();

    struct ObserverMatch;

    struct ProgressBarContext {
        int32_t pips; //0x0000
        uint8_t color[4]; //0x0004  RGBA
        uint8_t background[4]; //0x0008 RGBA
        wchar_t* name_str_enc; //0x000C ? it is encoded string but it being name is a guess
        wchar_t* tooltop_str_enc; //0x0010 ? it is encoded string but it being the tooltip description is a guess
        Array<void*> sort_order; //0x0014 ? sort_order referenced in elements
        float progress_rate; //0x0024 ?
        float progress; //0x0028
        TLink<ProgressBarContext> next; //0x002C
        void* N000024BD; //0x0034 texture information (DXT1 referenced)
        char pad_0038[8]; //0x0038
    };
    static_assert(sizeof(ProgressBarContext) == 0x40);

    struct TeamAccountInfo;
    struct TeamGuildInfo;

    // A party of a match, as the server announced it.
    struct TeamInfo {
        /* +h0000 */ uint32_t team;
        /* +h0004 */ uint32_t party;
        /* +h0008 */ uint32_t flags; // 0x1 = account_info names the party, 0x2 = guild_info names it, 0x4 = guild_info holds its cape
        /* +h000C */ uint32_t color;
        /* +h0010 */ uint32_t territory;
        /* +h0014 */ wchar_t name[20];
        /* +h003C */ TeamAccountInfo* account_info; // 0x40 bytes: rank, rating and name of the party's account
        /* +h0040 */ TeamGuildInfo* guild_info; // 0x80 bytes: rank, rating, cape, name and tag of the party's guild
        /* +h0044 */ uint32_t h0044[2];
        /* +h004C */ THashLink<TeamInfo> link;
    };
    static_assert(sizeof(TeamInfo) == 0x60, "struct TeamInfo has incorrect size");

    struct CharContext { // total: 0x444
        /* +h0000 */ Array<void*> h0000;
        /* +h0010 */ uint32_t h0010;
        /* +h0014 */ Array<void*> h0014;
        /* +h0024 */ uint32_t h0024[4];
        /* +h0034 */ Array<void*> h0034;
        /* +h0044 */ Array<void*> h0044;
        /* +h0054 */ uint32_t h0054[4]; // load head variables
        /* +h0064 */ uint32_t player_uuid[4]; // uuid
        /* +h0074 */ wchar_t player_name[0x14];
        /* +h009C */ uint32_t h009C;
        /* +h00A0 */ CBaseHash config_options[3]; // The options the server configures the client with: floats, strings and unsigned numbers, one table each
        /* +h010C */ uint32_t h010C[33];
        /* +h0190 */ uint32_t world_flags;
        /* +h0194 */ uint32_t token1; // world id
        /* +h0198 */ GW::Constants::MapID map_id;
        /* +h019C */ uint32_t is_explorable;
        /* +h01A0 */ uint8_t host[0x18];
        /* +h01B8 */ uint32_t token2; // player id
        /* +h01BC */ uint32_t h01BC[27];
        /* +h0228 */ uint32_t h0228;
        /* +h022C */ uint32_t district_number;
        /* +h0230 */ GW::Constants::Language language;
        /* +h0234 */ GW::Constants::MapID observe_map_id;
        /* +h0238 */ GW::Constants::MapID current_map_id;
        /* +h023C */ Constants::InstanceType observe_map_type;
        /* +h0240 */ Constants::InstanceType current_map_type;
        /* +h0244 */ uint32_t h0244[5];
        /* +h0258 */ Array<ObserverMatch*> observer_matches;
        /* +h0268 */ uint32_t h0268[17];
        /* +h02AC */ uint32_t player_flags; // 0x10 = the player observes the match; 0x1, 0x4 and 0x8 are access rights the server gives
        /* +h02B0 */ uint32_t player_number;
        /* +h02B4 */ char h02B4[148]; //
        /* +h0348 */ Array<ProgressBarContext> progress_bars; //
        /* +h0358 */ TList<ProgressBarContext> progress_bar_list; //  sorted list, unsure what the sort order is
        /* +h0364 */ uint32_t h0364[5];
        /* +h0378 */ int64_t server_time_offset; // The server's time minus the client's, taken as a map is entered
        /* +h0380 */ uint32_t h0380[6];
        /* +h0398 */ uint32_t team_count; // How many TeamInfo there are
        /* +h039C */ Array<TeamInfo*> teams; // By party
        /* +h03AC */ THash<TeamInfo> teams_by_team; // The same TeamInfo, hashed by team: FindNext gives a team's other parties
        /* +h03D0 */ wchar_t player_email[0x40];
    };
    static_assert(sizeof(CharContext) == 0x450, "struct CharContext has incorrect size");
}

namespace GW {
    extern "C" GWCA_API CharContext* __cdecl GW_GetCharContext() noexcept;
}

#if !defined(GWCA_BUILD_EXPORTS)
namespace GW {
    inline CharContext* GetCharContext()
    {
        return GWCA_CALL_C(GW_GetCharContext);
    }
}
#endif
