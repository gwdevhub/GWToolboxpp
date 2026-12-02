#pragma once

#include <GWCA/GameContainers/Array.h>

namespace GW {
    struct GadgetInfo {
        /* +h0000 */ uint32_t model_file_id;
        /* +h0004 */ uint32_t flags;
        /* +h0008 */ uint32_t scale; // Low byte
        /* +h000C */ wchar_t *name_enc;
    };

    struct GadgetContext {
        /* +h0000 */ Array<GadgetInfo> GadgetInfo;
        // ...
    };
}
