#include "stdafx.h"

#include <GWCA/Context/MapContext.h>

#include <Windows/EnvironmentAndLighting/Environment.h>
#include <Windows/EnvironmentAndLighting/SkyTextures.h>

namespace {
    using namespace EnvironmentAndLighting;

    constexpr float kPi = 3.14159265f;
    constexpr float kDegrees = kPi / 180.f;
    // The game casts character shadows from one fixed light on every map, 40 degrees up towards -x, whatever the map's lighting.
    constexpr float kGameShadowSunHeight = 40.f;
    constexpr double kCloudCellSeconds = 900.;
    constexpr double kCloudOrbitSeconds = 3600.;

    constexpr const char* kCloudKindNames[] = {"Automatic", "Cumulus", "Cirrus", "Stratus", "Altocumulus", "Lenticular", "Cumulonimbus", "Altostratus"};
    static_assert(std::size(kCloudKindNames) == static_cast<size_t>(CloudKind::Count));

    struct CloudLayer {
        float opacity, light, scale, speed, base, width, thickness;
    };
    constexpr CloudLayer kCloudLayers[] = {
        {1.03f, .01f, 1.34f, 1.18f, .63f, .186f, 1.f},
        {.71f, .17f, 1.05f, .70f, .57f, .325f, .08f},
        {1.08f, -.08f, 1.12f, 1.42f, .55f, .240f, .35f},
        {.99f, .04f, 1.26f, 1.06f, .64f, .190f, .76f},
        {1.00f, .05f, 1.15f, .65f, .62f, .209f, .52f},
        {1.11f, -.19f, 1.06f, 1.39f, .64f, .173f, 1.f},
        {.88f, .02f, .94f, .88f, .51f, .368f, .14f},
    };
    static_assert(std::size(kCloudLayers) == kCloudFamilyCount);



    uint32_t MixBits(uint32_t value)
    {
        value ^= value >> 16;
        value *= 0x7feb352du;
        value ^= value >> 15;
        value *= 0x846ca68bu;
        return value ^ (value >> 16);
    }

    double WrapHours(const double hours) { return hours - 24. * std::floor(hours / 24.); }

    double UtcSeconds() { return std::chrono::duration<double>(std::chrono::system_clock::now().time_since_epoch()).count(); }

    double LocalHours()
    {
        SYSTEMTIME time{};
        GetLocalTime(&time);
        return time.wHour + time.wMinute / 60. + (time.wSecond + time.wMilliseconds * .001) / 3600.;
    }

    double CycleHours(const EnvironmentSettings& settings, const double now)
    {
        return now * 24. / (60. * std::max(1.f, settings.cycle_minutes)) + settings.cycle_offset_hours;
    }

    void SetSun(EnvironmentState& state, const float azimuth, const float elevation)
    {
        const auto horizontal = std::cos(elevation * kDegrees);
        state.light_direction = {std::cos(azimuth * kDegrees) * horizontal, std::sin(azimuth * kDegrees) * horizontal, std::sin(elevation * kDegrees)};
        state.light_visibility = Smoothstep(-1.6f, -.55f, elevation);
    }

    bool FollowsMapSun(const EnvironmentSettings& settings) { return !settings.change_time || static_cast<ClockMode>(settings.clock_mode) == ClockMode::Map; }

    float SunElevation(const float progress, const bool is_night)
    {
        const auto arc = std::max(0.f, std::sin(kPi * progress));
        return 12.f + (is_night ? 33.f : 52.f) * arc - 13.6f * (1.f - Smoothstep(0.f, .44f, arc));
    }

    bool MapSunHeight(float* degrees)
    {
        const auto map = GW::GetMapContext();
        const auto environment = map ? map->environment : nullptr;
        if (!environment) return false;
        *degrees = environment->current.sun_height / kDegrees;
        return true;
    }

    // The game's sun always lies towards -x, which our sun path only crosses in the afternoon, so the map's sun height picks an afternoon hour.
    float MapHour()
    {
        auto height = 0.f;
        if (!MapSunHeight(&height)) return 13.f;
        const auto day_hour = [](const float progress) { return 6.f + 14.f * progress; };
        auto high = .5f, low = 1.f;
        if (height >= SunElevation(high, false)) return day_hour(high);
        if (height <= SunElevation(low, false)) return day_hour(low);
        for (auto i = 0; i < 24; ++i) {
            const auto middle = (high + low) * .5f;
            (SunElevation(middle, false) > height ? high : low) = middle;
        }
        return day_hour((high + low) * .5f);
    }

