#include "stdafx.h"

#include <GWCA/GameEntities/Agent.h>
#include <GWCA/Managers/AgentMgr.h>

#include <Utils/GameWorldCompositor.h>

#include <Windows/EnvironmentAndLighting/EffectLights.h>
#include <Windows/EnvironmentAndLighting/FlameLights.h>
#include <Windows/EnvironmentAndLighting/LightingMaps.h>
#include <Windows/EnvironmentAndLighting/Lights.h>
#include <Windows/EnvironmentAndLighting/MapModels.h>
#include <Windows/EnvironmentAndLighting/SkyOpenness.h>
#include <Windows/EnvironmentAndLighting/TextureEmission.h>

namespace {
    using namespace EnvironmentAndLighting;

    constexpr float kReferenceReach = 360.f;
    // A torch flame (size 130, strength .5) reaches about 520 at the old firelight brightness.
    constexpr float kRadiusPerSize = 4.f, kMinRadius = 60.f, kMaxRadius = 1000.f;
    constexpr float kSmallSize = 50.f, kMinSmallRadius = 20.f;
    // A bulb lights a few dozen units, too little to see further off than this.
    constexpr float kLampReach = 2000.f;
    std::vector<MapModels::Glow> lamps;
    CameraBasis view;
    // Nothing near a light's body casts a shadow from it, so a fire's flames, which spread wide as they spawn, must not set it.
    constexpr float kMaxBody = 100.f;
    constexpr float kGain = 1.8f;
    constexpr float kOpenWrap = .4f;
    // A light pressed against a body should barely pick out the model's flat triangles.
    constexpr float kAttachedWrap = 2.f;
    // Lights are ranked by what they throw on the ground around the character, which is what fills the screen.
    constexpr float kSurroundReach = 600.f;
    constexpr float kFarTieBreak = .001f;
    // Parts of one glowing thing (a portal's surfaces and its effect) overlap this much; separate lamps do not.
    constexpr float kMergeOverlap = .5f;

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
        MapModels::CollectGlows(eye, settings.distance, &glows);
        for (const auto& glow : glows) {
            const auto to_eye = glow.position - eye;
            const auto fade = DistanceFade(std::sqrt(Dot(to_eye, to_eye)), settings.distance);
            emitters.push_back({glow.position, glow.size, glow.color, glow.strength * fade, glow.fixed, !glow.fixed, false, 0.f, glow.source});
        }
    }

    // A steady light shows at once and keeps averaging its parts for its first two seconds; one the game stops drawing lingers as long.
    constexpr uint64_t kSettleMs = 2000, kFadeMs = 300;
    // One model can carry lamps far apart, such as a gate with a torch on each side; parts this far apart stay separate lights.
    constexpr float kSameLight = 400.f;

    struct Gathered {
        Vector3 position;
        Rgb color;
        float weight = 0.f;
    };

    struct Source {
        uint64_t key = 0;
        Emitter light;
        Gathered gathered;
        float strength_sum = 0.f;
        uint32_t frames = 0;
        uint64_t first_seen = 0, last_seen = 0;
    };

    std::vector<Source> sources;
    GW::Constants::MapID sources_map = static_cast<GW::Constants::MapID>(0);

    void Gather(Gathered& into, const Vector3& position, const Rgb& color, const float weight)
    {
        into.position = into.position + position * weight;
        into.color = {into.color.r + color.r * weight, into.color.g + color.g * weight, into.color.b + color.b * weight};
        into.weight += weight;
    }

    void GroupBySource(const uint64_t now)
    {
        struct Group {
            uint64_t key = 0;
            Vector3 anchor;
            Emitter light;
            Gathered gathered;
        };
        std::vector<Group> groups;
        std::unordered_map<uint64_t, std::vector<size_t>> groups_by_key;
        for (const auto& part : emitters) {
            // A fire's smoke plume is drawn thousands of units across; it is no light.
            if (part.size > kMaxRadius) continue;
            auto& same_key = groups_by_key[part.source];
            const auto found = std::ranges::find_if(same_key, [&](const size_t index) {
                const auto offset = part.position - groups[index].anchor;
                return Dot(offset, offset) < kSameLight * kSameLight;
            });
            if (found == same_key.end()) {
                same_key.push_back(groups.size());
                groups.push_back({part.source, part.position, part});
                Gather(groups.back().gathered, part.position, part.color, part.strength);
                continue;
            }
            const auto group = groups.begin() + static_cast<std::ptrdiff_t>(*found);
            // A passing effect on a steady light such as a fire would change it for as long as it lasts.
            if (group->light.fixed && !part.fixed) continue;
            if (part.fixed && !group->light.fixed) {
                *group = {part.source, part.position, part};
                Gather(group->gathered, part.position, part.color, part.strength);
                continue;
            }
            Gather(group->gathered, part.position, part.color, part.strength);
            auto& light = group->light;
            // The light sits in its brightest part, such as a fire's glowing logs, where the game's own glow is.
            if (part.strength > light.strength) light.position = part.position;
            light.size = std::max(light.size, part.size);
            light.strength = std::max(light.strength, part.strength);
            light.attached = light.attached || part.attached;
            if (part.flickers && !light.flickers) light.phase = part.phase;
            light.flickers = light.flickers || part.flickers;
        }
        std::vector<bool> matched(sources.size(), false);
        std::unordered_map<uint64_t, std::vector<size_t>> sources_by_key;
        for (size_t i = 0; i < sources.size(); ++i) sources_by_key[sources[i].key].push_back(i);
        for (auto& group : groups) {
            if (group.gathered.weight > 0.f) group.light.color = Scale(group.gathered.color, 1.f / group.gathered.weight);
            const auto& live = group.light;
            auto best = sources.size();
            auto best_distance = kSameLight * kSameLight;
            auto& same_key = sources_by_key[group.key];
            for (const auto i : same_key) {
                const auto offset = sources[i].light.position - live.position;
                const auto distance = Dot(offset, offset);
                if (matched[i] || sources[i].light.fixed != live.fixed || (live.fixed && distance >= best_distance)) continue;
                if (live.fixed || best == sources.size() || distance < best_distance) {
                    best = i;
                    best_distance = distance;
                }
            }
            if (best == sources.size()) {
                same_key.push_back(sources.size());
                sources.push_back({group.key, live, {}, 0.f, 0, now, now});
                matched.push_back(false);
            }
            matched[best] = true;
            auto& source = sources[best];
            source.last_seen = now;
            auto& light = source.light;
            const auto settled = now - source.first_seen >= kSettleMs;
            if (!settled) {
                Gather(source.gathered, live.position, live.color, live.strength);
                source.strength_sum += live.strength;
                ++source.frames;
                if (source.gathered.weight > 0.f) {
                    light.position = source.gathered.position * (1.f / source.gathered.weight);
                    light.color = Scale(source.gathered.color, 1.f / source.gathered.weight);
                }
                light.size = std::max(light.size, live.size);
                light.strength = source.strength_sum / static_cast<float>(source.frames);
                light.attached = light.attached || live.attached;
                if (live.flickers && !light.flickers) light.phase = live.phase;
                light.flickers = light.flickers || live.flickers;
            }
            // A light that moves or fades, such as a spell, follows it; its reach and colour stay as they settled.
            if (!live.fixed) {
                light.position = live.position;
                light.strength = live.strength;
                light.size = std::max(light.size, live.size);
            }
        }
        std::erase_if(sources, [now](const Source& source) { return source.last_seen != now && (!source.light.fixed || now - source.last_seen > kSettleMs + kFadeMs); });
        emitters.clear();
        for (const auto& source : sources) {
            auto light = source.light;
            if (light.fixed) {
                const auto shown = static_cast<float>(now - source.first_seen);
                const auto gone = static_cast<float>(now - source.last_seen) - static_cast<float>(kSettleMs);
                const auto fade = Saturate(shown / kFadeMs) * (1.f - Saturate(gone / kFadeMs));
                if (fade <= 0.f) continue;
                light.strength *= fade;
            }
            emitters.push_back(light);
        }
    }

    PointLight ToLight(const Emitter& emitter, const double seconds)
    {
        const auto warmth = Warmth(environment);
        const auto dark = std::max(Saturate(environment.night), 1.f - SkyOpenness::GetSkyShare());
        const auto scene = 1.f + .7f * dark + .22f * warmth + .08f * environment.cloud_cover;
        // A light is faint beside daylight and comes into its own in the dark, outdoors at night or under a roof.
        const auto daylight = std::lerp(.35f, 1.f, dark);
        auto flicker = 1.f;
        if (emitter.flickers && settings.flicker) {
            flicker += .045f * static_cast<float>(std::sin(9.7 * seconds + emitter.phase)) + .025f * static_cast<float>(std::sin(17.3 * seconds + 1.7 * emitter.phase));
        }
        const auto reach = settings.radius / kReferenceReach;
        const auto min_radius = emitter.size <= kSmallSize ? kMinSmallRadius : kMinRadius;
        const auto radius = std::clamp(emitter.size * kRadiusPerSize, min_radius, kMaxRadius) * reach;
        const auto gain = settings.intensity * kGain * emitter.strength * scene * daylight * flicker;
        return {emitter.position, radius, emitter.color, gain, emitter.attached ? kAttachedWrap : kOpenWrap, emitter.fixed, emitter.source, std::min(emitter.size, kMaxBody)};
    }
} // namespace

