#include "stdafx.h"

#include <vector>

#include <Windows/Playbooks/PlaybookFile.h>
#include <Windows/Playbooks/PlaybookGeometry.h>
#include <Utils/ShapeGeometry.h>

namespace {
    constexpr float arrow_length_per_thickness = 3.f;

    bool CardRing(const PlaybookFile::Card& card, std::vector<GW::GamePos>& ring)
    {
        ring.clear();
        switch (card.kind) {
            case PlaybookFile::EntryKind::circle:
            case PlaybookFile::EntryKind::instruction:
                ring = ShapeGeometry::CirclePoints(GW::GamePos(card.location.x, card.location.y, 0), card.radius);
                return true;
            case PlaybookFile::EntryKind::polygon:
                if (card.points.size() < 3) return false;
                for (const auto& point : card.points) {
                    ring.push_back(GW::GamePos(point.x, point.y, 0));
                }
                return true;
            case PlaybookFile::EntryKind::line:
                return false;
        }
        return false;
    }

    bool HasArrows(const PlaybookFile::Card& card)
    {
        return card.direction && !card.filled && card.kind != PlaybookFile::EntryKind::circle && card.kind != PlaybookFile::EntryKind::instruction;
    }
}

namespace PlaybookGeometry {
    bool CardFillRing(const PlaybookFile::Card& card, std::vector<GW::GamePos>& ring)
    {
        return card.filled && CardRing(card, ring);
    }

    bool CardOutline(const PlaybookFile::Card& card, std::vector<GW::GamePos>& outline)
    {
        if (card.kind == PlaybookFile::EntryKind::line) {
            if (card.points.size() < 2) return false;
            outline = {GW::GamePos(card.points[0].x, card.points[0].y, 0), GW::GamePos(card.points[1].x, card.points[1].y, 0)};
            return true;
        }
        if (!CardRing(card, outline)) return false;
        if (card.kind == PlaybookFile::EntryKind::circle || card.kind == PlaybookFile::EntryKind::instruction || card.filled) outline.push_back(outline.front());
        return true;
    }

    std::vector<Triangle> CardArrows(const PlaybookFile::Card& card)
    {
        std::vector<GW::GamePos> path;
        if (!HasArrows(card) || !CardOutline(card, path)) return {};
        const float size = card.arrow_size > 0.f ? card.arrow_size : static_cast<float>(card.thickness) * arrow_length_per_thickness;
        return ShapeGeometry::Arrows(path, size, card.arrow_spacing);
    }

    std::vector<Triangle> BuildCardTriangles(const PlaybookFile::Card& card, const float min_thickness)
    {
        std::vector<Triangle> triangles;
        std::vector<GW::GamePos> points;
        if (CardFillRing(card, points)) {
            triangles = ShapeGeometry::Fill(points);
        }
        if (!CardOutline(card, points)) return triangles;
        const auto stroke = ShapeGeometry::Stroke(points, std::max(static_cast<float>(card.thickness), min_thickness));
        triangles.insert(triangles.end(), stroke.begin(), stroke.end());
        const auto arrows = CardArrows(card);
        triangles.insert(triangles.end(), arrows.begin(), arrows.end());
        return triangles;
    }
}
