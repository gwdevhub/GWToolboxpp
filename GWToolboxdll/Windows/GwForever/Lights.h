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
        bool effects = true;
        bool glowing = true;
        float glow = .8f;
        float highlights = 1.f;
    };

    struct PointLight {
        Vector3 position;
        float radius = 0.f;
        Rgb color;
        float gain = 0.f;
        float wrap = .4f;
        // A fixed light stays where it is, so a shadow cube built for it can be kept.
        bool fixed = false;
    };

    constexpr size_t kMaxPointLights = 8;

    namespace Lights {
        void BeginFrame(const LightSettings& settings, const EnvironmentState& environment, const CameraBasis* camera);
        [[nodiscard]] float SceneBoost(const EnvironmentState& environment);
        void Collect(std::vector<PointLight>* out);
        void Release();
    } // namespace Lights
} // namespace GwForever
