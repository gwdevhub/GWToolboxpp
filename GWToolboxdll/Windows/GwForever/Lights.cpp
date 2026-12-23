#include "stdafx.h"

#include <Windows/GwForever/EffectLights.h>
#include <Windows/GwForever/FlameLights.h>
#include <Windows/GwForever/Lights.h>
#include <Windows/GwForever/MapModels.h>
#include <Windows/GwForever/TextureEmission.h>

namespace {
    using namespace GwForever;

    constexpr float kGlowReach = 2400.f;
    constexpr float kRadiusPerGlowSize = 4.f, kMinGlowRadius = 90.f, kMaxGlowRadius = 1000.f;
    constexpr float kGlowGain = .9f;
    // Glowing gear is an area of light pressed against the body, so it should barely pick out the model's flat triangles.
    constexpr float kGlowWrap = 2.f;

    LightSettings settings;
    EnvironmentState environment;
    Vector3 eye;
    bool glows_active = false;
    std::vector<MapModels::Glow> glows;

    void CollectGlows(std::vector<PointLight>* out)
    {
        if (!glows_active) return;
        glows.clear();
        MapModels::CollectGlows(eye, kGlowReach, &glows);
        // A glow is faint beside daylight and comes into its own in the dark.
        const auto gain = settings.intensity * kGlowGain * Lights::SceneBoost(environment) * std::lerp(.35f, 1.f, Saturate(environment.night));
        for (const auto& glow : glows) {
            out->push_back({glow.position, std::clamp(glow.size * kRadiusPerGlowSize, kMinGlowRadius, kMaxGlowRadius), glow.color, gain * glow.strength, kGlowWrap, glow.fixed});
        }
    }
} // namespace

namespace GwForever::Lights {
    void BeginFrame(const LightSettings& next, const EnvironmentState& next_environment, const CameraBasis* camera)
    {
        settings = next;
        environment = next_environment;
        glows_active = settings.enabled && settings.glowing && environment.active && camera;
        if (camera) eye = camera->eye;
        TextureEmission::BeginFrame();
        FlameLights::BeginFrame(settings, environment, camera);
        EffectLights::BeginFrame(settings, environment, camera);
    }

    float SceneBoost(const EnvironmentState& state)
    {
        const auto warmth = Saturate(state.dawn + state.dusk);
        return 1.f + .7f * state.night + .22f * warmth + .08f * state.cloud_cover;
    }

    void Collect(std::vector<PointLight>* out)
    {
        out->clear();
        FlameLights::Collect(out);
        EffectLights::Collect(out);
        CollectGlows(out);
        const auto count = std::min(out->size(), static_cast<size_t>(std::clamp(settings.max_lights, 1, static_cast<int>(kMaxPointLights))));
        const auto score = [](const PointLight& light) {
            const auto d = light.position - eye;
            return light.gain * Peak(light.color) / (1.f + std::sqrt(Dot(d, d)) * .001f);
        };
        std::ranges::partial_sort(*out, out->begin() + static_cast<std::ptrdiff_t>(count), std::greater{}, score);
        out->resize(count);
    }

    void Release() { FlameLights::Release(); }
} // namespace GwForever::Lights
