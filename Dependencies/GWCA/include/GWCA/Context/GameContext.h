#pragma once
#include <GWCA/Runtime.h>
#include <GWCA/Utilities/Export.h>

namespace GW {
    struct GameContext;
    GameContext* GetGameContext();

    struct Cinematic;
    struct MapContext;
    struct TextParser;
    struct CharContext;
    struct ItemContext;
    struct AgentContext;
    struct GuildContext;
    struct PartyContext;
    struct TradeContext;
    struct WorldContext;
    struct GadgetContext;
    struct AccountContext;
    struct EventContext;
    struct RandomContext;
    struct TimeContext;
    struct MsgContext;

    struct GameContext {
        /* +h0000 */ RandomContext* random; // 0x10 bytes: the random number generator's state
        /* +h0004 */ TimeContext* time; // 0x10 bytes
        /* +h0008 */ AgentContext* agent; // Most functions that access are prefixed with Agent.
        /* +h000C */ EventContext* event;
        /* +h0010 */ void* h0010;
        /* +h0014 */ MapContext* map; // Static object/collision data
        /* +h0018 */ TextParser *text_parser;
        /* +h001C */ void* h001C;
        /* +h0020 */ uint32_t some_number; // 0x30 for me at the moment.
        /* +h0024 */ MsgContext* msg; // 0x10 bytes: an array of the message layer
        /* +h0028 */ AccountContext* account;
        /* +h002C */ WorldContext* world; // Best name to fit it that I can think of.
        /* +h0030 */ Cinematic *cinematic;
        /* +h0034 */ void* h0034;
        /* +h0038 */ GadgetContext* gadget;
        /* +h003C */ GuildContext* guild;
        /* +h0040 */ ItemContext* items;
        /* +h0044 */ CharContext* character;
        /* +h0048 */ void* h0048;
        /* +h004C */ PartyContext* party;
        /* +h0050 */ void* h0050;
        /* +h0054 */ void* h0054;
        /* +h0058 */ TradeContext* trade;
    };
}

namespace GW {
    extern "C" GWCA_API GameContext* __cdecl GW_GetGameContext() noexcept;
}

#if !defined(GWCA_BUILD_EXPORTS)
namespace GW {
    inline GameContext* GetGameContext()
    {
        return GWCA_CALL_C(GW_GetGameContext);
    }
}
#endif
