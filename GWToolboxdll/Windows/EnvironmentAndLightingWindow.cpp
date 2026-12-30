#include "stdafx.h"

#include <GWCA/Managers/RenderMgr.h>

#include <ImGuiAddons.h>
#include <Utils/SettingsRegistry.h>
#include <Windows/EnvironmentAndLighting/EventLog.h>
#include <Windows/EnvironmentAndLighting/FlameLights.h>
#include <Windows/EnvironmentAndLighting/GameSky.h>
#include <Windows/EnvironmentAndLighting/MapModels.h>
#include <Windows/EnvironmentAndLighting/SceneRenderer.h>
#include <Windows/EnvironmentAndLighting/SkyTextures.h>
#include <Windows/EnvironmentAndLightingWindow.h>

namespace {
    using namespace EnvironmentAndLighting;

    const ImVec4 kGold = {.99f, .79f, .46f, 1.f};
    const ImVec4 kMuted = {.65f, .73f, .78f, 1.f};

    bool effects_enabled = false;
    bool advanced = false;
    EnvironmentSettings environment;
    ImageSettings image;
    WaterSettings water;
    LightSettings lights;
    ShadowSettings shadows;
    const EnvironmentSettings kEnvironmentDefaults;
    const ImageSettings kImageDefaults;
    const WaterSettings kWaterDefaults;
    const LightSettings kLightDefaults;
    const ShadowSettings kShadowDefaults;

    void ForEachSetting(const auto& add)
    {
        add("effects_enabled", effects_enabled);
        add("advanced", advanced);
        add("clouds", environment.clouds);
        add("sun_and_moon", environment.sun_and_moon);
        add("map_canopy", environment.map_canopy);
        add("map_clouds", environment.map_clouds);
        add("stars", environment.stars);
        add("milky_way", environment.milky_way);
        add("moonlight", environment.moonlight);
        add("haze", environment.haze);
        add("change_time", environment.change_time);
        add("clock_mode", environment.clock_mode);
        add("cycle_minutes", environment.cycle_minutes);
        add("cycle_offset_hours", environment.cycle_offset_hours);
        add("fixed_hour", environment.fixed_hour);
        add("place_sun", environment.place_sun);
        add("sun_azimuth", environment.sun_azimuth);
        add("sun_elevation", environment.sun_elevation);
        add("region", environment.region);
        add("cloud_kind", environment.cloud_kind);
        add("aurora_mode", environment.aurora_mode);
        add("cloud_speed", environment.cloud_speed);
        add("style_strength", environment.style_strength);
        add("ambience", environment.ambience);
        add("sun_rays", environment.sun_rays);
        add("sun_glow", environment.sun_glow);
        add("moon_rays", environment.moon_rays);
        add("moon_strength", environment.moon_strength);
        add("night_light", environment.night_light);
        add("galaxy_strength", environment.galaxy_strength);
        add("galaxy_angle", environment.galaxy_angle);
        add("aurora_strength", environment.aurora_strength);
        add("water", water.enabled);
        add("water_strength", water.strength);
        add("water_ripples", water.ripples);
        add("water_speed", water.speed);
        add("water_sparkle", water.sparkle);
        add("water_tint", water.tint);
        add("fire_lights", lights.enabled);
        add("fire_light_strength", lights.intensity);
        add("fire_light_radius", lights.radius);
        add("fire_light_flicker", lights.flicker);
        add("fire_light_count", lights.max_lights);
        add("fire_light_distance", lights.distance);
        add("shadows", shadows.enabled);
        add("shadow_strength", shadows.strength);
        add("shadow_tint", shadows.shade_tint);
        add("shadow_contact_hardening", shadows.contact_hardening);
        add("shadow_distance", shadows.distance);
        add("character_shadows", shadows.characters);
        add("character_shadow_distance", shadows.character_distance);
        add("replace_game_shadows", shadows.replace_native);
        add("high_resolution_shadows", shadows.high_resolution);
        add("spell_lights", lights.effects);
        add("glow_lights", lights.glowing);
        add("light_glow", lights.glow);
        add("shiny_highlights", lights.highlights);
        add("fire_shadows", shadows.light_shadows);
        add("sharpening", image.sharpen);
        add("sharpening_strength", image.sharpen_strength);
        add("grade", image.grade);
        add("exposure", image.exposure);
        add("contrast", image.contrast);
        add("saturation", image.saturation);
        add("warmth", image.warmth);
        add("eye_adaptation", image.eye_adaptation);
    }

