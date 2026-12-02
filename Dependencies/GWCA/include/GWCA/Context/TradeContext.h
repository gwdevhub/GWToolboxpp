#pragma once
#include <GWCA/Runtime.h>

#include <stdint.h>

#include <GWCA/GameContainers/Array.h>


namespace GW {

    struct TradeItem {
        uint32_t item_id;
        uint32_t quantity;
    };
    struct TradePlayer {
        uint32_t gold;
        Array<TradeItem> items;
    };

    struct TradeContext {
        enum TradeStatus {
            TRADE_CLOSED = 0,
            TRADE_INITIATED = 1,
            TRADE_OFFER_SEND = 2,
            TRADE_ACCEPTED = 4
        };

        /* +h0000 */ uint32_t flags; // this is actually a flags
        /* +h0004 */ uint32_t pending_request; // The request sent to the server and not answered yet, 0 when none: 2 = accept, 3 = add an item, 5 = remove an item, 7 = submit the offer
        /* +h0008 */ uint32_t pending_value; // The item of request 3 or 5, the gold of request 7
        /* +h000C */ uint32_t pending_quantity; // The quantity of request 3 or 5
        /* +h0010 */ TradePlayer player;
        /* +h0024 */ TradePlayer partner;

        // bool GetPartnerAccepted(); bool GetPartnerOfferSent();

        bool GetIsTradeOffered()   const { return (flags & TRADE_OFFER_SEND) != 0; }
        bool GetIsTradeInitiated() const { return (flags & TRADE_INITIATED)  != 0; }
        bool GetIsTradeAccepted()  const { return (flags & TRADE_ACCEPTED)   != 0; }
    };

    TradeContext* GetTradeContext();
}

namespace GW {
    extern "C" GWCA_API TradeContext* __cdecl GW_GetTradeContext() noexcept;
}

#if !defined(GWCA_BUILD_EXPORTS)
namespace GW {
    inline TradeContext* GetTradeContext()
    {
        return GWCA_CALL_C(GW_GetTradeContext);
    }
}
#endif
