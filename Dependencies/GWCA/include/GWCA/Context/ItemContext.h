#pragma once
#include <GWCA/Runtime.h>

#include <GWCA/GameContainers/Array.h>
#include <GWCA/Utilities/Export.h>
#include <GWCA/GameContainers/Hash.h>
#include <GWCA/GameContainers/ObjectPool.h>
#include <GWCA/Context/AgentContext.h>

namespace GW {
    struct ItemContext;
    ItemContext* GetItemContext();

    struct Bag;
    struct Item;
    struct Inventory;

    struct InventoryTableEntry {
        uint32_t stride;
        uint32_t end;
        GW::Inventory* start;
    };

    // An item on the ground reserved for one agent until its timer runs out (GAME_SMSG_ITEM_UPDATE_OWNER).
    struct ItemOwner {
        /* +h0000 */ AgentTimer timer;
        /* +h0010 */ uint32_t h0010;
        /* +h0014 */ uint32_t item_id;
        /* +h0018 */ uint32_t h0018[3];
        /* +h0024 */ THashLink<ItemOwner> link;
        /* +h0038 */ uint32_t owner_agent_id;
    };
    static_assert(sizeof(ItemOwner) == 0x3C, "struct ItemOwner has incorrect size");

    // A model file an item needs.
    struct ItemFile {
        /* +h0000 */ uint32_t file_id;
        /* +h0004 */ THashLink<ItemFile> link;
        /* +h0018 */ uint32_t downloaded; // Set to 1 on every file once a download ends
    };
    static_assert(sizeof(ItemFile) == 0x1C, "struct ItemFile has incorrect size");

    struct ItemBookPage {
        /* +h0000 */ wchar_t* text_enc[4];
    };
    static_assert(sizeof(ItemBookPage) == 0x10, "struct ItemBookPage has incorrect size");

    struct ItemMarketRow {
        /* +h0000 */ uint32_t item_id;
        /* +h0004 */ uint32_t h0004;
        /* +h0008 */ uint32_t h0008;
        /* +h000C */ uint32_t time; // In seconds, on the client's clock
    };
    static_assert(sizeof(ItemMarketRow) == 0x10, "struct ItemMarketRow has incorrect size");

    struct ItemContext { // The client allocates 0x1FC bytes; what follows 0x10C is not mapped here
        /* +h0000 */ THash<ItemOwner> item_owners; // The items on the ground reserved for an agent. Hashed by item_id, which is not at the element's start: iterate, Find cannot match
        /* +h0024 */ Array<Bag*> bags_array;
        /* +h0034 */ ObjectPool bag_pool; // Freed Bag elements
        /* +h0040 */ Array<uint32_t> free_bag_slots; // The indices of bags_array given back
        /* +h0050 */ Array<Array<ItemBookPage>> books; // By book, then by page
        /* +h0060 */ THash<ItemFile> files; // By file id
        /* +h0084 */ ObjectPool file_pool; // Freed ItemFile elements
        /* +h0090 */ Array<uint32_t> manifest_file_ids; // The files of the composite last looked up, to ask the download for
        /* +h00A0 */ Array<uint32_t> items_awaiting_files; // The items to tell the UI about when the download ends; filled while report_downloads is set
        /* +h00B0 */ uint32_t download_callback_registered;
        /* +h00B4 */ uint32_t report_downloads; // Set to 1 by GAME_SMSG_READY_FOR_MAP_SPAWN
        /* +h00B8 */ Array<Item*> item_array;
        /* +h00C8 */ ObjectPool item_pool; // Freed Item elements
        /* +h00D4 */ THash<Inventory> inventory_table; // 0x24 bytes, keyed by agent_id
        /* +h00F8 */ Inventory* inventory;             // shortcut to player's own inventory
        /* +h00FC */ Array<ItemMarketRow> pending_market_rows; // The rows the server is sending, until it says which list they make
    };
    static_assert(sizeof(ItemContext) == 0x10C, "struct ItemContext has incorrect size");
}

namespace GW {
    extern "C" GWCA_API ItemContext* __cdecl GW_GetItemContext() noexcept;
}

#if !defined(GWCA_BUILD_EXPORTS)
namespace GW {
    inline ItemContext* GetItemContext()
    {
        return GWCA_CALL_C(GW_GetItemContext);
    }
}
#endif
