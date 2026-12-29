#pragma once

#include <Windows/EnvironmentAndLighting/Lights.h>

namespace EnvironmentAndLighting::EffectLights {
    void BeginFrame(const LightSettings& settings, const EnvironmentState& environment, const CameraBasis* camera);
    void Observe(IDirect3DDevice9* device, const DrawSetup& state);
    void Collect(std::vector<Emitter>* out);
    void Release();
} // namespace EnvironmentAndLighting::EffectLights