    float CurrentHour(const EnvironmentSettings& settings, const double now)
    {
        if (FollowsMapSun(settings)) return MapHour();
        switch (static_cast<ClockMode>(settings.clock_mode)) {
            case ClockMode::Cycle: return static_cast<float>(WrapHours(CycleHours(settings, now)));
            case ClockMode::Fixed: return settings.fixed_hour;
            default: return static_cast<float>(LocalHours());
        }
    }

    CloudKind ForecastCloudKind(const Biome biome, const uint32_t cell, const Region front)
    {
        const auto roll = MixBits(cell ^ ((static_cast<uint32_t>(front) + 11u) * 0x7f4a7c15u)) % 100;
        if (biome == Biome::Volcanic) return CloudKind::Cumulonimbus;
        if (biome == Biome::Snow) return roll < 32 ? CloudKind::Altostratus : roll < 53 ? CloudKind::Lenticular : roll < 73 ? CloudKind::Altocumulus : roll < 88 ? CloudKind::Cirrus : CloudKind::Stratus;
        switch (biome) {
            case Biome::Desert: return roll < 55 ? CloudKind::Altocumulus : CloudKind::Cirrus;
            case Biome::Jungle: return roll < 46 ? CloudKind::Cumulus : roll < 78 ? CloudKind::Cumulonimbus : CloudKind::Altocumulus;
            case Biome::Urban: return roll < 50 ? CloudKind::Stratus : CloudKind::Altocumulus;
            case Biome::Coast: return roll < 62 ? CloudKind::Cumulus : CloudKind::Altocumulus;
            default: return roll < 58 ? CloudKind::Cumulus : roll < 85 ? CloudKind::Altocumulus : CloudKind::Stratus;
        }
    }

    float AdvanceCloudTravel(const double now, const float rate)
    {
        static double travelled = 0.;
        static double previous = now;
        const auto elapsed = now - previous;
        previous = now;
        if (elapsed > 0. && elapsed < 5.) travelled = std::fmod(travelled + elapsed * rate, kCloudOrbitSeconds);
        return static_cast<float>(travelled);
    }

    void EvaluateSun(EnvironmentState& state)
    {
        const auto hour = state.hour;
        const auto is_night = hour < 6.f || hour >= 20.f;
        const auto evening = Smoothstep(19.1f, 21.5f, hour);
        state.day = Smoothstep(5.f, 8.f, hour) * (1.f - Smoothstep(17.5f, 21.f, hour));
        state.night = (1.f - Smoothstep(4.8f, 6.6f, hour)) + evening;
        state.dawn = Smoothstep(4.8f, 6.1f, hour) * (1.f - Smoothstep(6.1f, 9.3f, hour));
        state.dusk = Smoothstep(16.1f, 19.1f, hour) * (1.f - evening);

        const auto progress = is_night ? (hour < 6.f ? hour + 4.f : hour - 20.f) / 10.f : (hour - 6.f) / 14.f;
        SetSun(state, 83.f + 160.f * progress, SunElevation(progress, is_night));
    }

