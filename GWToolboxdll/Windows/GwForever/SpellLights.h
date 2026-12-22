#pragma once

#include <Windows/GwForever/FlameLights.h>

namespace GwForever::SpellLights {
    void BeginFrame(const LightSettings& settings, const EnvironmentState& environment, const CameraBasis* camera);
    void Observe(IDirect3DDevice9* device);
    size_t Collect(std::span<PointLight> out);
} // namespace GwForever::SpellLights
