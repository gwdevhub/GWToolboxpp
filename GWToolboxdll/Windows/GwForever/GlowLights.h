#pragma once

#include <Windows/GwForever/FlameLights.h>

namespace GwForever::GlowLights {
    void BeginFrame(const LightSettings& settings, const EnvironmentState& environment, const CameraBasis* camera);
    size_t Collect(std::span<PointLight> out);
} // namespace GwForever::GlowLights