    void RegisterSettings(ToolboxModule* module)
    {
        ForEachSetting([module](const std::string_view key, auto& value) { SettingsRegistry::RegisterField(module, key, &value); });
    }

    void ClampSettings()
    {
        const auto clamp_choice = [](int& value, const auto count) { value = std::clamp(value, 0, static_cast<int>(count) - 1); };
        clamp_choice(environment.clock_mode, ClockMode::Count);
        clamp_choice(environment.cloud_kind, CloudKind::Count);
        clamp_choice(environment.aurora_mode, AuroraMode::Count);
        environment.sun_azimuth = std::clamp(environment.sun_azimuth, 0.f, 360.f);
        environment.sun_elevation = std::clamp(environment.sun_elevation, -5.f, 90.f);
        clamp_choice(environment.region, Region::Indoors);
        environment.cycle_minutes = std::clamp(environment.cycle_minutes, 10.f, 1440.f);
        lights.radius = std::clamp(lights.radius, 150.f, 800.f);
        lights.intensity = std::clamp(lights.intensity, 0.f, 5.f);
        lights.glow = std::clamp(lights.glow, 0.f, 1.f);
        lights.highlights = std::clamp(lights.highlights, 0.f, 2.f);
        lights.max_lights = std::clamp(lights.max_lights, 1, static_cast<int>(kMaxPointLights));
        lights.distance = std::clamp(lights.distance, 1000.f, 10000.f);
        shadows.strength = std::clamp(shadows.strength, 0.f, 1.f);
        shadows.shade_tint = std::clamp(shadows.shade_tint, 0.f, 1.f);
        shadows.contact_hardening = std::clamp(shadows.contact_hardening, 0.f, 2.f);
        shadows.distance = std::clamp(shadows.distance, 1200.f, 4800.f);
        shadows.character_distance = std::clamp(shadows.character_distance, 400.f, 3000.f);
    }

    bool IsRendering()
    {
        const auto status = SceneRenderer::GetStatus();
        return status == RendererStatus::Rendering || status == RendererStatus::OwnSky;
    }

    const char* GetStatusText()
    {
        switch (SceneRenderer::GetStatus()) {
            case RendererStatus::Off: return "Effects are off.";
            case RendererStatus::WaitingForWorld: return "Waiting for a map to load.";
            case RendererStatus::Preparing: return SkyTextures::IsBaking() ? "Preparing the cloud and star textures. This happens once." : "Preparing the effects.";
            case RendererStatus::NoDepthSurface: return "The game's depth buffer has not been found. Restart the game if this stays.";
            case RendererStatus::NoWorldDraw: return "Waiting for the game to draw the world.";
            case RendererStatus::OwnSky:
                return "The game keeps its own sky and time of day. Lighting and shadows follow the game's sun.";
            case RendererStatus::Multisampled:
            case RendererStatus::DepthUnavailable:
            case RendererStatus::DeviceError: return SceneRenderer::GetFailure();
            default: return SkyTextures::IsBaking() ? "Preparing the cloud and star textures. This happens once." : nullptr;
        }
    }

    const char* GetPhaseName(const float hour)
    {
        if (hour < 5.f || hour >= 21.f) return "Night";
        if (hour < 8.f) return "Dawn";
        return hour < 18.f ? "Day" : "Dusk";
    }

    void DrawHeading(const char* title)
    {
        ImGui::Spacing();
        ImGui::TextColored(kGold, "%s", title);
        ImGui::Separator();
    }

