#pragma once
#include <GWCA/Runtime.h>

#include <GWCA/GameContainers/Array.h>
#include <GWCA/GameContainers/PrioQ.h>
#include <GWCA/Utilities/Export.h>

namespace GW {
    struct AgentContext;
    AgentContext* GetAgentContext();

    struct AgentMovement;
    struct Agent;
    typedef uint32_t AgentID;

    // The base of an object that waits in server_timers or instance_timers.
    struct AgentTimer {
        /* +h0000 */ uint32_t* vtable;
        /* +h0004 */ PrioQ<AgentTimer*>* queue; // null while the timer waits in no queue
        /* +h0008 */ uint32_t queue_index;
        /* +h000C */ uint32_t target_time; // on the queue's clock, in ms
    };
    static_assert(sizeof(AgentTimer) == 0x10, "struct AgentTimer has incorrect size");

    // A notice the agent engine queues for an agent's owner; the owner's callback is given a pointer to `type`.
    struct AgentNotify {
        /* +h0000 */ uint32_t type; // 1: the agent is destroyed once its owner has been told
        /* +h0004 */ AgentID agent_id;
        /* +h0008 */ uint32_t agent_def;
        /* +h000C */ void* param; // the agent's AgentSummaryInfo::extra_info_sub
        /* +h0010 */ AgentID other_agent_id; // 0 when the notice names one agent
        /* +h0014 */ uint32_t other_agent_def;
        /* +h0018 */ void* other_param;
        /* +h001C */ uint32_t value;
    };
    static_assert(sizeof(AgentNotify) == 0x20, "struct AgentNotify has incorrect size");

    typedef void(__cdecl* AgentNotifyCallback)(const AgentNotify* notify);

    struct AgentQueuedNotify {
        /* +h0000 */ AgentNotifyCallback callback;
        /* +h0004 */ AgentNotify notify;
    };
    static_assert(sizeof(AgentQueuedNotify) == 0x24, "struct AgentQueuedNotify has incorrect size");

    // What the owner of a kind of agent ("agent def", 1 to 8) registered with the agent engine.
    struct AgentDef {
        /* +h0000 */ void* class_factory; // called for each new agent of the kind: gives the agent's notify callback and its parameter
        /* +h0004 */ uint32_t h0004;
        /* +h0008 */ uint32_t h0008;
    };
    static_assert(sizeof(AgentDef) == 0xC, "struct AgentDef has incorrect size");

    // By agent id: where the agent engine sends an agent's notices.
    struct AgentSummaryInfo {
        struct AgentSummaryInfoSub {
            /* +h0000 */ uint32_t h0000;
            /* +h0004 */ uint32_t h0004;
            /* +h0008 */ uint32_t gadget_id;
            /* +h000C */ uint32_t h000C;
            /* +h0010 */ wchar_t * gadget_name_enc;
            /* +h0014 */ uint32_t h0014;
            /* +h0018 */ uint32_t composite_agent_id; // 0x30000000 | player_id, 0x20000000 | npc_id etc
        };

        /* +h0000 */ uint32_t notify_time; // the engine's clock at the agent's creation, pushed past it by each notice sent
        /* +h0004 */ AgentNotifyCallback notify_callback;
        /* +h0008 */ AgentSummaryInfoSub* extra_info_sub; // the parameter the agent's owner gave with the callback
    };
    static_assert(sizeof(AgentSummaryInfo) == 0xC, "struct AgentSummaryInfo has incorrect size");

    struct AgentContext {
        /* +h0000 */ Array<void *> h0000;
        /* +h0010 */ uint32_t api_clearing; // above 0 while the engine destroys every agent
        /* +h0014 */ uint32_t h0014;
        /* +h0018 */ AgentDef agent_defs[9]; // by agent def; 0 is never registered
        /* +h0084 */ Array<void *> h0084;
        /* +h0094 */ uint32_t notify_queue_index; // which of notify_queues is being filled; from here to notify_queues: the engine's notify queue
        /* +h0098 */ Array<AgentSummaryInfo> agent_summary_info; // by agent id
        /* +h00A8 */ Array<AgentQueuedNotify> notify_queues[2];
        /* +h00C8 */ uint32_t rand1; // Number seems to be randomized quite a bit o.o seems to be accessed by textparser.cpp
        /* +h00CC */ uint32_t rand2;
        /* +h00D0 */ uint32_t update_dispatched_offset; // how far into update_queue the engine has applied
        /* +h00D4 */ uint32_t h00D4; // 0 when the update queue is empty
        /* +h00D8 */ Array<uint8_t> update_queue; // the server's agent updates not applied yet, as messages
        /* +h00E8 */ Array<AgentMovement *> agent_movement; // By agent id: the agents of the world as the server last sent it
        /* +h00F8 */ Array<void *> h00F8;
        /* +h0108 */ uint32_t h0108[8];
        /* +h0128 */ uint32_t server_timers_running; // 1 while server_timers is being advanced
        /* +h012C */ uint32_t h012C[2];
        /* +h0134 */ PrioQ<AgentTimer*> server_timers; // the timed events of the agents of this world, the next one first
        /* +h0148 */ uint32_t server_timer; // Clock in ms of the world as the server last sent it; instance_timer below is the drawn world's and follows it
        /* +h014C */ Array<AgentMovement *> agent_array1; // By agent id: the same agents in the world that is drawn, whose clock is instance_timer
        /* +h015C */ Array<void *> agent_async_movement;
        /* +h016C */ uint32_t h016C[8];
        /* +h018C */ uint32_t instance_timers_running;
        /* +h0190 */ uint32_t h0190[2];
        /* +h0198 */ PrioQ<AgentTimer*> instance_timers; // the same for the world that is drawn
        /* +h01AC */ uint32_t instance_timer;
        //... more but meh
    };
}

namespace GW {
    extern "C" GWCA_API AgentContext* __cdecl GW_GetAgentContext() noexcept;
}

#if !defined(GWCA_BUILD_EXPORTS)
namespace GW {
    inline AgentContext* GetAgentContext()
    {
        return GWCA_CALL_C(GW_GetAgentContext);
    }
}
#endif
