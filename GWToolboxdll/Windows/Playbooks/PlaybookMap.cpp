#include "stdafx.h"

#include <algorithm>

#include <GWCA/Constants/Maps.h>

#include <Windows/Playbooks/PlaybookMap.h>
#include <Windows/Pathfinding/PathfindingWindow.h>
#include <Windows/Pathfinding/PathingMapDataLoader.h>
#include <GWCA/GameEntities/Map.h>
#include <GWCA/Managers/MapMgr.h>
#include <Logger.h>

namespace {
    uint32_t cached_map_id = 0;
    PlaybookMap::Geometry cached_geometry;

    void Extend(GW::Vec2f& min, GW::Vec2f& max, const GW::Vec2f& p)
    {
        min.x = std::min(min.x, p.x);
        min.y = std::min(min.y, p.y);
        max.x = std::max(max.x, p.x);
        max.y = std::max(max.y, p.y);
    }

    PlaybookMap::Geometry BuildGeometry(const uint32_t map_id)
    {
        PlaybookMap::Geometry geometry;
        const auto file_id = PathfindingWindow::GetMapFileId(static_cast<GW::Constants::MapID>(map_id), GW::Constants::InstanceType::Explorable);
        Pathing::PathingMapData data;
        if (!file_id || !Pathing::LoadPathingMapDataFromDAT(file_id, &data)) {
            return geometry;
        }

        bool first = true;
        for (const auto& plane : data.planes) {
            for (uint32_t t = 0; t < plane.trapezoid_count; t++) {
                const auto& trap = plane.trapezoids[t];
                PlaybookMap::Quad quad{{
                    {trap.XTL, trap.YT},
                    {trap.XTR, trap.YT},
                    {trap.XBR, trap.YB},
                    {trap.XBL, trap.YB},
                }};
                if (first) {
                    geometry.min = quad.corners[0];
                    geometry.max = quad.corners[0];
                    first = false;
                }
                for (const auto& corner : quad.corners) {
                    Extend(geometry.min, geometry.max, corner);
                }
                geometry.quads.push_back(quad);
            }
        }
        return geometry;
    }
}

namespace PlaybookMap {
    const Geometry* Get(const uint32_t map_id)
    {
        if (cached_map_id != map_id) {
            cached_geometry = BuildGeometry(map_id);
            cached_map_id = map_id;
        }
        return &cached_geometry;
    }
}
