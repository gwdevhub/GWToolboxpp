#pragma once
#include <GWCA/Runtime.h>

#include <GWCA/GameContainers/List.h>
#include <GWCA/GameContainers/Array.h>
#include <GWCA/GameContainers/GamePos.h>
#include <GWCA/Constants/Constants.h>

#include <GWCA/GameEntities/Item.h>
#include <GWCA/GameEntities/NPC.h>
#include <GWCA/Utilities/Export.h>
#include <GWCA/Utilities/Macros.h>

namespace GW {
    typedef uint32_t AgentID;
    typedef uint32_t PlayerNumber;
    typedef uint32_t ItemID;
    
    namespace Constants {
        enum class Allegiance : uint8_t;
    }

    struct Vec3f;
    struct GamePos;

    struct AgentEffect;

    // A model linked to an agent's own, in AgentLiving::visible_effects.
    struct VisibleEffect {
        /* +h0000 */ uint32_t link_type; // Picks where on the body it hangs: enchantment = 1, weapon spell = 9
        /* +h0004 */ Constants::EffectID id;
        /* +h0008 */ uint32_t has_ended; //effect no longer active, effect ending animation plays.
        /* +h000C */ uint32_t model_handles[2]; // HModel handles; the second for link types 4, 5 and 7 only
        /* +h0014 */ TLink<VisibleEffect> link;
    };
    static_assert(sizeof(VisibleEffect) == 0x1C, "struct VisibleEffect has incorrect size");

    typedef TList<VisibleEffect> VisibleEffectList;

    struct NPCEquipment;
    struct EquipmentVTable {
        void(__fastcall* Destroy)(NPCEquipment* this_ptr);
        void(__fastcall* GetItemClassFlags)(NPCEquipment* this_ptr, uint32_t edx, uint32_t slot);
        void(__fastcall* EquipItem)(NPCEquipment* this_ptr, uint32_t edx, uint32_t slot);
        void(__fastcall* LoadModelMaybe)(NPCEquipment* this_ptr, uint32_t edx, uint32_t slot);
        void(__fastcall* RemoveItem)(NPCEquipment* this_ptr, uint32_t edx, uint32_t slot);
        void(__fastcall* RefreshModelMaybe)(NPCEquipment* this_ptr);
        bool(__fastcall* ModelRelatedBooleanCheck)(NPCEquipment* this_ptr);
        uint32_t(__fastcall* GetType)(NPCEquipment* this_ptr);
    };
    // Courtesy of DerMonech14
    struct NPCEquipment {
        /* +h0000 */ EquipmentVTable* vtable;
        /* +h0004 */ uint32_t h0004;            // always 2 ?
        /* +h0008 */ void* model_handle;            // HModel handle of the body the items are put on
        /* +h000C */ uint32_t links_to_update;  // One bit per link model below that must be rebuilt
        /* +h0010 */ uint32_t link_model_handles[4]; // HModel handles of the items linked to the body, in the order of the four maps below
        /* +h0020 */ uint8_t left_hand_map;     // Weapon1     None = 9, Bow = 0, Hammer = 0, Focus = 1, Daggers = 0, Scythe = 0
        /* +h0021 */ uint8_t right_hand_map;    // Weapon2     None = 9, Sword = 0, Spear = 0, Staff = 0, Daggers = 0, Axe = 0, Zepter = 0, Bundle
        /* +h0022 */ uint8_t head_map;          // Head        None = 9, Headpiece Ele = 4
        /* +h0023 */ uint8_t shield_map;        // Shield      None = 9, Shield = 1
        union {
            /* +h0024 */ ItemData items[9];
            struct {
                /* +h0024 */ ItemData weapon;
                /* +h0034 */ ItemData offhand;
                /* +h0044 */ ItemData chest;
                /* +h0054 */ ItemData legs;
                /* +h0064 */ ItemData head;
                /* +h0074 */ ItemData feet;
                /* +h0084 */ ItemData hands;
                /* +h0094 */ ItemData costume_body;
                /* +h00A4 */ ItemData costume_head;
            };
        };
        union {
            /* +h00B4 */ ItemID item_ids[9];
            struct {
                /* +h00B4 */ ItemID item_id_weapon;
                /* +h00B8 */ ItemID item_id_offhand;
                /* +h00BC */ ItemID item_id_chest;
                /* +h00C0 */ ItemID item_id_legs;
                /* +h00C4 */ ItemID item_id_head;
                /* +h00C8 */ ItemID item_id_feet;
                /* +h00CC */ ItemID item_id_hands;
                /* +h00D0 */ ItemID item_id_costume_body;
                /* +h00D4 */ ItemID item_id_costume_head;
            };
        };
        /* +h00D8 */ uint32_t costume_pieces[9]; // Per slot, what the costume worn shows there; 0 = nothing
        /* +h00FC */ TLink<NPCEquipment> links[2]; // In the client's list of equipments and in its list of those with a link model to rebuild

