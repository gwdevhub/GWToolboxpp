#include "stdafx.h"

#include <Windows/GwForever/GlowLights.h>
#include <Windows/GwForever/MapModels.h>

namespace {
    using namespace GwForever;

    constexpr float kReach = 2400.f;
    constexpr size_t kMaxGlowLights = 3;
    constexpr float kRadiusPerSize = 4.f, kMinRadius = 90.f, kMaxRadius = 320.f;
    constexpr float kGain = .9f;
    // Glowing gear is an area of light pressed against the body, so it should barely pick out the model's flat triangles.
    constexpr float kWrap = 2.f;

    LightSettings settings;
    EnvironmentState environment;
    Vector3 eye;
    bool active = false;
    std::vector<MapModels::Glow> glows;
} // namespace

namespace GwForever::GlowLights {
    void BeginFrame(const LightSettings& next, const EnvironmentState& next_environment, const CameraBasis* camera)
    {
        settings = next;
        environment = next_environment;

        active = settings.enabled && settings.glowing && environment.active && camera;
        if (active) eye = camera->eye;
    }

    size_t Collect(const std::span<PointLight> out)
    {
        if (!active || out.empty()) return 0;
        glows.clear();
        MapModels::CollectGlows(eye, kReach, &glows);
        const auto count = std::min({glows.size(), out.size(), kMaxGlowLights});
        const auto score = [](const MapModels::Glow& glow) {
            const auto d = glow.position - eye;
            return glow.strength / (1.f + std::sqrt(Dot(d, d)) * .001f);
        };
        std::ranges::partial_sort(glows, glows.begin() + static_cast<std::ptrdiff_t>(count), std::greater{}, score);
        const auto night_boost = 1.f + .7f * environment.night;
        for (size_t i = 0; i < count; ++i) {
            const auto& glow = glows[i];
            out[i] = {glow.position, std::clamp(glow.size * kRadiusPerSize, kMinRadius, kMaxRadius), glow.color, settings.intensity * kGain * glow.strength * night_boost, kWrap};
        }
        return count;
    }
} // namespace GwForever::GlowLights