namespace EnvironmentAndLighting::Lights {
    void BeginFrame(const LightSettings& next, const EnvironmentState& next_environment, const CameraBasis* camera)
    {
        settings = next;
        environment = next_environment;
        glows_active = settings.enabled && settings.glowing && environment.active && camera;
        if (camera) {
            eye = camera->eye;
            view = *camera;
        }
        TextureEmission::BeginFrame();
        FlameLights::BeginFrame(settings, environment, camera);
        EffectLights::BeginFrame(settings, environment, camera);
    }

    void Collect(std::vector<PointLight>* out, std::vector<PointLight>* small)
    {
        out->clear();
        small->clear();
        emitters.clear();
        FlameLights::Collect(&emitters);
        const auto flame_count = static_cast<std::ptrdiff_t>(emitters.size());
        EffectLights::Collect(&emitters);
        CollectGlows();
        // A model's own glow is its light; what the flame finder takes from it without a fire's warmth is its sparkles.
        const auto sparkles = std::ranges::remove_if(emitters.begin(), emitters.begin() + flame_count, [](const Emitter& flame) {
            return flame.fixed && !flame.flickers && std::ranges::any_of(glows, [&flame](const MapModels::Glow& glow) { return glow.fixed && glow.source == flame.source; });
        });
        emitters.erase(sparkles.begin(), sparkles.end());
        if (sources_map != environment.map_id) {
            sources_map = environment.map_id;
            sources.clear();
        }
        GroupBySource(GetTickCount64());
        const auto seconds = static_cast<double>(GetTickCount64()) * .001;
        for (const auto& emitter : emitters) (emitter.size <= kSmallSize ? small : out)->push_back(ToLight(emitter, seconds));
        if (glows_active) {
            lamps.clear();
            const auto lamp_reach = std::min(settings.distance, kLampReach);
            MapModels::CollectLamps(view, lamp_reach, GameWorldCompositor::kZNear, &lamps);
            for (const auto& lamp : lamps) {
                const auto to_eye = lamp.position - eye;
                const auto fade = DistanceFade(std::sqrt(Dot(to_eye, to_eye)), lamp_reach);
                small->push_back(ToLight({lamp.position, lamp.size, lamp.color, lamp.strength * fade, false, false, false, 0.f, lamp.source}, seconds));
            }
        }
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
        const auto keep_brightest = [&score](std::vector<PointLight>* lights, const size_t limit) {
            const auto count = std::min(lights->size(), limit);
            std::ranges::partial_sort(*lights, lights->begin() + static_cast<std::ptrdiff_t>(count), std::greater{}, score);
            lights->resize(count);
        };
        keep_brightest(out, static_cast<size_t>(std::clamp(settings.max_lights, 1, static_cast<int>(kMaxPointLights))));
        std::ranges::sort(*small, std::greater{}, score);
    }

    void Release()
    {
        FlameLights::Release();
        EffectLights::Release();
        LightingMaps::Release();
        sources.clear();
    }
} // namespace EnvironmentAndLighting::Lights