        // These three call through the game's vtable (see Source/Agent.cpp) -- kept
        // out of line so the wasm table-adoption dance stays an implementation
        // detail rather than something every caller's translation unit compiles.
        uint32_t GetType();
        bool RedrawEquipmentSlot(uint32_t slot);
        bool UndrawEquipmentSlot(uint32_t slot);
    };
    static_assert(sizeof(NPCEquipment) == 0x10C);

    struct PlayerEquipment : NPCEquipment {
        /* +h010C */ uint32_t appearance;    // The player's packed appearance
        /* +h0110 */ uint32_t h0110[0xB2];   // Sixteen components of 0x14 bytes, then tables not mapped
        /* +h03D8 */ uint32_t equipment_flags; // Equipment redraw flags (0xFFFFFFFF = needs draw, 0x00000000 = fully drawn)
        /* +h03DC */ uint32_t h03DC;         // Initialized to 0
        /* +h03E0 */ uint32_t visibility_flags; // Equipment visibility flags (0xFFFFFFFF initial)
        /* +h03E4 */ uint32_t create_flags;  // Given at creation; bits 0x1 and 0x2 pick the model files
        /* +h03E8 */ uint32_t profession;    // These four are read from appearance and the creation's parameters
        /* +h03EC */ uint32_t resolution;
        /* +h03F0 */ uint32_t race;
        /* +h03F4 */ uint32_t sex;

        // Check if any equipment is waiting for redraw (any bits set)
        inline bool PendingRedraw() {
            return equipment_flags != 0;
        }

        // Check if equipment needs initial draw (all bits set)
        inline bool PendingFirstDraw() {
            return equipment_flags == 0xFFFFFFFF;
        }

        // Check if equipment is fully drawn (all bits cleared)
        inline bool IsFullyDrawn() {
            return equipment_flags == 0;
        }
    };
    static_assert(sizeof(PlayerEquipment) == 0x3F8);


    // The first fields of the agent's AgentCharData.
    struct TagInfo {
        /* +h0000 */ uint16_t guild_id;
        /* +h0002 */ uint8_t primary;
        /* +h0003 */ uint8_t secondary;
        /* +h0004 */ uint8_t level;
        /* +h0005 */ uint8_t team_id;
        // ...
    };

    struct AgentItem;
    struct AgentGadget;
    struct AgentLiving;

	// Bits in GW::Agent::name_properties, which AvAgent.cpp recomputes name tag visibility from.
	enum NameTagFlags : uint32_t {
		// In the mouse pick list; cleared wholesale whenever that list is rebuilt.
		NameTagFlags_Picked = 0x8,
		// Moused-over agent: underlines the tag, glows the model, draws the selection decal.
		NameTagFlags_Highlighted = 0x10,
		// Within name tag draw distance (1500 gwinches from the camera).
		NameTagFlags_InRange = 0x20,
		// The evaluated target - manual target, else auto target.
		NameTagFlags_EvaluatedTarget = 0x80,
		// The manual target, while a different auto target exists.
		NameTagFlags_ManualTarget = 0x100,
		// Name tags globally suppressed (cutscenes, /hideui); refcounted by the client.
		NameTagFlags_Suppressed = 0x200,
		// Agent::type passes the persistent filter from the Guild Wars name tag options.
		NameTagFlags_PassesFilter = 0x400,
		// Dropped item reserved for another player, so it never gets a distance-based tag.
		NameTagFlags_NotOwnedByPlayer = 0x800,
		// Agent::type passes the transient filter, bound to the "show item names" key.
		NameTagFlags_PassesTransientFilter = 0x1000,
		// Name tag disabled for this agent regardless of any filter.
		NameTagFlags_Disabled = 0x20000
	};

