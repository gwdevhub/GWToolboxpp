#pragma once

#include <cstdint>
#include <vector>

#include <GWCA/GameContainers/GamePos.h>

namespace PlaybookMap {
    struct Quad {
        GW::Vec2f corners[4];
    };

    struct Geometry {
        std::vector<Quad> quads;
        GW::Vec2f min;
        GW::Vec2f max;
    };

    const Geometry* Get(uint32_t map_id);
}
