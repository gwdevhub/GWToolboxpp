#pragma once

#include <Windows/GwForever/Environment.h>
#include <Windows/GwForever/Lights.h>
#include <Windows/GwForever/SunShadows.h>
#include <Windows/GwForever/WaterMaterial.h>

namespace GwForever {
    struct ImageSettings {
        bool sharpen = true;
        float sharpen_strength = .30f;
        bool grade = true;
        float exposure = 1.f;
        float contrast = 1.f;
        float saturation = 1.f;
        float warmth = 1.f;
        bool eye_adaptation = true;
    };

    enum class RendererStatus : uint8_t { Off, WaitingForWorld, Rendering, OwnSky, Multisampled, DepthUnavailable, DeviceError };

    namespace SceneRenderer {
        bool Enable(IDirect3DDevice9* device);
        void Disable(IDirect3DDevice9* device);
        void BeginFrame(const EnvironmentSettings& environment, const ImageSettings& image, const WaterSettings& water, const LightSettings& lights, const ShadowSettings& shadows);
        void OnDeviceReset(IDirect3DDevice9* device);
        void Terminate();

        [[nodiscard]] bool IsEnabled();
        [[nodiscard]] RendererStatus GetStatus();
        [[nodiscard]] const EnvironmentState& GetEnvironment();
    } // namespace SceneRenderer
} // namespace GwForever
