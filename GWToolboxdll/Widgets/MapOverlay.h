#pragma once

#include <algorithm>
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
}
