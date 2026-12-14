#pragma once

#include <cstdint>
#include <span>

namespace ContinentTiles {
    struct Tile {
        uint32_t x;
        uint32_t y;
        uint32_t file_id;
    };

    constexpr uint32_t tile_size = 512;

    std::span<const Tile> ForContinent(uint32_t continent_id);
}
