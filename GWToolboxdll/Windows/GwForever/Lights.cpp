#include "stdafx.h"

#include <GWCA/GameEntities/Agent.h>
#include <GWCA/Managers/AgentMgr.h>

#include <Windows/GwForever/EffectLights.h>
#include <Windows/GwForever/FlameLights.h>
#include <Windows/GwForever/Lights.h>
#include <Windows/GwForever/MapModels.h>
#include <Windows/GwForever/TextureEmission.h>

namespace {
    using namespace GwForever;

    constexpr float kGlowReach = 2400.f;
    constexpr float kReferenceReach = 360.f;
    // A torch flame (size 130, strength .5) reaches about 520 at the old firelight brightness.
    constexpr float kRadiusPerSize = 4.f, kMinRadius = 60.f, kMaxRadius = 1000.f;
    constexpr float kGain = 1.8f;
    constexpr float kOpenWrap = .4f;
    // A light pressed against a body should barely pick out the model's flat triangles.
    constexpr float kAttachedWrap = 2.f;
    // Lights are ranked by what they throw on the ground around the character, which is what fills the screen.
    constexpr float kSurroundReach = 600.f;
    constexpr float kFarTieBreak = .001f;

    LightSettings settings;
    EnvironmentState environment;
    Vector3 eye;
    bool glows_active = false;
    std::vector<MapModels::Glow> glows;
    std::vector<Emitter> emitters;

    void CollectGlows()
    {
        if (!glows_active) return;
        glows.clear();
        MapModels::CollectGlows(eye, kGlowReach, &glows);
        for (const auto& glow : glows) emitters.push_back({glow.position, glow.size, glow.color, glow.strength, glow.fixed, !glow.fixed});
    }

    PointLight ToLight(const Emitter& emitter, const double seconds)
    {
        const auto warmth = Saturate(environment.dawn + environment.dusk);
        const auto scene = 1.f + .7f * environment.night + .22f * warmth + .08f * environment.cloud_cover;
        // A light is faint beside daylight and comes into its own in the dark.
        const auto daylight = std::lerp(.35f, 1.f, Saturate(environment.night));
        auto flicker = 1.f;
        if (emitter.flickers && settings.flicker) {
            flicker += .045f * static_cast<float>(std::sin(9.7 * seconds + emitter.phase)) + .025f * static_cast<float>(std::sin(17.3 * seconds + 1.7 * emitter.phase));
        }
        const auto reach = settings.radius / kReferenceReach;
        const auto radius = std::clamp(emitter.size * kRadiusPerSize, kMinRadius, kMaxRadius) * reach;
        const auto gain = settings.intensity * kGain * emitter.strength * scene * daylight * flicker;
        return {emitter.position, radius, emitter.color, gain, emitter.attached ? kAttachedWrap : kOpenWrap, emitter.fixed};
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

    void Collect(std::vector<PointLight>* out)
    {
        out->clear();
        emitters.clear();
        FlameLights::Collect(&emitters);
        EffectLights::Collect(&emitters);
        CollectGlows();
        const auto seconds = static_cast<double>(GetTickCount64()) * .001;
        for (const auto& emitter : emitters) out->push_back(ToLight(emitter, seconds));
        const auto count = std::min(out->size(), static_cast<size_t>(std::clamp(settings.max_lights, 1, static_cast<int>(kMaxPointLights))));
        auto focus = eye;
        if (const auto player = GW::Agents::GetControlledCharacter()) focus = {player->pos.x, player->pos.y, player->z};
        const auto score = [&focus](const PointLight& light) {
            const auto to_focus = light.position - focus;
            const auto to_eye = light.position - eye;
            const auto reach = light.radius + kSurroundReach;
            const auto ratio = Dot(to_focus, to_focus) / (reach * reach);
            const auto edge = std::max(0.f, 1.f - ratio);
            const auto falloff = edge * edge / (1.f + 16.f * ratio);
            const auto brightness = light.gain * Peak(light.color);
            return brightness * (falloff + kFarTieBreak / (1.f + std::sqrt(Dot(to_eye, to_eye)) * .001f));
        };
        std::ranges::partial_sort(*out, out->begin() + static_cast<std::ptrdiff_t>(count), std::greater{}, score);
        out->resize(count);
    }

    void Release() { FlameLights::Release(); }
} // namespace GwForever::Lights