    struct Agent {
        /* +h0000 */ uint32_t* vtable;
        /* +h0004 */ uint32_t h0004; // Internal; TList offset field (8) of a list whose TLink is h0008 and h000C[0].
        /* +h0008 */ uint32_t h0008;
        /* +h000C */ uint32_t h000C[2];
        /* +h0014 */ uint32_t timer; // Agent Instance Timer (in Frames)
        /* +h0018 */ uint32_t timer2;
        /* +h001C */ TLink<Agent> link;
        /* +h0024 */ TLink<Agent> link2;
        /* +h002C */ AgentID agent_id;
        /* +h0030 */ float z; // Z coord in float
        /* +h0034 */ float width1;  // Width of the model's box
        /* +h0038 */ float height1; // Height of the model's box
        /* +h003C */ float width2;  // Width of the model's box (same as 1)
        /* +h0040 */ float height2; // Height of the model's box (same as 1)
        /* +h0044 */ float width3;  // Width of the model's box (usually same as 1)
        /* +h0048 */ float height3; // Height of the model's box (usually same as 1)
        /* +h004C */ float rotation_angle; // Rotation in radians from East (-pi to pi)
        /* +h0050 */ float rotation_cos; // cosine of rotation
        /* +h0054 */ float rotation_sin; // sine of rotation
        /* +h0058 */ NameTagFlags name_properties; // Bitmap basically telling what the agent is
        /* +h005C */ uint32_t ground;
        /* +h0060 */ uint32_t model_handle; // HModel handle of the model drawn for the agent
        /* +h0064 */ Vec3f terrain_normal;
        /* +h0070 */ uint8_t  opacity; // What the model is drawn with, 0 to 255: target_opacity less the fade of the distance
        /* +h0071 */ uint8_t  target_opacity;
        /* +h0072 */ uint8_t  h0072[2];
        union {
            struct {
        /* +h0074 */ float x;
        /* +h0078 */ float y;
        /* +h007C */ uint32_t plane;
            };
        /* +h0074 */ GamePos pos;          
        };
        /* +h0080 */ uint8_t h0080[4];
        /* +h0084 */ float name_tag_x; // Exactly the same as X above
        /* +h0088 */ float name_tag_y; // Exactly the same as Y above
        /* +h008C */ float name_tag_z; // Z coord in float
        /* +h0090 */ uint16_t visual_effects; // Number of Visual Effects of Agent (Skills, Weapons); 1 = Always set;
        /* +h0092 */ uint16_t h0092;
        /* +h0094 */ float scale; // Scale of the model
        /* +h0098 */ uint32_t selection_overlay; // Handle of the ring drawn under the agent while it is hovered or targeted, else 0
        /* +h009C */ uint32_t type; // Livings = 0xDB, Gadgets = 0x200, Items = 0x400.
        union {
            struct {
        /* +h00A0 */ float move_x; //If moving, how much on the X axis per second
        /* +h00A4 */ float move_y; //If moving, how much on the Y axis per second
            };
        /* +h00A0 */ Vec2f velocity;
        };
        /* +h00A8 */ float move_z; // The velocity's third component: the client only ever stores 0
        // rotation_cos2, rotation_sin2 and forward_z are the model's forward vector: the rotation, tilted when the model lies on the terrain.
        /* +h00AC */ float rotation_cos2; // same as cosine above
        /* +h00B0 */ float rotation_sin2; // same as sine above
        /* +h00B4 */ float forward_z;
        /* +h00B8 */ Vec3f up; // The model's up vector: (0, 0, -1) when upright, else along the terrain's normal

        // Agent Type Bitmasks.
        inline bool GetIsItemType()        const { return (type & 0x400) != 0; }
        inline bool GetIsGadgetType()      const { return (type & 0x200) != 0; }
        inline bool GetIsLivingType()      const { return (type & 0xDB)  != 0; }

        inline AgentItem*   GetAsAgentItem();
        inline AgentGadget* GetAsAgentGadget();
        inline AgentLiving* GetAsAgentLiving();

        inline const AgentItem*   GetAsAgentItem() const;
        inline const AgentGadget* GetAsAgentGadget() const;
        inline const AgentLiving* GetAsAgentLiving() const;
    };

    struct AgentItem : public Agent { // total: 0xD4/212
        /* +h00C4 */ AgentID owner;
        /* +h00C8 */ ItemID item_id;
        /* +h00CC */ uint32_t appear_effect_handle; // HModel handle of the effect linked to the item's model while it appears, 0 after
        /* +h00D0 */ uint32_t extra_type; // The client's own code stores an HModel handle here, made at the item's place.
    };
    static_assert(sizeof(AgentItem) == 212, "struct AgentItem has incorrect size");
    static_assert(GWCA_OFFSETOF(AgentItem, owner) == 0xC4, "struct AgentItem offsets are incorrect");

