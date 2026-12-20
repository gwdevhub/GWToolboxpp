#pragma once

#include <vector>

#include <GWCA/GameContainers/GamePos.h>

namespace ShapeGeometry {
    struct Triangle {
        GW::GamePos corners[3];
    };

    struct LineWidth {
        float value = 1.f;
        bool in_gwinches = false;
        bool operator==(const LineWidth&) const = default;
    };

    float ToPixels(const LineWidth& width, float pixels_per_gwinch);
    float ToGwinches(const LineWidth& width, float pixels_per_gwinch);

    std::vector<GW::GamePos> CirclePoints(const GW::GamePos& centre, float radius);
    std::vector<Triangle> Fill(const std::vector<GW::GamePos>& ring);
    std::vector<Triangle> Stroke(const std::vector<GW::GamePos>& path, float thickness);
    std::vector<Triangle> Arrows(const std::vector<GW::GamePos>& path, float size, float spacing);
}
