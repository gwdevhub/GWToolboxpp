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
        const auto file_id = PathfindingWindow::GetMapFileId(static_cast<GW::Constants::MapID>(map_id));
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
        Pathing::Vec2f dat_min, dat_max;
        const bool has_dat_bounds = Pathing::GetMapGameBoundsFromDAT(file_id, dat_min, dat_max);
        const auto area = GW::Map::GetMapInfo(static_cast<GW::Constants::MapID>(map_id));
        if (area) {
            Log::Info("PlaybookMap %u: walkable min=(%.0f,%.0f) max=(%.0f,%.0f) | DAT bounds ok=%d min=(%.0f,%.0f) max=(%.0f,%.0f) | icon_start=(%u,%u) icon_end=(%u,%u) icon_pos=(%u,%u)",
                map_id, geometry.min.x, geometry.min.y, geometry.max.x, geometry.max.y, has_dat_bounds, dat_min.x, dat_min.y, dat_max.x, dat_max.y,
                area->icon_start_x, area->icon_start_y, area->icon_end_x, area->icon_end_y, area->x, area->y);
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