    struct AgentGadget : public Agent { // total: 0xE4/228
        // The client's constructor makes +h00C4 a TList's offset field (0xC) and +h00C8, +h00CC its TLink.
        /* +h00C4 */ uint32_t h00C4;
        /* +h00C8 */ uint32_t h00C8;
        /* +h00CC */ uint32_t extra_type;
        /* +h00D0 */ uint32_t gadget_id;
        /* +h00D4 */ uint32_t gadget_flags; // GadgetInfo::flags of gadget_id
        /* +h00D8 */ uint32_t h00D8[3]; // Internal; a second TList: its offset field (0x10), then its TLink.
    };
    static_assert(sizeof(AgentGadget) == 228, "struct AgentGadget has incorrect size");
    static_assert(GWCA_OFFSETOF(AgentGadget, h00C4) == 0xC4, "struct AgentGadget offsets are incorrect");

    // Internal engine-only action-queue node: one per skill/attack state change (activated, stopped,
    // interrupted, cast started, knocked down...) from StoC GenericValue/GenericValueTarget packets, drained
    // to broadcast the matching kAgentSkill* UI message. GenericValueID::interrupted (35) does NOT queue one
    // of these (it only drives a cosmetic flash), so this queue can't distinguish a real interrupt from a
    // self-cancel - hook the raw StoC packet for that. Layout unknown beyond the linkage below; opaque/internal.
    struct ActionChar;

    // A node of AgentLiving::sounds.
    struct AgentSound {
        /* +h0000 */ uint32_t sound_handle; // HSound
        /* +h0004 */ TLink<AgentSound> link;
    };
    static_assert(sizeof(AgentSound) == 0xC, "struct AgentSound has incorrect size");

    // The values of AgentLiving::animation that are identified.
    enum class AgentAnimation : uint32_t {
        Sit = 1,
        Idle = 2,
        IdleInCombat = 3,
        IdleFidget = 6,
        IdleInCombatFidget = 7,
        SitDown = 10,
        StandUp = 11,
        Emote = 12,
        EmoteLoop = 13,
        Walk = 17,
        MoveBackward = 18,
        RunInCombat = 21,
        Run = 24,
        MoveCrippled = 29,
        KnockDownFall = 56,
        KnockDownLie = 57,
        KnockDownRise = 58,
        Dead = 61,
        Die = 62
    };

