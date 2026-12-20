#pragma once

#include <algorithm>
#include <cmath>
#include <vector>

#include <imgui.h>

#include <GWCA/GameContainers/GamePos.h>

namespace MapOverlay {
    using Project = bool (*)(const GW::Vec2f& world_map_pos, ImVec2& out);

    struct Frame {
        ImDrawList* draw_list;
        Project project;
        float px_per_world_unit;
    };

    using Callback = void (*)(const Frame& frame);

    inline void Add(std::vector<Callback>& callbacks, const Callback cb)
    {
        callbacks.push_back(cb);
    }

    inline void Remove(std::vector<Callback>& callbacks, const Callback cb)
    {
        std::erase(callbacks, cb);
    }

    inline void Draw(const std::vector<Callback>& callbacks, const Frame& frame)
    {
        for (const auto cb : callbacks) {
            cb(frame);
        }
    }

    template <typename ToScreen>
    float PixelsPerGwinch(const GW::GamePos& at, ToScreen&& to_screen)
    {
        ImVec2 origin, unit;
        if (!to_screen(at, origin) || !to_screen(GW::GamePos{at.x + 1.f, at.y, 0}, unit)) return 0.f;
        return std::hypot(unit.x - origin.x, unit.y - origin.y);
    }

    template <typename ToWorldMap>
    float PixelsPerGameUnit(const Frame& frame, ToWorldMap&& to_world_map, const GW::GamePos& at)
    {
        GW::Vec2f origin_world, unit_world;
        ImVec2 origin, unit;
        if (!to_world_map(at, origin_world) || !to_world_map(GW::GamePos{at.x + 1.f, at.y, 0}, unit_world)) return 0.f;
        if (!frame.project(origin_world, origin) || !frame.project(unit_world, unit)) return 0.f;
        return std::hypot(unit.x - origin.x, unit.y - origin.y);
    }
}
