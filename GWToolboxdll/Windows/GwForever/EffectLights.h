#pragma once

#include <Windows/GwForever/Lights.h>

namespace GwForever::EffectLights {
    void BeginFrame(const LightSettings& settings, const EnvironmentState& environment, const CameraBasis* camera);
    void Observe(IDirect3DDevice9* device, const DrawSetup& state);
    void Collect(std::vector<Emitter>* out);
    void Release();
} // namespace GwForever::EffectLights