    struct AgentLiving : public Agent { // total: 0x1C4/452
        // +h00C4/+h00C8/+h00CC: for Livings, repurposed as a GW::TList<ActionChar> (offset + TLink) queuing
        // not-yet-processed ActionChar events. +h00D0/+h00D4[0,1]: a second TList recycling drained nodes
        // back to their pool (model_state bit 0x400 flags it non-empty).
        /* +h00C4 */ AgentID owner; // AgentItem only; TList offset field for Livings (see above).
        /* +h00C8 */ TLink<ActionChar> action_queue; // Internal; next_node low bit set = empty.
        /* +h00D0 */ uint32_t h00D0; // Internal; TList offset field for action_queue_recycle.
        /* +h00D4 */ TLink<ActionChar> action_queue_recycle; // Internal; see above.
        /* +h00DC */ uint32_t animation; // The AgentAnimation (63 values) the playing clip was started for.
        /* +h00E0 */ float animation_scale; // Speed scale of the playing clip: its length over the duration asked for.
        /* +h00E4 */ uint32_t animation_table; // The model's entry in the client's table of animation sets
        /* +h00E8 */ uint32_t transmog_animation_table; // The same for transmog_npc_id's model, else 0
        /* +h00EC */ float weapon_attack_speed; // The base attack speed in float of last attacks weapon. 1.33 = axe, sWORD, daggers etc.
        /* +h00F0 */ float attack_speed_modifier; // Attack speed modifier of the last attack. 0.67 = 33% increase (1-.33)
        // NB: h00F4 is actually a composite uint32_t that the game uses to EITHER get the player model info or npc model info
        /* +h00F4 */ uint16_t player_number; // Selfexplanatory. All non-players have identifiers for their type. Two of the same mob = same number
        /* +h00F6 */ uint16_t agent_model_type; // Player = 0x3000, NPC = 0x2000
        /* +h00F8 */ uint32_t transmog_npc_id; // Actually, it's 0x20000000 | npc_id, It's not defined for npc, minipet, etc...
        /* +h00FC */ NPCEquipment** equip;
        /* +h0100 */ NPCEquipment** transmog_equip; // The equipment made for transmog_npc_id's model, null when there is none
        /* +h0104 */ uint32_t h0104; // 2 at creation, then 0 or 1; the equipment is reset when it changes
        /* +h0108 */ TagInfo* tags; // struct { uint16_t guild_id, uint8_t primary, uint8_t secondary, uint16_t level
        /* +h010C */ uint16_t  guild_id;
        /* +h010E */ GW::Constants::ProfessionByte  primary; // Primary profession 0-10 (None,W,R,Mo,N,Me,E,A,Rt,P,D)
        /* +h010F */ GW::Constants::ProfessionByte  secondary; // Secondary profession 0-10 (None,W,R,Mo,N,Me,E,A,Rt,P,D)
        /* +h0110 */ uint8_t  level; // Duh!
        /* +h0111 */ uint8_t  team_id; // 0=None, 1=Blue, 2=Red, 3=Yellow
        /* +h0112 */ uint8_t  h0112[2];
        /* +h0114 */ float energy_cap_regen; // Change of energy_cap a second
        /* +h0118 */ float energy_regen;
        /* +h011C */ float energy_cap; // The energy shown is the lower of energy and this; 1.0 = no cap
        /* +h0120 */ float energy; // Only works for yourself
        /* +h0124 */ uint32_t max_energy; // Only works for yourself
        /* +h0128 */ float hp_cap_regen; // Change of hp_cap a second
        /* +h012C */ float hp_pips; // Regen/degen as float
        /* +h0130 */ float hp_cap; // The health shown is the lower of hp and this; 1.0 = no cap
        /* +h0134 */ float hp; // Health in % where 1=100% and 0=0%
        /* +h0138 */ uint32_t max_hp; // Only works for yourself
        /* +h013C */ uint32_t effects; // Bitmap for effects to display when targetted. DOES include hexes
        /* +h0140 */ uint32_t h0140; // Internal; TList offset field for effect_queue.
        /* +h0144 */ TLink<AgentEffect> effect_queue; // Effects waiting for this agent's update loop; next_node low bit set = empty.
        /* +h014c */ float fade; // 1.0 = opaque; it moves to fade_target by fade_rate a second and sets Agent::target_opacity
        /* +h0150 */ float fade_rate;
        /* +h0154 */ float fade_target;
        // model_state: the playing animation sets 0x1 (a skill's), 0x8 (a movement one) and 0x10 (a knock-down one); 0x4 = it loops; 0x40 = its end is awaited.
        /* +h0158 */ uint32_t model_state; // Different values for different states of the model. Bit 0x400 (internal): action_queue_recycle above has pending nodes.
        /* +h015C */ uint32_t type_map; // Odd variable! 0x08 = dead, 0xC00 = boss, 0x40000 = spirit, 0x400000 = player. Bit 0x10000 (internal): action_queue above is being torn down.
        /* +h0160 */ uint32_t bar_geoset_handle; // Geometry of the health bar drawn over the agent
        /* +h0164 */ uint32_t bar_model_handle; // Model of that health bar
        /* +h0168 */ uint32_t pointer_model_handle; // The pointer drawn with that health bar
        /* +h016C */ float bar_fraction; // The health the bar was last built for
        /* +h0170 */ uint32_t in_spirit_range; // Tells if agent is within spirit range of you. Doesn't work anymore?
        /* +h0174 */ VisibleEffectList visible_effects;
        /* +h0180 */ uint32_t speech_sound_handle; // HSound handle of the line the agent speaks; the model's mouth follows it
        /* +h0184 */ uint32_t login_number; // Unique number in instance that only works for players
        /* +h0188 */ float    animation_length; // Length of the playing clip in seconds
        /* +h018C */ uint32_t animation_code; // Id of the playing sequence
        /* +h0190 */ uint32_t animation_id;     // Index of the playing sequence in the model
        /* +h0194 */ uint32_t shadow_handle;
        /* +h0198 */ TList<AgentSound> sounds; // The sounds the agent plays, stopped when it is destroyed
        /* +h01A4 */ uint32_t h01A4; // An HSound handle
        // +h01A8/+h01AC/+h01B0: a third, unrelated TList - a generic deferred/one-shot
        // notification queue (target agent_id, fired flag, type index, optional callback fn), not part of the
        // ActionChar subsystem above.
        /* +h01A8 */ uint32_t h01A8[3];
        /* +h01B4 */ uint8_t  dagger_status; // 0x1 = used lead attack, 0x2 = used offhand attack, 0x3 = used dual attack
        /* +h01B5 */ Constants::Allegiance  allegiance; // 0x1 = ally/non-attackable, 0x2 = neutral, 0x3 = enemy, 0x4 = spirit/pet, 0x5 = minion, 0x6 = npc/minipet
        /* +h01B6 */ uint8_t  weapon_type; // 1=bow, 2=axe, 3=hammer, 4=daggers, 5=scythe, 6=spear, 7=sWORD, 10=wand, 12=staff, 14=staff
        /* +h01B7 */ uint8_t  h01B7; // Set from the attack while it warms up, 0 after
        /* +h01B8 */ uint16_t  skill; // 0 = not using a skill. Anything else is the Id of that skill
        /* +h01BA */ uint8_t  weapon_stance; // Picks the animations: 0=none, 1=shield, 2=axe or sword, 3=hammer, 4=bow, 7=wand, 8=staff, 9=daggers, 10=scythe, 11=spear
        /* +h01BB */ uint8_t  weapon_item_type; // Constants::ItemType of the weapon, 46 when none
        /* +h01BC */ uint8_t  offhand_item_type; // The same for the offhand
        /* +h01BD */ uint8_t  h01BD;
        /* +h01BE */ uint16_t  weapon_item_id;
        /* +h01C0 */ uint16_t  offhand_item_id;

