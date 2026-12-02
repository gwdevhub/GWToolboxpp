#pragma once

#include <GWCA/GameContainers/Array.h>
#include <GWCA/GameContainers/GamePos.h>

namespace GW {
    // The cinematic being played, unpacked from the script the server sent. 0x144 bytes, partially mapped.
    struct CinematicScript {
        /* +h0000 */ uint32_t h0000[9];
        /* +h0024 */ float field_of_view;
        /* +h0028 */ uint32_t h0028;
        /* +h002C */ Vec3f look_at; // what the camera looks at now
        /* +h0038 */ Vec3f look_at_start;
        /* +h0044 */ uint32_t h0044[0x1b];
        /* +h00B0 */ uint32_t flags; // 0x8: started; 0x10: the server ended it
        /* +h00B4 */ uint32_t h00B4[0x11];
        /* +h00F8 */ float time; // the script's clock: each advance adds its time step
        /* +h00FC */ uint32_t h00FC[0x12];
    };
    static_assert(sizeof(CinematicScript) == 0x144, "struct CinematicScript has incorrect size");

    struct Cinematic {
        /* +h0000 */ uint32_t h0000;
        /* +h0004 */ CinematicScript* script; // null unless a cinematic is playing
        /* +h0008 */ Array<uint8_t> script_data; // the packed script, gathered as the server sends its pieces; emptied once unpacked
    };
    static_assert(sizeof(Cinematic) == 0x18, "struct Cinematic has incorrect size");
}
