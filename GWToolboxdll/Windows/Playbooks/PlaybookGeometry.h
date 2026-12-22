#pragma once

#include <vector>

#include <GWCA/GameContainers/GamePos.h>

#include <Utils/ShapeGeometry.h>

namespace PlaybookFile {
    struct Card;
}

namespace PlaybookGeometry {
    using Triangle = ShapeGeometry::Triangle;

    bool CardFillRing(const PlaybookFile::Card& card, std::vector<GW::GamePos>& ring);
    bool CardOutline(const PlaybookFile::Card& card, std::vector<GW::GamePos>& outline);
    std::vector<Triangle> CardArrows(const PlaybookFile::Card& card);
    std::vector<Triangle> BuildCardTriangles(const PlaybookFile::Card& card, float min_thickness = 0.f);
}