    template <typename E>
    void DrawChoice(const char* label, int& value, const E count, const char* (*get_name)(E))
    {
        if (!ImGui::BeginCombo(label, get_name(static_cast<E>(value)))) return;
        for (auto i = 0; i < static_cast<int>(count); ++i) {
            if (ImGui::Selectable(get_name(static_cast<E>(i)), value == i)) value = i;
        }
        ImGui::EndCombo();
    }

    void DrawClock()
    {
        const auto& state = SceneRenderer::GetEnvironment();
        const auto minute = static_cast<int>(state.hour * 60.f) % 1440;
        const auto origin = ImGui::GetCursorScreenPos();
        const auto card_height = ImGui::GetFrameHeight() * 1.8f;
        const auto card_width = ImGui::GetContentRegionAvail().x;
        const auto text_y = origin.y + (card_height - ImGui::GetTextLineHeight()) * .5f;
        const ImVec2 center = {origin.x + card_height * .5f, origin.y + card_height * .5f};
        const auto radius = card_height * .2f;
        constexpr auto card_color = IM_COL32(23, 43, 54, 255);
        const auto draw_list = ImGui::GetWindowDrawList();
        draw_list->AddRectFilled(origin, {origin.x + card_width, origin.y + card_height}, card_color, 6.f);
        if (state.hour < 6.f || state.hour >= 20.f) {
            draw_list->AddCircleFilled(center, radius, IM_COL32(193, 219, 253, 255));
            draw_list->AddCircleFilled({center.x + radius * .4f, center.y - radius * .3f}, radius * .8f, card_color);
        }
        else {
            constexpr auto sun_color = IM_COL32(251, 202, 119, 255);
            draw_list->AddCircleFilled(center, radius * .7f, sun_color);
            for (auto ray = 0; ray < 8; ++ray) {
                const auto angle = IM_PI * .25f * ray;
                const ImVec2 direction = {std::cos(angle), std::sin(angle)};
                draw_list->AddLine({center.x + direction.x * radius, center.y + direction.y * radius}, {center.x + direction.x * radius * 1.4f, center.y + direction.y * radius * 1.4f}, sun_color, 1.5f);
            }
        }
        char text[48];
        snprintf(text, sizeof(text), "%02d:%02d   %s", minute / 60, minute % 60, GetPhaseName(state.hour));
        draw_list->AddText({origin.x + card_height, text_y}, IM_COL32(240, 246, 244, 255), text);

        auto default_cycle = environment.clock_mode == static_cast<int>(ClockMode::Cycle) && environment.cycle_minutes == kEnvironmentDefaults.cycle_minutes;
        constexpr auto label = "3-hour cycle";
        const auto toggle_width = ImGui::GetFrameHeight() + ImGui::GetStyle().ItemInnerSpacing.x + ImGui::CalcTextSize(label).x + ImGui::GetStyle().FramePadding.x;
        ImGui::SetCursorScreenPos({origin.x + card_width - toggle_width, origin.y + (card_height - ImGui::GetFrameHeight()) * .5f});
        if (ImGui::Checkbox(label, &default_cycle)) {
            if (default_cycle) environment.cycle_minutes = kEnvironmentDefaults.cycle_minutes;
            SetClock(environment, default_cycle ? ClockMode::Cycle : ClockMode::Map, state.hour);
        }
        ImGui::SetCursorScreenPos({origin.x, origin.y + card_height});
        ImGui::Dummy({card_width, 0.f});
    }

    struct PerformanceProfile {
        const char* name;
        const char* summary;
        bool high_resolution_shadows;
        float shadow_distance;
        bool character_shadows;
        int lights_at_once;
        bool light_shadows;
    };

    constexpr PerformanceProfile kProfiles[] = {
        {"Quality", "4096 shadows, 2400 shadow distance, 16 lights with shadows.", true, 2400.f, true, 16, true},
        {"Balanced", "2048 shadows, 2400 shadow distance, 12 lights with shadows.", false, 2400.f, true, 12, true},
        {"Smooth", "2048 shadows, 1800 shadow distance, 8 lights with shadows.", false, 1800.f, true, 8, true},
        {"Speed", "2048 shadows, 1400 shadow distance, game character shadows, 4 lights without shadows.", false, 1400.f, false, 4, false},
    };