        // Health Bar Effect Bitmasks.
        inline bool GetIsBleeding()        const { return (effects & 0x0001) != 0; }
        inline bool GetIsConditioned()     const { return (effects & 0x0002) != 0; }
        inline bool GetIsUsedCorpse()      const { return (effects & 0x0004) != 0; }
        inline bool GetIsCrippled()        const { return (effects & 0x000A) == 0xA; }
        inline bool GetIsDead()            const { return (effects & 0x0010) != 0; }
        inline bool GetIsDeepWounded()     const { return (effects & 0x0020) != 0; }
        inline bool GetIsPoisoned()        const { return (effects & 0x0040) != 0; }
        inline bool GetIsEnchanted()       const { return (effects & 0x0080) != 0; }
        inline bool GetIsDegenHexed()      const { return (effects & 0x0400) != 0; }
        inline bool GetIsHexed()           const { return (effects & 0x0800) != 0; }
        inline bool GetIsSitting()         const { return (effects & 0x2000) != 0; }
        inline bool GetIsWeaponSpelled()   const { return (effects & 0x8000) != 0; }

        // Agent TypeMap Bitmasks.
        inline bool GetInCombatStance()    const { return (type_map & 0x000001) != 0; }
        inline bool GetHasQuest()          const { return (type_map & 0x000002) != 0; } // if agent has quest marker
        inline bool GetIsDeadByTypeMap()   const { return (type_map & 0x000008) != 0; }
        inline bool GetIsFemale()          const { return (type_map & 0x000200) != 0; }
        inline bool GetHasBossGlow()       const { return (type_map & 0x000400) != 0; }
        inline bool GetIsHidingCape()      const { return (type_map & 0x001000) != 0; }
        inline bool GetCanBeViewedInPartyWindow() const { return (type_map & 0x20000) != 0; }
        inline bool GetIsSpawned()         const { return (type_map & 0x040000) != 0; }
        inline bool GetIsBeingObserved()   const { return (type_map & 0x400000) != 0; }

        // Modelstates.
        inline bool GetIsKnockedDown()     const { return (model_state & 0x10) != 0; }
        inline bool GetIsMoving()          const { return (model_state & 0x8) != 0; }
        inline bool GetIsAttacking()       const { return model_state == 96 || model_state == 1088 || model_state == 1120; }
        inline bool GetIsCasting()         const { return (model_state & 0x1) != 0; }
        inline bool GetIsIdle()            const { return model_state == 68 || model_state == 64 || model_state == 100; }

        // Composite bool, sometimes agents can be dead but have hp (e.g. packets are received in wrong order)
        inline bool GetIsAlive()            const { return !GetIsDead() && hp > .0f; }

        inline bool IsPlayer()             const { return login_number != 0; }
        inline bool IsNPC()                const { return login_number == 0; }
    };
    static_assert(sizeof(AgentLiving) == 0x1C4, "struct AgentLiving has incorrect size");
    static_assert(GWCA_OFFSETOF(AgentLiving, owner) == 0xC4, "struct AgentLiving offsets are incorrect");