    void EvaluateClouds(const EnvironmentSettings& settings, const Climate& climate, const double now, EnvironmentState& state)
    {
        const auto front = now / kCloudCellSeconds;
        const auto cell = static_cast<uint32_t>(std::floor(front));
        const auto blend = Smoothstep(0.f, .14f, static_cast<float>(front - std::floor(front)));
        const auto humidity = std::lerp(.65f, climate.mist, state.climate_mix);
        state.cloud_cover = Saturate(.45f * std::lerp(1.f, climate.cloud_coverage, state.climate_mix));
        state.fog = settings.haze ? Saturate(humidity * (.52f * state.dawn + .12f * state.night)) : 0.f;
        state.wind = Saturate(.3f * std::lerp(1.f, climate.wind, state.climate_mix));

        const auto select_family = [&](const uint32_t slot) {
            const auto kind = settings.cloud_kind ? static_cast<CloudKind>(settings.cloud_kind) : ForecastCloudKind(state.profile.biome, slot, climate.weather_front);
            return static_cast<size_t>(kind) - 1;
        };
        const auto from = select_family(cell - 1);
        const auto to = select_family(cell);
        state.cloud_families.fill(0.f);
        state.cloud_families[from] += 1.f - blend;
        state.cloud_families[to] += blend;

        const auto& low = kCloudLayers[from];
        const auto& high = kCloudLayers[to];
        const auto layer = [&](float CloudLayer::*member) { return std::lerp(low.*member, high.*member, blend); };
        state.cloud_opacity = layer(&CloudLayer::opacity) * (.82f + .18f * state.cloud_cover);
        state.cloud_light = layer(&CloudLayer::light);
        state.cloud_thickness = layer(&CloudLayer::thickness);
        state.cloud_cutoff = layer(&CloudLayer::base) - .34f * state.cloud_cover;
        state.cloud_inverse_width = 1.f / layer(&CloudLayer::width);
        state.cloud_scale = std::lerp(1.f, climate.cloud_scale, state.climate_mix) * layer(&CloudLayer::scale);

        const auto rate = settings.cloud_speed * std::lerp(1.f, climate.wind, state.climate_mix) * layer(&CloudLayer::speed) * (.96f + 1.27f * state.wind);
        constexpr auto orbit_radius = static_cast<float>(kCloudOrbitSeconds) / (2.f * kPi);
        const auto phase = AdvanceCloudTravel(now, rate) / orbit_radius;
        const auto dx = std::sin(phase) * orbit_radius;
        const auto dy = (1.f - std::cos(phase)) * orbit_radius;
        state.cloud_x = .004f * dx - .0015f * dy;
        state.cloud_y = .0015f * dx + .004f * dy;
    }

    float CloudOpacityAt(const EnvironmentState& state, const float x, const float y)
    {
        float mass = 0.f;
        if (!SkyTextures::SampleCloudMass(state.cloud_families, x * .125f, y * .125f, &mass)) return 0.f;
        return Saturate(Smoothstep(0.f, 1.f, (mass - state.cloud_cutoff) * state.cloud_inverse_width) * state.cloud_opacity);
    }

    float LightThroughClouds(const EnvironmentState& state)
    {
        const auto& light = state.light_direction;
        const auto height = std::max(0.f, light.b);
        const auto projection = state.cloud_scale / (height + kCloudProjection);
        const auto x = 1.83f * projection * light.r + state.cloud_x;
        const auto y = 1.83f * projection * light.g + state.cloud_y;
        const auto radius = .027f * projection;
        const auto& frame = state.cloud_frame;
        const auto opacity_at = [&](const float dx, const float dy) {
            return CloudOpacityAt(state, frame[0] * (x + dx) + frame[1] * (y + dy), frame[2] * (x + dx) + frame[3] * (y + dy));
        };
        const auto opacity = .5f * opacity_at(0.f, 0.f) + .125f * (opacity_at(radius, 0.f) + opacity_at(-radius, 0.f) + opacity_at(0.f, radius) + opacity_at(0.f, -radius));
        return (1.f - .84f * opacity * Smoothstep(.003f, .128f, height)) * (1.f - .73f * Smoothstep(.12f, .9f, state.cloud_cover));
    }

    void EvaluateLight(const EnvironmentSettings& settings, const Climate& climate, EnvironmentState& state)
    {
        if (state.light_visibility <= 0.f) return;
        const auto is_night = state.hour < 6.f || state.hour >= 20.f;
        const auto transmission = settings.clouds ? LightThroughClouds(state) : 1.f;
        const auto rays = std::lerp(1.f, GetAirPalette(climate.air).shafts * climate.rays, state.climate_mix);
        if (!is_night) {
            const auto low_sun = std::max(state.dawn, state.dusk);
            state.sun_gain = state.light_visibility * transmission * (1.f - .5f * state.fog);
            state.ray_gain = settings.sun_rays * rays * state.light_visibility * (.37f + .63f * low_sun) * transmission * (.85f + .28f * state.fog);
            return;
        }
        if (!settings.moonlight) return;
        const auto envelope = state.light_visibility * state.night * (.55f + .45f * Smoothstep(.17f, .71f, state.light_direction.b));
        state.moon_envelope = envelope * std::min(1.f, settings.moon_strength * 2.f);
        state.moon_transmission = Saturate(transmission * (1.f - .38f * state.fog));
        state.moon_gain = Saturate(settings.moon_strength * envelope * state.moon_transmission);
        state.ray_gain = settings.moon_rays * rays * state.moon_gain * (.76f + .36f * state.fog);
    }

