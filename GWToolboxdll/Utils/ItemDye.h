#pragma once

#include <array>
#include <cstdint>

#include <GWCA/GameEntities/Item.h>

// GW's dye colour for item icons. The game computes five draw parameters from the item's dye slots and dye tint;
// this turns them into the 3x4 colour transform GW's draw code applies to the icon's dyed pixels.
namespace ItemDye {
    void Initialize();

    // Row-major 3x4 affine colour transform: each output channel is row . (r, g, b, 1), with r, g, b in 0..1.
    using Transform = std::array<std::array<float, 4>, 3>;

    // Builds GW's dye struct from packed dye slots (one per byte, dye 1 lowest) and a dye tint, for callers that only have bytes.
    GW::DyeInfo FromPacked(uint32_t dyes, uint8_t tint = 0);

    // Returns false when the item has no applied dye, or the game's dye routine is not at its expected address.
    bool ComputeTransform(const GW::DyeInfo& dye, Transform& out);
}