    bool UsesProfile(const PerformanceProfile& profile)
    {
        return shadows.high_resolution == profile.high_resolution_shadows && shadows.distance == profile.shadow_distance && shadows.characters == profile.character_shadows &&
               lights.max_lights == profile.lights_at_once && shadows.light_shadows == profile.light_shadows;
    }

    void DrawPerformance()
    {
        const auto active = std::ranges::find_if(kProfiles, UsesProfile);
        if (!ImGui::BeginCombo("Performance", active == std::end(kProfiles) ? "Custom" : active->name)) return;
        for (const auto& profile : kProfiles) {
            if (ImGui::Selectable(profile.name, &profile == active)) {
                shadows.high_resolution = profile.high_resolution_shadows;
                shadows.distance = profile.shadow_distance;
                shadows.characters = profile.character_shadows;
                lights.max_lights = profile.lights_at_once;
                shadows.light_shadows = profile.light_shadows;
            }
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", profile.summary);
        }
        ImGui::EndCombo();
    }

    void DrawSharpening()
    {
        ImGui::Checkbox("Sharpening", &image.sharpen);
        ImGui::SameLine();
        ImGui::SetNextItemWidth(-1.f);
        ImGui::SliderPercentWithDefault("##sharpen_strength", &image.sharpen_strength, 0.f, 1.f, kImageDefaults.sharpen_strength);
    }

    void DrawNormalPage()
    {
        DrawClock();
        DrawHeading("SKY");
        ImGui::Checkbox("Custom clouds", &environment.clouds);
        ImGui::SameLine();
        ImGui::Checkbox("Sun and moon", &environment.sun_and_moon);
        DrawHeading("ATMOSPHERE");
        ImGui::SliderPercentWithDefault("Regional ambience", &environment.ambience, 0.f, 1.f, kEnvironmentDefaults.ambience);
        ImGui::SliderPercentWithDefault("Night brightness", &environment.night_light, 0.f, 1.f, kEnvironmentDefaults.night_light);
        ImGui::Checkbox("Improved rivers and lakes", &water.enabled);
        ImGui::Checkbox("Light from fires and glows", &lights.enabled);
        ImGui::Checkbox("Sun and moon shadows", &shadows.enabled);
        DrawHeading("IMAGE QUALITY");
        DrawPerformance();
        ImGui::ShowHelp("Sets shadow resolution and distance, and how many lights light their surroundings. Changing any of these on the advanced pages shows Custom.");
        DrawSharpening();
    }

