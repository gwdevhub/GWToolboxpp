#pragma once

#include <Windows/EnvironmentAndLighting/Environment.h>
#include <Windows/EnvironmentAndLighting/View.h>

namespace EnvironmentAndLighting {
    struct LightSettings {
        bool enabled = true;
        float intensity = 2.5f;
        float radius = 360.f;
        bool flicker = true;
        int max_lights = 16;
        float distance = 4000.f;
        bool effects = true;
        bool glowing = true;
        float glow = .8f;
        float highlights = 1.f;
    };

    // A light fades out over the last fifth of the light distance from the camera, so it never pops in.
    inline float DistanceFade(const float distance, const float reach) { return 1.f - Saturate((distance - reach * .8f) / (reach * .2f)); }

    struct PointLight {
        Vector3 position;
        float radius = 0.f;
        Rgb color;
        float gain = 0.f;
        float wrap = .4f;
        // A fixed light stays where it is, so a shadow cube built for it can be kept.
        bool fixed = false;
        uint64_t source = 0;
        // How far the mesh or effect the light comes from reaches around it.
        float body = 0.f;
    };

    // Anything that gives off light: a flame, a glowing part of a model or a spell effect, described by what it is, not where it came from.
    struct Emitter {
        Vector3 position;
        float size = 0.f;
        Rgb color;
        float strength = 0.f;
        bool fixed = false;
        bool attached = false;
        bool flickers = false;
        float phase = 0.f;
        // The game model it belongs to, so the parts of one fire or effect make a single light.
        uint64_t source = 0;
    };

    constexpr size_t kMaxPointLights = 32;
    // Small lights, such as festive bulbs, candles and glowing gear, have their own budget and are drawn together without shadows.
    constexpr size_t kMaxSmallLights = 1024;

    namespace Lights {
        void BeginFrame(const LightSettings& settings, const EnvironmentState& environment, const CameraBasis* camera);
        // Small lights come back brightest first and uncapped: the renderer keeps the first kMaxSmallLights it can see.
        void Collect(std::vector<PointLight>* out, std::vector<PointLight>* small);
        void Release();
    } // namespace Lights
} // namespace EnvironmentAndLighting
