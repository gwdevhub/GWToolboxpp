#pragma once

#include <Windows/EnvironmentAndLighting/Climate.h>

namespace EnvironmentAndLighting {
    enum class ClockMode : int { System, Cycle, Fixed, Map, Count };
    enum class CloudKind : int { Automatic, Cumulus, Cirrus, Stratus, Altocumulus, Lenticular, Cumulonimbus, Altostratus, Count };
    enum class AuroraMode : int { Automatic, Always, Never, Count };

    constexpr size_t kCloudFamilyCount = static_cast<size_t>(CloudKind::Count) - 1;

    struct EnvironmentSettings {
        bool clouds = true;
        bool sun_and_moon = true;
        bool map_canopy = true;
        bool map_clouds = true;
        bool stars = true;
        bool milky_way = true;
        bool moonlight = true;
        bool haze = true;
        bool change_time = true;
        int clock_mode = static_cast<int>(ClockMode::Map);
        float cycle_minutes = 180.f;
        float cycle_offset_hours = 0.f;
        float fixed_hour = 13.f;
        bool place_sun = false;
        float sun_azimuth = 200.f;
        float sun_elevation = 35.f;
        int region = static_cast<int>(Region::Automatic);
        int cloud_kind = static_cast<int>(CloudKind::Automatic);
        int aurora_mode = static_cast<int>(AuroraMode::Automatic);
        float cloud_speed = 1.f;
        float style_strength = .85f;
        float ambience = .30f;
        float sun_rays = .75f;
        float sun_glow = .30f;
        float moon_rays = .70f;
        float moon_strength = .55f;
        float night_light = .12f;
        float galaxy_strength = .59f;
        float galaxy_angle = -33.f;
        float aurora_strength = 1.f;
    };

    struct EnvironmentState {
        bool active = false;
        bool cycle = false;
        GW::Constants::MapID map_id = static_cast<GW::Constants::MapID>(0);
        MapProfile profile;
        float hour = 13.f;
        float dawn = 0.f, day = 1.f, dusk = 0.f, night = 0.f;
        Rgb light_direction;
        float light_visibility = 0.f;
        float cloud_cover = 0.f, fog = 0.f, wind = 0.f;
        std::array<float, kCloudFamilyCount> cloud_families = {1.f};
        float cloud_cutoff = .645f, cloud_inverse_width = 5.2f, cloud_thickness = 1.f, cloud_opacity = 1.f, cloud_light = 0.f;
        float cloud_scale = 1.f;
        float cloud_x = 0.f, cloud_y = 0.f;
        std::array<float, 4> cloud_frame = {1.f, 0.f, 0.f, 1.f};
        float climate_mix = 0.f;
        float ray_gain = 0.f, sun_gain = 0.f;
        float moon_gain = 0.f, moon_transmission = 1.f, moon_envelope = 0.f;
        float aurora_gain = 0.f, aurora_seed = 0.f;
        float seconds = 0.f;
    };

    constexpr float kCloudProjection = .245f;

    const char* GetCloudKindName(CloudKind kind);

    inline float Warmth(const EnvironmentState& state) { return Saturate(state.dawn + state.dusk); }
    void SetClock(EnvironmentSettings& settings, ClockMode mode, float hour);
    EnvironmentState EvaluateEnvironment(const EnvironmentSettings& settings, GW::Constants::MapID map_id);
    [[nodiscard]] bool AuroraPossible(const EnvironmentSettings& settings, GW::Constants::MapID map_id);
} // namespace EnvironmentAndLighting