    void EvaluateAurora(const EnvironmentSettings& settings, const double now, EnvironmentState& state)
    {
        const auto mode = static_cast<AuroraMode>(settings.aurora_mode);
        const auto chance = GetAuroraChance(state.map_id);
        if (!AuroraPossible(settings, state.map_id) || state.night <= .3f) return;
        const auto hours = static_cast<ClockMode>(settings.clock_mode) == ClockMode::Cycle ? CycleHours(settings, now) : now / 3600.;
        const auto seed = MixBits(static_cast<uint32_t>(static_cast<int64_t>(std::floor((hours - 12.) / 24.))) ^ 0x62a712b5u);
        if (mode == AuroraMode::Automatic && seed % 100u >= chance) return;
        const auto clouds = settings.clouds ? state.cloud_cover : 0.f;
        const auto clarity = (1.f - .86f * Smoothstep(.25f, .97f, clouds)) * (1.f - .83f * state.fog);
        state.aurora_gain = settings.aurora_strength * Smoothstep(.3f, .985f, state.night) * clarity;
        state.aurora_seed = static_cast<float>((seed >> 9) & 0xffffu) / 65536.f;
    }
} // namespace

namespace EnvironmentAndLighting {
    bool AuroraPossible(const EnvironmentSettings& settings, const GW::Constants::MapID map_id)
    {
        const auto mode = static_cast<AuroraMode>(settings.aurora_mode);
        return mode == AuroraMode::Always || (mode == AuroraMode::Automatic && GetAuroraChance(map_id));
    }


    const char* GetCloudKindName(const CloudKind kind) { return kCloudKindNames[static_cast<size_t>(kind)]; }

    void SetClock(EnvironmentSettings& settings, const ClockMode mode, const float hour)
    {
        settings.clock_mode = static_cast<int>(mode);
        settings.fixed_hour = std::clamp(hour, 0.f, 23.99f);
        settings.cycle_offset_hours = 0.f;
        settings.cycle_offset_hours = static_cast<float>(WrapHours(hour - CycleHours(settings, UtcSeconds())));
    }

    EnvironmentState EvaluateEnvironment(const EnvironmentSettings& settings, const GW::Constants::MapID map_id)
    {
        EnvironmentState state;
        const auto now = UtcSeconds();
        state.map_id = map_id;
        state.hour = CurrentHour(settings, now);
        state.profile = GetMapProfile(map_id);
        state.active = true;
        const auto place_sun = [&] {
            if (settings.place_sun) SetSun(state, settings.sun_azimuth, settings.sun_elevation);
        };
        if (!settings.change_time && !settings.clouds && !settings.sun_and_moon) {
            state.hour = 13.f;
            EvaluateSun(state);
            SetSun(state, 180.f, kGameShadowSunHeight);
            place_sun();
            state.sun_gain = state.light_visibility;
            return state;
        }

        const auto forced_region = static_cast<Region>(settings.region);
        if (forced_region != Region::Automatic && forced_region < Region::Indoors) state.profile = {forced_region, GetDefaultBiome(forced_region)};

        state.cycle = true;
        state.seconds = static_cast<float>(std::fmod(now, 3600.));
        state.climate_mix = Saturate(settings.ambience);

        const auto& climate = GetClimate(state.profile, map_id);

        EvaluateSun(state);
        if (FollowsMapSun(settings)) SetSun(state, 180.f, kGameShadowSunHeight);
        place_sun();
        EvaluateClouds(settings, climate, now, state);
        // Without our clouds drawn, no cloud of ours greys the scene.
        if (!settings.clouds) state.cloud_cover = 0.f;
        EvaluateLight(settings, climate, state);
        EvaluateAurora(settings, now, state);
        return state;
    }
} // namespace EnvironmentAndLighting