    AgentItem* Agent::GetAsAgentItem() {
        if (GetIsItemType())
            return static_cast<AgentItem*>(this);
        else
            return nullptr;
    }

    AgentGadget* Agent::GetAsAgentGadget() {
        if (GetIsGadgetType())
            return static_cast<AgentGadget*>(this);
        else
            return nullptr;
    }

    AgentLiving* Agent::GetAsAgentLiving() {
        if (GetIsLivingType())
            return static_cast<AgentLiving*>(this);
        else
            return nullptr;
    }

    const AgentItem* Agent::GetAsAgentItem() const {
        if (GetIsItemType())
            return static_cast<const AgentItem*>(this);
        else
            return nullptr;
    }

    const AgentGadget* Agent::GetAsAgentGadget() const {
        if (GetIsGadgetType())
            return static_cast<const AgentGadget*>(this);
        else
            return nullptr;
    }

    const AgentLiving* Agent::GetAsAgentLiving() const {
        if (GetIsLivingType())
            return static_cast<const AgentLiving*>(this);
        else
            return nullptr;
    }
    // Stores info about some agents even if they're not in compass range
    // An AgentLiving holds a copy of it from +h010C to effects, made when the agent comes into range.
    struct AgentCharData {
        /* +h0000 */ uint16_t guild_id;
        /* +h0002 */ GW::Constants::ProfessionByte primary;
        /* +h0003 */ GW::Constants::ProfessionByte secondary;
        /* +h0004 */ uint8_t level;
        /* +h0005 */ uint8_t team_id;
        /* +h0006 */ uint8_t h0006[2];
        /* +h0008 */ float energy_cap_regen;
        /* +h000C */ float energy_regen;
        /* +h0010 */ float energy_cap;
        /* +h0014 */ float energy;
        /* +h0018 */ uint32_t max_energy;
        /* +h001C */ float hp_cap_regen;
        /* +h0020 */ float hp_pips;
        /* +h0024 */ float hp_cap;
        /* +h0028 */ float hp;
        /* +h002C */ uint32_t max_hp;
        /* +h0030 */ uint32_t effects;
    };
    static_assert(sizeof(AgentCharData) == 0x34, "struct AgentCharData has incorrect size");

    struct MapAgent {
        /* +h0000 */ float cur_energy;
        /* +h0004 */ float max_energy;
        /* +h0008 */ float energy_regen;
        /* +h000C */ uint32_t skill_timestamp;
        /* +h0010 */ float energy_cap; // The energy cap's amount: a second pool, set by the energy cap's notices
        /* +h0014 */ float max_energy2; // The energy cap's maximum
        /* +h0018 */ float energy_cap_regen; // The energy cap's regen
        /* +h001C */ uint32_t energy_cap_timestamp; // When the energy cap was last set, as skill_timestamp is for the energy
        /* +h0020 */ float cur_health;
        /* +h0024 */ float max_health;
        /* +h0028 */ float health_regen;
        /* +h002C */ uint32_t health_timestamp;
        /* +h0030 */ uint32_t effects;

        // Health Bar Effect Bitmasks.
        inline bool GetIsBleeding()         const { return (effects & 0x0001) != 0; }
        inline bool GetIsConditioned()      const { return (effects & 0x0002) != 0; }
        inline bool GetIsCrippled()        const { return (effects & 0x000A) == 0xA; }
        inline bool GetIsDead()             const { return (effects & 0x0010) != 0; }
        inline bool GetIsDeepWounded()      const { return (effects & 0x0020) != 0; }
        inline bool GetIsPoisoned()         const { return (effects & 0x0040) != 0; }
        inline bool GetIsEnchanted()        const { return (effects & 0x0080) != 0; }
        inline bool GetIsDegenHexed()       const { return (effects & 0x0400) != 0; }
        inline bool GetIsHexed()            const { return (effects & 0x0800) != 0; }
        inline bool GetIsWeaponSpelled()    const { return (effects & 0x8000) != 0; }
    };

