#pragma once

#include <Windows/EnvironmentAndLighting/Environment.h>

namespace EnvironmentAndLighting {
    struct WaterSettings {
        bool enabled = true;
        float strength = .76f;
        float ripples = .88f;
        float speed = 1.f;
        float sparkle = .46f;
        float tint = .48f;
    };

    namespace WaterMaterial {
        void BeginFrame(const WaterSettings& settings, const EnvironmentState& environment);
        bool Bind(IDirect3DDevice9* device, IDirect3DPixelShader9* shader);
        void Unbind();
        void Release();

        [[nodiscard]] uint32_t GetDrawCount();
    } // namespace WaterMaterial
} // namespace EnvironmentAndLighting
