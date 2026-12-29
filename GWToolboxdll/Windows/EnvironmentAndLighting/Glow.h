#pragma once

#include <Windows/EnvironmentAndLighting/Lights.h>

namespace EnvironmentAndLighting::Glow {
    void BeginFrame(const LightSettings& settings, bool active);
    [[nodiscard]] bool Prepare(IDirect3DDevice9* device, UINT width, UINT height);
    [[nodiscard]] bool Wants(IDirect3DDevice9* device, const DrawSetup& state, UINT width, UINT height, bool emissive, bool marker, bool lamps = false);
    // A marker's coverage goes to the radiance alpha, where the finish keeps the game's own colour.
    void Capture(IDirect3DDevice9* device, UINT width, UINT height, const std::function<void()>& draw, bool marker, bool lamps = false);
    [[nodiscard]] IDirect3DTexture9* Blur(IDirect3DDevice9* device);
    [[nodiscard]] IDirect3DTexture9* GetRadiance();
    void ReleaseDeviceResources();
} // namespace EnvironmentAndLighting::Glow