    // It holds what StoC AgentAdd and the move packets last set, so it is ahead of what is drawn.
    // The current position is position + velocity * (server_timer - position_time) / 1000, or segment_end once stop_time is past.
    struct AgentMovement {
        /* +h0000 */ uint32_t* vtable;
        /* +h0004 */ uint32_t h0004[3];
        /* +h0010 */ uint32_t agent_id;
        /* +h0014 */ uint32_t h0014;
        /* +h0018 */ uint32_t agent_type; // AgentAdd's agent_type
        /* +h001C */ uint32_t agentDef; // GW_AGENTDEF_CHAR = 1
        /* +h0020 */ uint32_t flags; // Low byte: AgentAdd's flags. 0x20000 = in the world
        /* +h0024 */ uint32_t world; // 0 or 1: the client makes an AgentMovement in each of its two worlds from one AgentAdd
        /* +h0028 */ uint32_t h0028[4];
        /* +h0038 */ uint32_t moving1; //tells if you are stuck even if your client doesn't know
        /* +h003C */ uint32_t h003C[2];
        /* +h0044 */ uint32_t moving2; //exactly same as Moving1
        /* +h0048 */ uint32_t stop_time; // Server clock in ms at which the current segment ends; 0 when standing
        /* +h004C */ uint32_t rotation_stop_time; // AgentAdd's rotation_stop_time
        /* +h0050 */ uint32_t h0050[2];
        /* +h0058 */ uint32_t position_time; // Server clock in ms at which the agent was at position
        /* +h005C */ float max_speed; // AgentAdd's speed
        /* +h0060 */ float speed_modifier; // The agent moves at max_speed * speed_modifier
        /* +h0064 */ uint32_t detours; // AgentAdd's detours
        /* +h0068 */ GamePos segment_start; // Where the straight part being walked began
        /* +h0074 */ uint32_t h0074;
        /* +h0078 */ GamePos position; // Where the agent was at position_time
        /* +h0084 */ uint32_t h0084;
        /* +h0088 */ GamePos segment_end; // End of the straight part of the path being walked
        /* +h0094 */ uint32_t h0094;
        /* +h0098 */ uint32_t target_agent_id; // The agent it moves to, if any
        /* +h009C */ GamePos destination; // Where the whole path ends
        /* +h00A8 */ uint32_t h00A8[2];
        /* +h00B0 */ Vec2f velocity; // Units per second
        /* +h00B8 */ uint32_t h00B8;
        /* +h00BC */ Vec2f direction; // Unit vector, AgentAdd's direction
        /* +h00C4 */ uint32_t facing_type; // Low 4 bits: AgentAdd's facing_type, where it looks relative to its path: 1 = ahead, 2 and 3 = ahead and 27 degrees aside, 4 = behind, 5 and 6 = behind and 45 degrees aside, 7 and 8 = sideways, 9 = unchanged
    };

    struct AgentInfo {
        /* +h0000 */ uint32_t appearance; // Used in place of the NPC's or the player's when not 0
        /* +h0004 */ CompositeModel composites[5]; // The composite models the agent is dressed with
        /* +h0018 */ CompositeDye composite_dyes[5]; // One per composite
        /* +h002C */ uint32_t level; // Used in place of the NPC's default_level or the player's level when not 0
        /* +h0030 */ CharAdjustment visual_adjustment; // Used in place of the NPC's when its scale is not 0
        /* +h0034 */ wchar_t *name_enc;
    };
    static_assert(sizeof(AgentInfo) == 0x38, "struct AgentInfo has incorrect size");

    typedef TList<Agent> AgentList;
    typedef Array<Agent *> AgentArray;

    typedef Array<MapAgent> MapAgentArray;
    typedef Array<AgentInfo> AgentInfoArray;
    typedef Array<AgentMovement *> AgentMovementArray;
}

namespace GW {
    extern "C" GWCA_API uint32_t __cdecl GW_NPCEquipment_GetType(NPCEquipment* self) noexcept;
    extern "C" GWCA_API bool __cdecl GW_NPCEquipment_RedrawEquipmentSlot(NPCEquipment* self, uint32_t slot) noexcept;
    extern "C" GWCA_API bool __cdecl GW_NPCEquipment_UndrawEquipmentSlot(NPCEquipment* self, uint32_t slot) noexcept;
}

#if !defined(GWCA_BUILD_EXPORTS)
namespace GW {
    inline uint32_t NPCEquipment::GetType()
    {
        return GWCA_CALL_C(GW_NPCEquipment_GetType, this);
    }

    inline bool NPCEquipment::RedrawEquipmentSlot(uint32_t slot)
    {
        return GWCA_CALL_C(GW_NPCEquipment_RedrawEquipmentSlot, this, slot);
    }

    inline bool NPCEquipment::UndrawEquipmentSlot(uint32_t slot)
    {
        return GWCA_CALL_C(GW_NPCEquipment_UndrawEquipmentSlot, this, slot);
    }
}
#endif
