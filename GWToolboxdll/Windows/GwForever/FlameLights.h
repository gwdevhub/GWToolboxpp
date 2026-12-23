#pragma once

#include <Windows/GwForever/Lights.h>

namespace GwForever {
    namespace FlameLights {
        void BeginFrame(const LightSettings& settings, const EnvironmentState& environment, const CameraBasis* camera);
        void Observe(IDirect3DDevice9* device, const DrawSetup& state, const DrawBatch& batch, UINT width, UINT height);
        [[nodiscard]] bool IsAdditiveParticle(const DrawSetup& state);
        void Collect(std::vector<PointLight>* out);
        void Release();

        [[nodiscard]] size_t GetTrackedCount();
    } // namespace FlameLights
} // namespace GwForever