    void DrawTimePage()
    {
        constexpr const char* modes[] = {"System time", "Accelerated cycle", "Fixed time", "The map's own time"};
        auto hour = SceneRenderer::GetEnvironment().hour;
        auto mode = environment.clock_mode;
        if (ImGui::Checkbox("Change the time of day", &environment.change_time) && environment.change_time) SetClock(environment, ClockMode::Map, hour);
        ImGui::ShowHelp("Replaces the game's time of day with a day and night cycle, starting from the time the map's own sun shows. The game's own sky is tinted by the hour. Turn it off to hold the map's own time: the sun then sits where the game's own shadows put it, so shadows fall where the game's would.");
        ImGui::BeginDisabled(!environment.change_time);
        if (ImGui::Combo("Clock", &mode, modes, std::size(modes))) SetClock(environment, static_cast<ClockMode>(mode), hour);
        if (mode == static_cast<int>(ClockMode::Cycle)) {
            auto minutes = environment.cycle_minutes;
            if (ImGui::SliderFloatWithDefault("Length of a day", &minutes, 10.f, 1440.f, kEnvironmentDefaults.cycle_minutes, "%.0f min", ImGuiSliderFlags_AlwaysClamp | ImGuiSliderFlags_Logarithmic)) {
                environment.cycle_minutes = minutes;
                SetClock(environment, ClockMode::Cycle, hour);
            }
        }
        if (mode != static_cast<int>(ClockMode::System) && mode != static_cast<int>(ClockMode::Map) && ImGui::SliderFloat("Time of day", &hour, 0.f, 23.99f, "%.2f h", ImGuiSliderFlags_AlwaysClamp)) SetClock(environment, static_cast<ClockMode>(mode), hour);
        ImGui::EndDisabled();
        DrawHeading("SUN");
        ImGui::Checkbox("Place the sun yourself", &environment.place_sun);
        ImGui::ShowHelp("Fixes the sun (or the moon at night) at a direction and height of your choosing instead of following the time of day.");
        if (environment.place_sun) {
            ImGui::SliderFloatWithDefault("Direction", &environment.sun_azimuth, 0.f, 360.f, kEnvironmentDefaults.sun_azimuth, "%.0f degrees", ImGuiSliderFlags_AlwaysClamp);
            ImGui::SliderFloatWithDefault("Height", &environment.sun_elevation, -5.f, 90.f, kEnvironmentDefaults.sun_elevation, "%.0f degrees", ImGuiSliderFlags_AlwaysClamp);
        }
        const auto& light = SceneRenderer::GetEnvironment().light_direction;
        const auto sun_direction = std::fmod(std::atan2(light.g, light.r) * 180.f / DirectX::XM_PI + 360.f, 360.f);
        const auto sun_height = std::asin(std::clamp(light.b, -1.f, 1.f)) * 180.f / DirectX::XM_PI;
        ImGui::TextDisabled("Sun direction %.0f degrees, height %.0f degrees", sun_direction, sun_height);
        ImGui::SliderPercentWithDefault("Sun rays", &environment.sun_rays, 0.f, 1.5f, kEnvironmentDefaults.sun_rays);
        ImGui::SliderPercentWithDefault("Sun glow", &environment.sun_glow, 0.f, 1.f, kEnvironmentDefaults.sun_glow);
        DrawHeading("MOON AND NIGHT");
        ImGui::Checkbox("Moonlight", &environment.moonlight);
        ImGui::SliderPercentWithDefault("Moon strength", &environment.moon_strength, 0.f, 1.f, kEnvironmentDefaults.moon_strength);
        ImGui::SliderPercentWithDefault("Moon rays", &environment.moon_rays, 0.f, 1.5f, kEnvironmentDefaults.moon_rays);
        ImGui::SliderPercentWithDefault("Night brightness", &environment.night_light, 0.f, 1.f, kEnvironmentDefaults.night_light);
    }

