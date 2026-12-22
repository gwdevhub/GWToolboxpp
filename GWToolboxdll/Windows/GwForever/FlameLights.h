#pragma once

#include <Windows/GwForever/Environment.h>
#include <Windows/GwForever/View.h>

namespace GwForever {
    struct LightSettings {
        bool enabled = true;
        float intensity = 2.5f;
        float radius = 360.f;
        bool flicker = true;
        int max_lights = 8;
        bool spells = true;
        bool glowing = true;
        float glow = .8f;
    };

    struct PointLight {
        Vector3 position;
        float radius = 0.f;
        Rgb color;
        float gain = 0.f;
        float wrap = .4f;
    };

    constexpr size_t kMaxPointLights = 8;

    struct TextureSample {
        Rgb mean;
        Rgb bright;
        float bright_weight = 0.f;
    };

    namespace FlameLights {
        [[nodiscard]] bool SampleTexture(IDirect3DTexture9* texture, TextureSample* out);
        void BeginFrame(const LightSettings& settings, const EnvironmentState& environment, const CameraBasis* camera);
        void Observe(IDirect3DDevice9* device, const DrawBatch& batch, UINT width, UINT height);
        [[nodiscard]] bool IsAdditiveParticle(IDirect3DDevice9* device);
        size_t Collect(std::array<PointLight, kMaxPointLights>& out);
        void Release();

        [[nodiscard]] size_t GetTrackedCount();
    } // namespace FlameLights
} // namespace GwForever
