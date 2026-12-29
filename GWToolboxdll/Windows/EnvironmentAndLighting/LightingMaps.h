#pragma once

#include <Windows/EnvironmentAndLighting/Maths.h>
#include <Windows/EnvironmentAndLighting/TextureEmission.h>

namespace EnvironmentAndLighting {
    // One bulb in a texture, in its texture coordinates, 0 to 1 across.
    struct LampSpot {
        float u = 0.f, v = 0.f;
        Rgb color;
        float strength = 0.f;
    };

    // What of a texture gives off light, worked out once per texture file and shared by every model that uses it.
    struct LightingMap {
        bool lamps = false;
        std::vector<LampSpot> spots;
        bool measured = false;
        TextureSample alpha_weighted, opaque;
    };

    namespace LightingMaps {
        // False until the file has been analysed, which happens off the render thread the first time it is asked for.
        [[nodiscard]] bool Find(uint32_t file_id, std::shared_ptr<const LightingMap>* out);
        void Release();
    } // namespace LightingMaps
} // namespace EnvironmentAndLighting