    void DrawSkyPage()
    {
        constexpr const char* aurora_modes[] = {"In the far north", "Every night", "Never"};
        ImGui::Checkbox("Sun and moon", &environment.sun_and_moon);
        ImGui::ShowHelp("Draws the sun, or the moon at night, where the time of day puts it, in place of the sun the game paints on its sky.");
        const auto has_canopy = EnvironmentAndLighting::GameSky::MapHasCanopy();
        ImGui::BeginDisabled(!has_canopy);
        ImGui::Checkbox("Map's canopy", &environment.map_canopy);
        ImGui::EndDisabled();
        if (!has_canopy && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("This map draws no canopy across its sky.");
        if (has_canopy) ImGui::ShowHelp("Some maps, such as Arborstone, draw a canopy of branches across the sky. Turn this off to see open sky through it.");
        ImGui::SameLine();
        auto map_clouds = environment.map_clouds && !environment.clouds;
        ImGui::BeginDisabled(environment.clouds);
        if (ImGui::Checkbox("Map's clouds", &map_clouds)) environment.map_clouds = map_clouds;
        ImGui::EndDisabled();
        if (environment.clouds && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("Custom clouds take the place of the map's own.");
        if (!environment.clouds) ImGui::ShowHelp("Shows the clouds the game draws on this map. Turn it off for a clear sky.");
        DrawHeading("CLOUDS");
        ImGui::Checkbox("Custom clouds", &environment.clouds);
        ImGui::ShowHelp("Draws drifting clouds, lit by the time of day, in place of the map's own. Turn it off to bring back Map's clouds.");
        DrawChoice("Cloud type", environment.cloud_kind, CloudKind::Count, GetCloudKindName);
        ImGui::SliderPercentWithDefault("Cloud speed", &environment.cloud_speed, 0.f, 3.f, kEnvironmentDefaults.cloud_speed);
        DrawHeading("NIGHT SKY");
        ImGui::Checkbox("Stars", &environment.stars);
        ImGui::SameLine();
        ImGui::Checkbox("Milky Way", &environment.milky_way);
        ImGui::SliderPercentWithDefault("Milky Way brightness", &environment.galaxy_strength, 0.f, 1.f, kEnvironmentDefaults.galaxy_strength);
        ImGui::SliderFloatWithDefault("Milky Way angle", &environment.galaxy_angle, -180.f, 180.f, kEnvironmentDefaults.galaxy_angle, "%.0f deg", ImGuiSliderFlags_AlwaysClamp);
        ImGui::Combo("Northern lights", &environment.aurora_mode, aurora_modes, std::size(aurora_modes));
        ImGui::SliderPercentWithDefault("Northern lights brightness", &environment.aurora_strength, 0.f, 2.f, kEnvironmentDefaults.aurora_strength);
    }

    void DrawAtmospherePage()
    {
        DrawChoice("Climate", environment.region, Region::Indoors, GetRegionName);
        ImGui::ShowHelp("Automatic follows the map. Maps with an indoor or special sky keep their own sky and time of day;\nlighting and shadows still apply there.");
        ImGui::Checkbox("Distance haze", &environment.haze);
        ImGui::SliderPercentWithDefault("Regional ambience", &environment.ambience, 0.f, 1.f, kEnvironmentDefaults.ambience);
        ImGui::SliderPercentWithDefault("Painted light", &environment.style_strength, 0.f, 1.f, kEnvironmentDefaults.style_strength);
    }

    void DrawWaterPage()
    {
        ImGui::Checkbox("Improved rivers and lakes", &water.enabled);
        ImGui::BeginDisabled(!water.enabled);
        ImGui::SliderPercentWithDefault("Strength", &water.strength, 0.f, 1.f, kWaterDefaults.strength);
        ImGui::SliderPercentWithDefault("Ripples", &water.ripples, 0.f, 2.f, kWaterDefaults.ripples);
        ImGui::SliderPercentWithDefault("Flow speed", &water.speed, 0.f, 3.f, kWaterDefaults.speed);
        ImGui::SliderPercentWithDefault("Sun and moon glitter", &water.sparkle, 0.f, 1.f, kWaterDefaults.sparkle);
        ImGui::SliderPercentWithDefault("Colour", &water.tint, 0.f, 1.f, kWaterDefaults.tint);
        ImGui::EndDisabled();
        if (water.enabled && IsRendering() && !WaterMaterial::GetDrawCount()) ImGui::TextColored(kMuted, "No supported water in view.");
    }

    void DrawLightsPage()
    {
        ImGui::Checkbox("Light from fires and glows", &lights.enabled);
        ImGui::BeginDisabled(!lights.enabled);
        ImGui::SliderPercentWithDefault("Brightness", &lights.intensity, 0.f, 5.f, kLightDefaults.intensity);
        ImGui::SliderFloatWithDefault("Light reach", &lights.radius, 150.f, 800.f, kLightDefaults.radius, "%.0f");
        ImGui::Checkbox("Firelight flicker", &lights.flicker);
        ImGui::SliderIntWithDefault("Lights at once", &lights.max_lights, 1, static_cast<int>(kMaxPointLights), kLightDefaults.max_lights, "%d", ImGuiSliderFlags_AlwaysClamp);
        ImGui::SliderFloatWithDefault("Light distance", &lights.distance, 1000.f, 10000.f, kLightDefaults.distance, "%.0f", ImGuiSliderFlags_AlwaysClamp);
        ImGui::ShowHelp("How far from the camera fires, glowing objects and spell effects still light the scene. Lights fade out towards this distance rather than popping in.");
        ImGui::Checkbox("Lights cast shadows", &shadows.light_shadows);
        ImGui::Checkbox("Light from glowing effects", &lights.effects);
        ImGui::Checkbox("Light from glowing equipment and objects", &lights.glowing);
        ImGui::SliderPercentWithDefault("Glow around flames and spells", &lights.glow, 0.f, 1.f, kLightDefaults.glow);
        ImGui::SliderPercentWithDefault("Highlights on shiny equipment", &lights.highlights, 0.f, 2.f, kLightDefaults.highlights);
        ImGui::ShowHelp("Parts the game draws as reflective, such as polished weapons and armour, catch sharp highlights from fires, glows, the sun and the moon.");
        ImGui::ShowHelp("Fires, torches and glowing spell effects bloom softly into their surroundings.");
        ImGui::EndDisabled();
        if (lights.enabled && IsRendering()) {
            ImGui::TextColored(kMuted, "Fires found nearby: %zu, lights with shadows: %zu", FlameLights::GetTrackedCount(), SunShadows::GetLightShadowCount());
        }
    }

    void DrawShadowsPage()
    {
        ImGui::Checkbox("Sun and moon shadows", &shadows.enabled);
        ImGui::BeginDisabled(!shadows.enabled);
        ImGui::SliderPercentWithDefault("Darkness", &shadows.strength, 0.f, 1.f, kShadowDefaults.strength);
        ImGui::SliderPercentWithDefault("Softer with height", &shadows.contact_hardening, 0.f, 2.f, kShadowDefaults.contact_hardening);
        ImGui::ShowHelp("Shadows stay sharp where an object meets the ground and soften the higher the part that casts them,\nso a tree crown casts a softer shadow than a fence post.");
        ImGui::SliderPercentWithDefault("Sky colour in shade", &shadows.shade_tint, 0.f, 1.f, kShadowDefaults.shade_tint);
        ImGui::ShowHelp("Shade is lit by the blue sky rather than the sun, so it takes a cool tint, bluer when the sun is low.");
        ImGui::SliderFloatWithDefault("Distance", &shadows.distance, 1200.f, 4800.f, kShadowDefaults.distance, "%.0f");
        ImGui::Checkbox("Detailed character shadows", &shadows.characters);
        ImGui::BeginDisabled(!shadows.characters);
        ImGui::SliderFloatWithDefault("Character shadow distance", &shadows.character_distance, 400.f, 3000.f, kShadowDefaults.character_distance, "%.0f");
        ImGui::ShowHelp("How far from the camera characters get detailed shadows. Further reaches more characters,\nbut their shadows get softer and cost a little more to draw.");
        ImGui::EndDisabled();
        ImGui::Checkbox("Replace the game's own shadows", &shadows.replace_native);
        ImGui::Checkbox("High-resolution shadows", &shadows.high_resolution);
        ImGui::EndDisabled();
        if (shadows.enabled && IsRendering()) {
            ImGui::TextColored(kMuted, "Map models casting shadows: %zu", MapModels::GetInstanceCount());
        }
    }

    void DrawImagePage()
    {
        DrawSharpening();
        DrawHeading("COLOUR");
        ImGui::Checkbox("Colour grade", &image.grade);
        ImGui::BeginDisabled(!image.grade);
        ImGui::SliderFloatWithDefault("Exposure", &image.exposure, .5f, 1.5f, kImageDefaults.exposure, "%.2f", ImGuiSliderFlags_AlwaysClamp);
        ImGui::SliderFloatWithDefault("Contrast", &image.contrast, 0.f, 5.f, kImageDefaults.contrast, "%.2f", ImGuiSliderFlags_AlwaysClamp);
        ImGui::SliderFloatWithDefault("Vibrance", &image.saturation, 0.f, 10.f, kImageDefaults.saturation, "%.2f", ImGuiSliderFlags_AlwaysClamp);
        ImGui::SliderFloatWithDefault("Warmth", &image.warmth, 0.f, 10.f, kImageDefaults.warmth, "%.2f", ImGuiSliderFlags_AlwaysClamp);
        ImGui::EndDisabled();
        ImGui::Checkbox("Eye adaptation", &image.eye_adaptation);
        ImGui::ShowHelp("Walking under a roof, such as into a cave, the view starts dark and brightens over a few seconds as the eye gets used to it. Stepping back out, daylight dazzles for a moment.");
    }

    void DrawAdvancedPages()
    {
        if (!ImGui::BeginTabBar("advanced")) return;
        constexpr std::pair<const char*, void (*)()> pages[] = {{"Time", DrawTimePage}, {"Sky", DrawSkyPage}, {"Atmosphere", DrawAtmospherePage}, {"Water", DrawWaterPage}, {"Lights", DrawLightsPage}, {"Shadows", DrawShadowsPage}, {"Image", DrawImagePage}};
        for (const auto& [name, draw_page] : pages) {
            if (!ImGui::BeginTabItem(name)) continue;
            draw_page();
            ImGui::EndTabItem();
        }
        ImGui::EndTabBar();
    }
} // namespace

void EnvironmentAndLightingWindow::Initialize()
{
    ToolboxWindow::Initialize();
    RegisterSettings(this);
}

void EnvironmentAndLightingWindow::Terminate()
{
    SceneRenderer::Terminate();
    ToolboxWindow::Terminate();
}

void EnvironmentAndLightingWindow::Update(float)
{
    ClampSettings();
    if (effects_enabled != SceneRenderer::IsEnabled()) {
        const auto device = GW::Render::GetDevice();
        if (!device) return;
        if (!effects_enabled) SceneRenderer::Disable(device);
        else if (!SceneRenderer::Enable(device)) effects_enabled = false;
    }
    SceneRenderer::BeginFrame(environment, image, water, lights, shadows);
    if (!SceneRenderer::IsEnabled() || SceneRenderer::GetStatus() == RendererStatus::WaitingForWorld) return;
    static const char* status_text = nullptr;
    static clock_t status_since = 0;
    if (const auto text = GetStatusText(); text != status_text) {
        status_text = text;
        status_since = TIMER_INIT();
    }
    else if (TIMER_DIFF(status_since) > 5000) {
        EventLog.Add("%s", text ? text : "Effects are running.");
    }
}

void EnvironmentAndLightingWindow::OnDeviceReset(IDirect3DDevice9* device) { SceneRenderer::OnDeviceReset(device); }

void EnvironmentAndLightingWindow::Draw(IDirect3DDevice9*)
{
    if (!visible) return;
    ImGui::SetNextWindowSize({520.f, 480.f}, ImGuiCond_FirstUseEver);
    if (ImGui::Begin(Name(), GetVisiblePtr(), GetWinFlags())) {
        ImGui::Checkbox("Mod effects", &effects_enabled);
        ImGui::SameLine();
        ImGui::Checkbox("Advanced", &advanced);
        constexpr auto reset_label = "Reset";
        ImGui::SameLine();
        ImGui::SetCursorPosX(ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x - ImGui::CalcTextSize(reset_label).x - ImGui::GetStyle().FramePadding.x * 2.f);
        ImGui::SmallConfirmButton(reset_label, "Reset every Environment and Lighting setting to its default?", [](const bool confirmed, void*) {
            if (!confirmed) return;
            environment = {};
            image = {};
            water = {};
            lights = {};
            shadows = {};
        });
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Reset every Environment and Lighting setting to its default. Mod effects and Advanced stay as they are.");
        if (const auto text = GetStatusText()) {
            ImGui::PushStyleColor(ImGuiCol_Text, kMuted);
            ImGui::TextWrapped("%s", text);
            ImGui::PopStyleColor();
        }
        ImGui::PushItemWidth(ImGui::GetContentRegionAvail().x * .55f);
        advanced ? DrawAdvancedPages() : DrawNormalPage();
        ImGui::PopItemWidth();
        ImGui::Separator();
        EventLog.Draw("Log");
    }
    ImGui::End();
}
