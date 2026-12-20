#include "stdafx.h"

#include <cmath>
#include <numbers>
#include <vector>

#include <D3DContainers.h>
#include <Utils/ShapeGeometry.h>

namespace {
    constexpr int circle_segments = 48;
}

namespace ShapeGeometry {
    float ToPixels(const LineWidth& width, const float pixels_per_gwinch)
    {
        return width.in_gwinches ? width.value * pixels_per_gwinch : width.value;
    }

    float ToGwinches(const LineWidth& width, const float pixels_per_gwinch)
    {
        if (!width.in_gwinches) return pixels_per_gwinch > 0.f ? width.value / pixels_per_gwinch : 0.f;
        return width.value;
    }

    std::vector<GW::GamePos> CirclePoints(const GW::GamePos& centre, const float radius)
    {
        std::vector<GW::GamePos> points;
        points.reserve(circle_segments);
        for (int i = 0; i < circle_segments; i++) {
            const float angle = static_cast<float>(i) * 2.f * std::numbers::pi_v<float> / circle_segments;
            points.push_back(GW::GamePos(centre.x + radius * std::cos(angle), centre.y + radius * std::sin(angle), 0));
        }
        return points;
    }

    std::vector<Triangle> Fill(const std::vector<GW::GamePos>& ring)
    {
        std::vector<Triangle> triangles;
        const auto indices = mapbox::earcut<unsigned>(std::vector{{ring}});
        for (size_t i = 0; i + 2 < indices.size(); i += 3) {
            triangles.push_back({{ring[indices[i]], ring[indices[i + 1]], ring[indices[i + 2]]}});
        }
        return triangles;
    }

    std::vector<Triangle> Stroke(const std::vector<GW::GamePos>& path, const float thickness)
    {
        std::vector<Triangle> triangles;
        std::vector<D3DVertex> vertices;
        vertices.reserve(path.size());
        for (const auto& point : path) {
            vertices.emplace_back(point.x, point.y, 0xFFFFFFFFu);
        }
        const auto strip = D3DThickPolyline(vertices, thickness);
        for (size_t i = 0; i + 2 < strip.size(); i += 3) {
            triangles.push_back({{GW::GamePos(strip[i].x, strip[i].y, 0), GW::GamePos(strip[i + 1].x, strip[i + 1].y, 0), GW::GamePos(strip[i + 2].x, strip[i + 2].y, 0)}});
        }
        return triangles;
    }

    void AppendArrow(const GW::GamePos& from, const GW::GamePos& to, const GW::GamePos& at, const float size, std::vector<Triangle>& triangles)
    {
        const float length = std::hypot(to.x - from.x, to.y - from.y);
        if (length < 1e-3f) return;
        const float ux = (to.x - from.x) / length;
        const float uy = (to.y - from.y) / length;
        const float half = size * 0.5f;
        const GW::GamePos tip(at.x + ux * size, at.y + uy * size, 0);
        const GW::GamePos base(at.x - ux * size, at.y - uy * size, 0);
        const GW::GamePos left(base.x - uy * half, base.y + ux * half, 0);
        const GW::GamePos right(base.x + uy * half, base.y - ux * half, 0);
        triangles.push_back({{tip, left, right}});
    }

    std::vector<Triangle> Arrows(const std::vector<GW::GamePos>& path, const float size, const float spacing)
    {
        std::vector<Triangle> triangles;
        if (path.size() < 2 || size <= 0.f) return triangles;
        if (spacing <= 0.f) {
            for (size_t i = 0; i + 1 < path.size(); i++) {
                const auto& from = path[i];
                const auto& to = path[i + 1];
                AppendArrow(from, to, GW::GamePos((from.x + to.x) * 0.5f, (from.y + to.y) * 0.5f, 0), size, triangles);
            }
            return triangles;
        }
        float travelled = 0.f;
        float next = spacing * 0.5f;
        for (size_t i = 0; i + 1 < path.size(); i++) {
            const auto& from = path[i];
            const auto& to = path[i + 1];
            const float length = std::hypot(to.x - from.x, to.y - from.y);
            if (length < 1e-3f) continue;
            while (next <= travelled + length) {
                const float t = (next - travelled) / length;
                AppendArrow(from, to, GW::GamePos(from.x + (to.x - from.x) * t, from.y + (to.y - from.y) * t, 0), size, triangles);
                next += spacing;
            }
            travelled += length;
        }
        return triangles;
    }
}
