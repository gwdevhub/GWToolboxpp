#include "stdafx.h"

#include <GWCA/GameEntities/Camera.h>
#include <GWCA/Managers/CameraMgr.h>
#include <GWCA/Managers/MapMgr.h>
#include <GWCA/Managers/RenderMgr.h>
#include <GWCA/Managers/UIMgr.h>
#include <GWCA/Utilities/Hooker.h>

#include <Logger.h>
#include <Utils/GameWorldCompositor.h>
#include <Windows/GwForever/D3DResources.h>
#include <Windows/GwForever/FlameLights.h>
#include <Windows/GwForever/SceneRenderer.h>
#include <Windows/GwForever/SkyTextures.h>
#include <Windows/GwForever/Glow.h>
#include <Windows/GwForever/Gloss.h>
#include <Windows/GwForever/Lights.h>
#include <Windows/GwForever/MapModels.h>
#include <Windows/GwForever/EffectLights.h>
#include <Windows/GwForever/SunShadows.h>

#include "Shaders/finish_ps.h"
#include "Shaders/shaft_ps.h"
#include "Shaders/point_light_ps.h"
#include "Shaders/sky_day_clear_ps.h"
#include "Shaders/sky_day_clouds_ps.h"
#include "Shaders/sky_night_clear_ps.h"
#include "Shaders/sky_night_clouds_ps.h"

namespace {
    using namespace GwForever;

    constexpr DWORD kColorChannels = D3DCOLORWRITEENABLE_RED | D3DCOLORWRITEENABLE_GREEN | D3DCOLORWRITEENABLE_BLUE;


    struct DepthBuffer : RenderTexture {
        IDirect3DSurface9* game_surface = nullptr;
    };

    template <typename Fn>
    struct DeviceHook {
        Fn target = nullptr;
        Fn original = nullptr;
    };

    DeviceHook<HRESULT(WINAPI*)(IDirect3DDevice9*, IDirect3DSurface9*)> set_depth;
    DeviceHook<HRESULT(WINAPI*)(IDirect3DDevice9*, IDirect3DSurface9**)> get_depth;
    DeviceHook<HRESULT(WINAPI*)(IDirect3DDevice9*, DWORD, const D3DRECT*, DWORD, D3DCOLOR, float, DWORD)> clear;
    DeviceHook<HRESULT(WINAPI*)(IDirect3DDevice9*)> end_scene;
    DeviceHook<HRESULT(WINAPI*)(IDirect3DDevice9*, D3DPRIMITIVETYPE, UINT, UINT)> draw;
    DeviceHook<HRESULT(WINAPI*)(IDirect3DDevice9*, D3DPRIMITIVETYPE, INT, UINT, UINT, UINT, UINT)> draw_indexed;
    DeviceHook<HRESULT(WINAPI*)(IDirect3DDevice9*, D3DPRIMITIVETYPE, UINT, const void*, UINT)> draw_up;
    DeviceHook<HRESULT(WINAPI*)(IDirect3DDevice9*, D3DPRIMITIVETYPE, UINT, UINT, UINT, const void*, D3DFORMAT, const void*, UINT)> draw_indexed_up;

    bool hooks_created = false;

    bool hooks_enabled = false;
    bool resources_ready = false;
    bool was_in_world = false;
    bool enabled = false;
    bool rendering = false;
    bool world_drawn = false;
    CameraBasis frame_camera;
    bool frame_camera_valid = false;
    bool composed = false;
    bool sky_drawn = false;
    bool game_sky_drawn = false;
    bool sky_replaced = false;
    bool depth_is_ready = false;
    auto status = RendererStatus::Off;

    UINT width = 0, height = 0;
    DepthBuffer world_depth;
    RenderTexture game_readable_depth;
    const RenderTexture* scene_depth = &world_depth;
    DepthBuffer water_depth;
    IDirect3DSurface9* water_target = nullptr;
    bool water_depth_drawn = false;
    RenderTexture unlit;
    IDirect3DStateBlock9* saved_state = nullptr;

    IDirect3DPixelShader9* sky_shaders[2][2] = {};
    IDirect3DPixelShader9* finish_shader = nullptr;
    IDirect3DPixelShader9* shaft_shader = nullptr;
    IDirect3DPixelShader9* light_shader = nullptr;
    RenderTexture shadow_half, point_light, own_light;
    bool point_lights_drawn = false;
    std::vector<PointLight> light_candidates;
    RECT point_light_bounds{};

    EnvironmentSettings environment_settings;
    ImageSettings image_settings;
    EnvironmentState environment;
    float highlight_strength = 0.f;

    void ReleaseDeviceResources()
    {
        ReleaseObject(saved_state);
        for (auto* target : {&unlit, &shadow_half, &point_light, &own_light}) target->Release();
        world_depth.Release();
        ReleaseObject(world_depth.game_surface);
        game_readable_depth.Release();
        scene_depth = &world_depth;
        water_depth.Release();
        ReleaseObject(water_target);
        Glow::ReleaseDeviceResources();
        Gloss::ReleaseDeviceResources();
        resources_ready = false;
        water_depth_drawn = false;
        width = height = 0;
        depth_is_ready = world_drawn = false;
    }

    void RestoreGameDepth(IDirect3DDevice9* device)
    {
        if (!device || !world_depth.surface) return;
        IDirect3DSurface9* current = nullptr;
        if (SUCCEEDED(get_depth.original(device, &current)) && current == world_depth.surface) set_depth.original(device, world_depth.game_surface);
        ReleaseObject(current);
    }

    void Fail(const RendererStatus reason, const char* message)
    {
        if (status != reason) Log::Warning("Day and Night: %s", message);
        status = reason;
    }

    bool ReadBackBufferSize(IDirect3DDevice9* device)
    {
        if (width && height) return true;
        IDirect3DSurface9* back_buffer = nullptr;
        if (FAILED(device->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &back_buffer)) || !back_buffer) return false;
        D3DSURFACE_DESC desc{};
        back_buffer->GetDesc(&desc);
        ReleaseObject(back_buffer);
        if (desc.MultiSampleType != D3DMULTISAMPLE_NONE) {
            Fail(RendererStatus::Multisampled, "turn off the game's anti-aliasing to use the effects");
            return false;
        }
        width = desc.Width;
        height = desc.Height;
        return width && height;
    }

    IDirect3DSurface9* ToReadableDepth(IDirect3DDevice9* device, IDirect3DSurface9* surface)
    {
        if (!surface || surface == world_depth.surface || surface == game_readable_depth.surface) return surface;
        if (surface == world_depth.game_surface) return world_depth.surface;
        if (!ReadBackBufferSize(device)) return surface;

        D3DSURFACE_DESC desc{};
        if (FAILED(surface->GetDesc(&desc)) || desc.Width != width || desc.Height != height || desc.MultiSampleType != D3DMULTISAMPLE_NONE) return surface;
        // With SSAO on, the game draws the world into a readable depth of its own and samples it, so it is shared rather than replaced.
        if (desc.Format == kReadableDepthFormat) {
            IDirect3DTexture9* texture = nullptr;
            if (FAILED(surface->GetContainer(__uuidof(IDirect3DTexture9), reinterpret_cast<void**>(&texture))) || !texture) return surface;
            if (scene_depth == &game_readable_depth) scene_depth = &world_depth;
            game_readable_depth.Release();
            surface->AddRef();
            game_readable_depth.surface = surface;
            game_readable_depth.texture = texture;
            game_readable_depth.width = desc.Width;
            game_readable_depth.height = desc.Height;
            return surface;
        }
        if (world_depth.surface) return surface;
        DepthBuffer created;
        if (!created.Create(device, width, height, D3DUSAGE_DEPTHSTENCIL, kReadableDepthFormat)) {
            Fail(RendererStatus::DepthUnavailable, "this graphics device has no readable depth buffer");
            return surface;
        }
        surface->AddRef();
        created.game_surface = surface;
        world_depth = created;
        return world_depth.surface;
    }

    void AdoptCurrentDepth(IDirect3DDevice9* device)
    {
        IDirect3DSurface9* current = nullptr;
        if (FAILED(get_depth.original(device, &current)) || !current) return;
        const auto readable = ToReadableDepth(device, current);
        if (readable != current) set_depth.original(device, readable);
        ReleaseObject(current);
    }

    bool IsWorldDepthBound(IDirect3DDevice9* device)
    {
        IDirect3DSurface9* current = nullptr;
        if (FAILED(get_depth.original(device, &current)) || !current) return false;
        const auto result = current == world_depth.surface || current == game_readable_depth.surface;
        ReleaseObject(current);
        return result;
    }

    bool IsDrawingAtScreenSize(IDirect3DDevice9* device)
    {
        IDirect3DSurface9* target = nullptr;
        D3DSURFACE_DESC desc{};
        const auto result = SUCCEEDED(device->GetRenderTarget(0, &target)) && SUCCEEDED(target->GetDesc(&desc)) && desc.Width == width && desc.Height == height;
        ReleaseObject(target);
        return result;
    }

    bool IsDrawingToBackBuffer(IDirect3DDevice9* device)
    {
        IDirect3DSurface9 *target = nullptr, *back_buffer = nullptr;
        device->GetRenderTarget(0, &target);
        device->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &back_buffer);
        const auto result = target && target == back_buffer;
        ReleaseObject(target);
        ReleaseObject(back_buffer);
        return result;
    }

    bool IsScreenSpaceDraw(IDirect3DDevice9* device)
    {
        IDirect3DVertexShader9* vertex_shader = nullptr;
        device->GetVertexShader(&vertex_shader);
        if (!vertex_shader) {
            DWORD format = 0;
            return SUCCEEDED(device->GetFVF(&format)) && (format & D3DFVF_POSITION_MASK) == D3DFVF_XYZRHW;
        }
        ReleaseObject(vertex_shader);
        float m[16] = {};
        if (FAILED(device->GetVertexShaderConstantF(0, m, 4))) return false;
        const auto rotation = std::abs(m[1]) + std::abs(m[2]) + std::abs(m[4]) + std::abs(m[6]) + std::abs(m[12]) + std::abs(m[13]);
        return rotation < 1e-8f && std::abs(m[15] - 1.f) < 1e-5f;
    }

    // The interface draws in this vertex format; drawn into the world, as an agent's overhead bar is, it is not lit.
    bool IsInterfaceInWorld(IDirect3DDevice9* device)
    {
        DWORD format = 0;
        return SUCCEEDED(device->GetFVF(&format)) && format == (D3DFVF_XYZ | D3DFVF_TEX2) && !IsScreenSpaceDraw(device);
    }

    struct SkyConstants {
        Float4 screen, right, up, ahead, light, phase;
        Float4 horizon, pearl, zenith, local_rim, lamp, source, cloud_base, belt;
        Float4 air_day, air_night, region_dusk, region_rim;
        Float4 cloud_drift, cloud_frame, family_a, family_b, cloud_shape;
        Float4 options, night_sky, moon, aurora;
    };
    static_assert(sizeof(SkyConstants) == 27 * sizeof(Float4));

    struct FinishConstants {
        Float4 screen, right, up, ahead, light, phase;
        Float4 depth_range, tone, mist_day, mist_night, night, shaft, shaft_style, grade, detail, moon, point_lights, point_bounds, point_texel, shade;
    };
    static_assert(sizeof(FinishConstants) == 20 * sizeof(Float4));

    template <typename Constants>
    void FillView(const CameraBasis& camera, Constants& c)
    {
        const auto& s = environment;
        c.screen = {1.f / width, 1.f / height, 1.f / camera.scale_x, 1.f / camera.scale_y};
        c.right = Pack(camera.right);
        c.up = Pack(camera.up);
        c.ahead = Pack(camera.ahead);
        c.light = Pack(s.light_direction, s.light_visibility);
        c.phase = {s.dawn, s.day, s.dusk, s.night};
    }

    float DirectionalWeight()
    {
        return 1.f - Smoothstep(0.f, .10f, environment_settings.style_strength) * (1.f - environment.light_visibility);
    }

    SkyConstants BuildSkyConstants(const CameraBasis& camera)
    {
        const auto& s = environment;
        const auto& settings = environment_settings;
        const auto& climate = GetClimate(s.profile, s.map_id);
        const auto& palette = GetSkyPalette(s.profile, s.map_id);
        const auto& air = GetAirPalette(climate.air);
        const auto warmth = std::clamp(s.dawn + s.dusk, 0.f, 1.f);
        const auto twilight = warmth * (1.f - s.night);
        const auto overcast = s.cloud_cover;
        const auto style = settings.style_strength;
        const auto air_amount = std::clamp((settings.haze ? settings.ambience : 0.f) * (.37f + .20f * warmth + .19f * s.night), 0.f, 1.f);

        auto horizon = Mix({.77f, .85f, .92f}, {1.f, .64f, .48f}, warmth);
        horizon = Mix(horizon, {.74f, .78f, .85f}, overcast * .74f);
        horizon = Mix(horizon, Scale({.066f, .099f, .174f}, .57f + .69f * settings.night_light), s.night);
        auto pearl = Mix({.625f, .842f, .965f}, {.988f, .648f, .55f}, warmth);
        pearl = Mix(pearl, Scale({.049f, .149f, .293f}, .85f + .39f * settings.night_light), s.night);

        const auto daylight = FromHex(palette.daylight), sunset = FromHex(palette.sunset), nocturne = FromHex(palette.nocturne);
        const auto night_rim = FromHex(palette.night_rim), cloud_base = FromHex(palette.cloud_base);
        auto zenith = Mix(Mix({.21f, .46f, .74f}, climate.zenith, s.climate_mix), {.23f, .18f, .39f}, warmth);
        zenith = Mix(zenith, {cloud_base.r * .61f + .012f, cloud_base.g * .39f + .012f, cloud_base.b * .66f + .056f}, s.sky_style * warmth * .79f);
        zenith = Mix(zenith, Mix({.008f, .015f, .048f}, nocturne, s.sky_style), s.night);
        const auto source = Mix(Mix({1.f, .96f, .78f}, {1.f, .55f, .24f}, warmth), {.73f, .85f, 1.f}, s.night);
        const auto shaded_cloud = Mix({.455f, .559f, .714f}, {.254f, .218f, .397f}, warmth);
        const auto day_belt = s.day * (1.f - warmth);
        const auto galaxy_angle = settings.galaxy_angle * .0174532925f;
        const auto& families = s.cloud_families;

        SkyConstants c;
        FillView(camera, c);
        c.horizon = Pack(horizon, air_amount * (1.f - .48f * overcast));
        c.pearl = Pack(pearl, style * .54f * (1.f - .57f * overcast));
        c.zenith = Pack(zenith, style * (1.f - .64f * overcast));
        c.local_rim = Pack(Mix(Mix(daylight, sunset, warmth), night_rim, s.night), s.sky_style * (.84f - .38f * overcast));
        c.lamp = Pack(Mix(sunset, night_rim, s.night), .35f + .30f * twilight + .44f * s.night);
        c.source = Pack(source, 1.f - s.moon_envelope * (1.f - s.moon_transmission));
        c.cloud_base = Pack(Mix(shaded_cloud, Scale(cloud_base, 1.f - .425f * warmth), s.sky_style * .74f), std::lerp(1.f, .735f, overcast * overcast));
        c.belt = {-.085f * day_belt - .014f * s.night, .087f * day_belt + .028f * s.night, .081f * day_belt + .088f * s.night, 0.f};
        c.air_day = Pack(air.day, 0.f);
        c.air_night = Pack(air.night, 0.f);
        c.region_dusk = Pack(sunset, palette.cirrus);
        c.region_rim = Pack(night_rim, palette.low_glow);
        c.cloud_drift = {s.cloud_x, s.cloud_y, s.cloud_scale, kCloudProjection};
        c.cloud_frame = {s.cloud_frame[0], s.cloud_frame[1], s.cloud_frame[2], s.cloud_frame[3]};
        c.family_a = {families[0], families[1], s.cloud_opacity, s.cloud_light};
        c.family_b = {families[2], families[3], families[4], families[5]};
        c.cloud_shape = {s.cloud_cutoff, s.cloud_inverse_width, s.cloud_thickness, families[6]};
        c.options = {overcast, s.sky_style, DirectionalWeight(), palette.stars};
        c.night_sky = {settings.stars ? 1.f : 0.f, settings.milky_way ? settings.galaxy_strength : 0.f, std::cos(galaxy_angle), std::sin(galaxy_angle)};
        c.moon = {s.moon_gain, s.moon_transmission, s.moon_envelope, 0.f};
        c.aurora = {s.aurora_gain, s.aurora_seed, s.seconds / 3600.f, 0.f};
        return c;
    }

    Float4 ProjectShaft(const CameraBasis& camera)
    {
        const auto& s = environment;
        const Vector3 light = {s.light_direction.r, s.light_direction.g, s.light_direction.b};
        const auto ahead = Dot(light, camera.ahead);
        if (s.ray_gain <= 0.f || ahead <= .01f) return {};
        const auto x = .5f + .5f * camera.scale_x * Dot(light, camera.right) / ahead;
        const auto y = .5f - .5f * camera.scale_y * Dot(light, camera.up) / ahead;
        const auto border = std::min({x, 1.f - x, y, 1.f - y});
        return {x, y, s.ray_gain * Smoothstep(0.f, .055f, border), .0055f / ahead};
    }

    FinishConstants BuildFinishConstants(const CameraBasis& camera)
    {
        const auto& s = environment;
        const auto& settings = environment_settings;
        const auto& image = image_settings;
        const auto& climate = GetClimate(s.profile, s.map_id);
        const auto& air = GetAirPalette(climate.air);
        const auto warmth = std::clamp(s.dawn + s.dusk, 0.f, 1.f);
        const auto humidity = std::clamp(std::lerp(.65f, climate.mist, s.climate_mix) * .8f, 0.f, 1.f);
        const auto tone = Mix({1.f, 1.f, 1.f}, Mix({1.09f, .90f, .86f}, {1.12f, .845f, .665f}, s.dusk), warmth);
        const auto haze = settings.haze ? settings.ambience * settings.style_strength : 0.f;
        constexpr auto z_near = GameWorldCompositor::kZNear;
        constexpr auto z_far = GameWorldCompositor::kZFar;
        constexpr auto depth_scale = z_far / (z_far - z_near);

        const auto evening_reference = Smoothstep(19.1f, 21.5f, 20.f + 40.f / 60.f);
        float moon_fill = 0.f;
        if (s.moon_gain > 0.f && s.night > evening_reference) {
            const auto phase = (s.night - evening_reference) / ((1.f - evening_reference) * s.night);
            const auto headroom = std::clamp((.85f - settings.night_light) / .73f, 0.f, 1.f);
            moon_fill = phase * headroom * std::min(1.f, settings.moon_strength / .55f) * (.55f + .45f * s.moon_transmission);
        }

        FinishConstants c;
        FillView(camera, c);
        c.depth_range = {depth_scale, depth_scale * z_near, 0.f, 0.f};
        c.tone = Pack(tone, .86f + .14f * s.day);
        c.mist_day = Pack(Mix(air.day, {.41f, .86f, .873f}, .36f * humidity), .31f + .55f * humidity + .14f * s.fog);
        c.mist_night = Pack(Mix(air.night, {.058f, .414f, .876f}, .43f + .46f * humidity), .095f + .25f * s.night + .10f * warmth);
        c.night = {settings.night_light, s.cloud_cover, settings.style_strength, haze};
        c.shaft = ProjectShaft(camera);
        c.shaft_style = {s.moon_envelope, s.moon_gain > 0.f ? 0.f : settings.sun_glow, 0.f, 0.f};
        c.grade = {image.exposure, .12f * image.contrast, .02f * image.saturation, .006f * image.warmth};
        c.point_lights = {point_lights_drawn ? 1.f : 0.f, 0.f, 0.f, 0.f};
        const auto& b = point_light_bounds;
        c.point_bounds = {static_cast<float>(b.left), static_cast<float>(b.top), static_cast<float>(b.right), static_cast<float>(b.bottom)};
        c.point_texel = {1.f / static_cast<float>(point_light.width ? point_light.width : 1), 1.f / static_cast<float>(point_light.height ? point_light.height : 1), 0.f, 0.f};
        c.shade = Pack(SunShadows::ShadeColor());
        c.detail = {image.sharpen ? image.sharpen_strength : 0.f, s.cycle ? 1.f : 0.f, image.grade ? 1.f : 0.f, Glow::GetRadiance() ? 1.f : 0.f};
        c.moon = {s.moon_gain, s.moon_transmission, s.moon_envelope, moon_fill};
        return c;
    }

    bool EnsureResources(IDirect3DDevice9* device)
    {
        if (!EnsurePixelShader(device, sky_day_clear_ps, &sky_shaders[0][0]) || !EnsurePixelShader(device, sky_day_clouds_ps, &sky_shaders[0][1]) ||
            !EnsurePixelShader(device, sky_night_clear_ps, &sky_shaders[1][0]) || !EnsurePixelShader(device, sky_night_clouds_ps, &sky_shaders[1][1]) ||
            !EnsurePixelShader(device, finish_ps, &finish_shader) || !EnsurePixelShader(device, shaft_ps, &shaft_shader) || !EnsurePixelShader(device, point_light_ps, &light_shader)) {
            return false;
        }
        if (!saved_state && FAILED(device->CreateStateBlock(D3DSBT_ALL, &saved_state))) return false;
        if (unlit.surface) return true;
        IDirect3DSurface9* back_buffer = nullptr;
        if (FAILED(device->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &back_buffer)) || !back_buffer) return false;
        D3DSURFACE_DESC desc{};
        back_buffer->GetDesc(&desc);
        ReleaseObject(back_buffer);
        // The scene copy's alpha is free, so the light mask lives there instead of in a target of its own.
        return unlit.Create(device, desc.Width, desc.Height, D3DUSAGE_RENDERTARGET, D3DFMT_A8R8G8B8);
    }

    void DrawFullscreen(IDirect3DDevice9* device, const float depth)
    {
        const auto quad = ScreenQuad(width, height, depth);
        draw_up.original(device, D3DPT_TRIANGLESTRIP, 2, quad.data(), sizeof(ScreenVertex));
    }

    void SetPassStates(IDirect3DDevice9* device)
    {
        constexpr std::pair<D3DRENDERSTATETYPE, DWORD> states[] = {
            {D3DRS_ZWRITEENABLE, FALSE},
            {D3DRS_ALPHATESTENABLE, FALSE},
            {D3DRS_SEPARATEALPHABLENDENABLE, FALSE},
            {D3DRS_BLENDOP, D3DBLENDOP_ADD},
            {D3DRS_SRCBLEND, D3DBLEND_SRCALPHA},
            {D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA},
            {D3DRS_COLORWRITEENABLE, kColorChannels},
            {D3DRS_CULLMODE, D3DCULL_NONE},
            {D3DRS_FILLMODE, D3DFILL_SOLID},
            {D3DRS_FOGENABLE, FALSE},
            {D3DRS_LIGHTING, FALSE},
            {D3DRS_SCISSORTESTENABLE, FALSE},
            {D3DRS_STENCILENABLE, FALSE},
            {D3DRS_CLIPPLANEENABLE, 0},
            {D3DRS_SRGBWRITEENABLE, FALSE},
        };
        for (const auto& [state, value] : states) device->SetRenderState(state, value);
        const D3DVIEWPORT9 viewport = {0, 0, width, height, 0.f, 1.f};
        device->SetViewport(&viewport);
        device->SetVertexShader(nullptr);
        device->SetFVF(kScreenVertexFormat);
    }

    void DrawSky(IDirect3DDevice9* device, const CameraBasis& camera)
    {
        using SkyTextures::Id;
        const auto is_night = environment.night > 0.f;
        const auto cloud_sheet = environment_settings.clouds ? SkyTextures::Get(device, Id::Clouds) : nullptr;
        const auto cloud_variants = environment_settings.clouds ? SkyTextures::Get(device, Id::CloudVariants) : nullptr;
        const auto has_clouds = cloud_sheet && cloud_variants;
        auto constants = BuildSkyConstants(camera);
        BindTexture(device, 0, cloud_sheet, D3DTEXF_LINEAR, D3DTADDRESS_WRAP, D3DTADDRESS_WRAP);
        BindTexture(device, 1, cloud_variants, D3DTEXF_LINEAR, D3DTADDRESS_WRAP, D3DTADDRESS_WRAP);
        if (is_night) {
            const auto stars = SkyTextures::Get(device, Id::Stars);
            const auto aurora = constants.aurora.x > 0.f ? SkyTextures::Get(device, Id::Aurora) : nullptr;
            if (!stars) constants.night_sky.x = constants.night_sky.y = 0.f;
            if (!aurora) constants.aurora.x = 0.f;
            BindTexture(device, 2, stars, D3DTEXF_LINEAR);
            BindTexture(device, 3, aurora, D3DTEXF_LINEAR, D3DTADDRESS_WRAP);
        }
        device->SetRenderState(D3DRS_ZENABLE, D3DZB_TRUE);
        device->SetRenderState(D3DRS_ZFUNC, D3DCMP_LESSEQUAL);
        device->SetRenderState(D3DRS_ALPHABLENDENABLE, TRUE);
        device->SetPixelShader(sky_shaders[is_night][has_clouds]);
        device->SetPixelShaderConstantF(0, &constants.screen.x, sizeof(constants) / sizeof(Float4));
        DrawFullscreen(device, 1.f);
    }

    // Point light is soft, so it is lit at half resolution and the finish upsamples it by depth.
    constexpr float kPointLightScale = 2.f;

    struct LightConstants {
        Float4 screen, right, up, ahead, sun, phase, depth_range, light, radiance, shadow_slot, shadow_depth, shadow_center, shape;
    };

    bool ProjectLightBounds(const CameraBasis& camera, const Vector3& center, const float radius, RECT* out)
    {
        auto left = 1.f, top = 1.f, right = -1.f, bottom = -1.f;
        for (auto corner = 0; corner < 8; ++corner) {
            const Vector3 offset = {corner & 1 ? radius : -radius, corner & 2 ? radius : -radius, corner & 4 ? radius : -radius};
            const auto p = center + offset;
            const auto w = Dot(p, camera.ahead);
            if (w < GameWorldCompositor::kZNear) {
                left = top = -1.f;
                right = bottom = 1.f;
                break;
            }
            const auto x = Dot(p, camera.right) * camera.scale_x / w;
            const auto y = Dot(p, camera.up) * camera.scale_y / w;
            left = std::min(left, x);
            right = std::max(right, x);
            top = std::min(top, y);
            bottom = std::max(bottom, y);
        }
        if (right <= -1.f || left >= 1.f || bottom <= -1.f || top >= 1.f) return false;
        const auto to_pixels = [](const float ndc, const UINT size) { return static_cast<LONG>(std::clamp((ndc * .5f + .5f) * size, 0.f, static_cast<float>(size))); };
        *out = {to_pixels(left, width), to_pixels(-bottom, height), to_pixels(right, width), to_pixels(-top, height)};
        out->right = std::min<LONG>(out->right + 1, width);
        out->bottom = std::min<LONG>(out->bottom + 1, height);
        return out->right > out->left && out->bottom > out->top;
    }

    bool DrawLights(IDirect3DDevice9* device, const CameraBasis& camera)
    {
        auto& lights = light_candidates;
        Lights::Collect(&lights);
        const auto count = lights.size();
        SunShadows::PrepareLightShadows(device, lights.data(), count);
        if (!count) return false;
        constexpr auto z_near = GameWorldCompositor::kZNear;
        constexpr auto z_far = GameWorldCompositor::kZFar;
        constexpr auto depth_scale = z_far / (z_far - z_near);
        LightConstants c;
        FillView(camera, c);
        c.depth_range = {depth_scale, depth_scale * z_near, 0.f, 0.f};
        BindTexture(device, 0, scene_depth->texture, D3DTEXF_POINT);
        const auto gloss = Gloss::GetMask();
        BindTexture(device, 3, gloss, D3DTEXF_POINT);
        device->SetRenderState(D3DRS_ZENABLE, D3DZB_FALSE);
        device->SetRenderState(D3DRS_ALPHABLENDENABLE, TRUE);
        device->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_ONE);
        device->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_ONE);
        std::array<RECT, kMaxPointLights> bounds;
        std::array<bool, kMaxPointLights> visible{};
        RECT all = {LONG_MAX, LONG_MAX, 0, 0};
        for (size_t i = 0; i < count; ++i) {
            visible[i] = ProjectLightBounds(camera, ZUp(lights[i].position - camera.eye), lights[i].radius, &bounds[i]);
            if (!visible[i]) continue;
            all = {std::min(all.left, bounds[i].left), std::min(all.top, bounds[i].top), std::max(all.right, bounds[i].right), std::max(all.bottom, bounds[i].bottom)};
        }
        point_light_bounds = {};
        const auto to_half = [](const RECT& r) {
            return RECT{r.left / 2, r.top / 2, std::min<LONG>(r.right / 2 + 2, static_cast<LONG>(point_light.width)), std::min<LONG>(r.bottom / 2 + 2, static_cast<LONG>(point_light.height))};
        };
        IDirect3DSurface9* mask = nullptr;
        // Lights go to their own target and the finish adds them, so the light mask is not read back and rewritten.
        if (point_light.surface && own_light.surface && all.right > all.left && SUCCEEDED(device->GetRenderTarget(0, &mask)) && SUCCEEDED(device->SetRenderTarget(0, point_light.surface))) {
            const auto half = to_half(all);
            device->SetRenderTarget(1, own_light.surface);
            const D3DRECT area = {half.left, half.top, half.right, half.bottom};
            device->Clear(1, &area, D3DCLEAR_TARGET, 0, 1.f, 0);
            point_lights_drawn = true;
            point_light_bounds = all;
        }
        device->SetRenderState(D3DRS_SCISSORTESTENABLE, TRUE);
        device->SetRenderState(D3DRS_COLORWRITEENABLE, 0xf);
        device->SetPixelShader(light_shader);
        for (size_t i = 0; i < count && point_lights_drawn; ++i) {
            if (!visible[i]) continue;
            const auto& light = lights[i];
            const auto center = ZUp(light.position - camera.eye);
            c.light = Pack(center, light.radius);
            c.radiance = Pack(light.color, light.gain);
            c.shape = {light.wrap, gloss ? highlight_strength : 0.f, kPointLightScale, light.body};
            std::array<float, 12> shadow{};
            if (light.fixed) SunShadows::LightShadowFor(camera, light.position, &shadow);
            std::ranges::copy(shadow, &c.shadow_slot.x);
            const auto half = to_half(bounds[i]);
            device->SetScissorRect(&half);
            device->SetPixelShaderConstantF(0, &c.screen.x, sizeof(c) / sizeof(Float4));
            DrawFullscreen(device, 0.f);
        }
        device->SetRenderState(D3DRS_SCISSORTESTENABLE, FALSE);
        device->SetRenderState(D3DRS_COLORWRITEENABLE, D3DCOLORWRITEENABLE_RED | D3DCOLORWRITEENABLE_GREEN | D3DCOLORWRITEENABLE_BLUE);
        device->SetTexture(3, nullptr);
        device->SetRenderTarget(1, nullptr);
        if (mask) {
            device->SetRenderTarget(0, mask);
            ReleaseObject(mask);
        }
        device->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_SRCALPHA);
        device->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA);
        return true;
    }

    constexpr auto kDepthScale = GameWorldCompositor::kZFar / (GameWorldCompositor::kZFar - GameWorldCompositor::kZNear);

    bool LightScene(IDirect3DDevice9* device, const CameraBasis& camera, bool* shadowed)
    {
        *shadowed = false;
        point_light.Create(device, (width + 1) / 2, (height + 1) / 2, D3DUSAGE_RENDERTARGET, D3DFMT_A16B16G16R16F);
        own_light.Create(device, (width + 1) / 2, (height + 1) / 2, D3DUSAGE_RENDERTARGET, D3DFMT_R16F);
        shadow_half.Create(device, (width + 1) / 2, (height + 1) / 2, D3DUSAGE_RENDERTARGET, D3DFMT_R16F);
        point_lights_drawn = false;
        IDirect3DSurface9* scene = nullptr;
        if (FAILED(device->GetRenderTarget(0, &scene))) return false;
        if (FAILED(device->StretchRect(scene, nullptr, unlit.surface, nullptr, D3DTEXF_NONE))) {
            ReleaseObject(scene);
            return false;
        }
        device->SetRenderTarget(0, unlit.surface);
        device->SetRenderState(D3DRS_COLORWRITEENABLE, D3DCOLORWRITEENABLE_ALPHA);
        *shadowed = SunShadows::Apply(device, camera, scene_depth->texture, water_depth_drawn ? water_depth.texture : nullptr, width, height, shadow_half.texture, shadow_half.surface, kDepthScale, kDepthScale * GameWorldCompositor::kZNear);
        device->SetRenderState(D3DRS_COLORWRITEENABLE, D3DCOLORWRITEENABLE_RED | D3DCOLORWRITEENABLE_GREEN | D3DCOLORWRITEENABLE_BLUE);
        DrawLights(device, camera);
        device->SetRenderState(D3DRS_COLORWRITEENABLE, 0xf);
        device->SetRenderTarget(0, scene);
        ReleaseObject(scene);
        return true;
    }

    void DrawFinish(IDirect3DDevice9* device, const CameraBasis& camera, const bool copied, const bool shadowed, IDirect3DTexture9* bloom)
    {
        if (!copied) {
            IDirect3DSurface9* target = nullptr;
            if (FAILED(device->GetRenderTarget(0, &target))) return;
            const auto copied_now = SUCCEEDED(device->StretchRect(target, nullptr, unlit.surface, nullptr, D3DTEXF_NONE));
            ReleaseObject(target);
            if (!copied_now) return;
        }
        auto constants = BuildFinishConstants(camera);
        device->SetRenderState(D3DRS_ZENABLE, D3DZB_FALSE);
        device->SetRenderState(D3DRS_ALPHABLENDENABLE, FALSE);
        IDirect3DSurface9* target = nullptr;
        // The shadow pass is done with the half-resolution target by now, so the shafts' march reuses it.
        const auto shafts = constants.shaft.z > 0.f && shadow_half.surface && SUCCEEDED(device->GetRenderTarget(0, &target));
        if (shafts) {
            device->SetRenderTarget(0, shadow_half.surface);
            BindTexture(device, 0, scene_depth->texture, D3DTEXF_POINT);
            device->SetPixelShader(shaft_shader);
            device->SetPixelShaderConstantF(0, &constants.screen.x, sizeof(constants) / sizeof(Float4));
            const auto quad = ScreenQuad(shadow_half.width, shadow_half.height);
            draw_up.original(device, D3DPT_TRIANGLESTRIP, 2, quad.data(), sizeof(ScreenVertex));
            device->SetRenderTarget(0, target);
            ReleaseObject(target);
        }
        constants.shaft.z = shafts ? constants.shaft.z : 0.f;
        constants.point_lights.y = bloom ? 1.f : 0.f;
        constants.point_lights.z = shadowed ? 1.f : 0.f;
        const auto gloss = Gloss::GetMask();
        constants.point_lights.w = gloss ? highlight_strength : 0.f;
        BindTexture(device, 0, unlit.texture, D3DTEXF_POINT);
        BindTexture(device, 1, scene_depth->texture, D3DTEXF_POINT);
        BindTexture(device, 2, Glow::GetRadiance(), D3DTEXF_POINT);
        BindTexture(device, 3, point_lights_drawn ? point_light.texture : nullptr, D3DTEXF_POINT);
        BindTexture(device, 5, bloom, D3DTEXF_LINEAR);
        BindTexture(device, 6, gloss, D3DTEXF_POINT);
        BindTexture(device, 7, point_lights_drawn ? own_light.texture : nullptr, D3DTEXF_POINT);
        BindTexture(device, 8, shafts ? shadow_half.texture : nullptr, D3DTEXF_LINEAR);
        device->SetPixelShader(finish_shader);
        device->SetPixelShaderConstantF(0, &constants.screen.x, sizeof(constants) / sizeof(Float4));
        DrawFullscreen(device, 0.f);
    }

    bool UseDrawnCamera()
    {
        if (!frame_camera_valid) return false;
        // The game eases its camera struct while zooming or turning; the terrain draw has the camera it really drew with.
        if (CameraBasis drawn; SunShadows::GetDrawnCamera(&drawn)) frame_camera = drawn;
        return true;
    }

    // Drawn right after the game's own sky, so smoke and glows that write no depth layer over it as they do in the game.
    void DrawSkyAfterGameSky(IDirect3DDevice9* device)
    {
        sky_drawn = true;
        if (!environment.active || !environment.cycle || !environment_settings.sky || !UseDrawnCamera()) return;
        if (!EnsureResources(device) || FAILED(saved_state->Capture())) return;
        rendering = true;
        IDirect3DSurface9* game_depth = nullptr;
        get_depth.original(device, &game_depth);
        SetPassStates(device);
        set_depth.original(device, scene_depth->surface);
        DrawSky(device, frame_camera);
        sky_replaced = true;
        for (auto stage = 0u; stage < 4; ++stage) device->SetTexture(stage, nullptr);
        saved_state->Apply();
        set_depth.original(device, game_depth);
        ReleaseObject(game_depth);
        rendering = false;
    }

    void Compose(IDirect3DDevice9* device)
    {
        if (composed || rendering || !world_drawn || !depth_is_ready || !IsDrawingToBackBuffer(device)) return;
        composed = true;
        if (!environment.active) return;
        if (!UseDrawnCamera()) return;
        const auto& camera = frame_camera;
        if (!EnsureResources(device) || FAILED(saved_state->Capture())) {
            Fail(RendererStatus::DeviceError, "the graphics device refused a resource the effects need");
            return;
        }
        rendering = true;
        IDirect3DSurface9* game_depth = nullptr;
        get_depth.original(device, &game_depth);
        SetPassStates(device);
        if (!sky_drawn && environment_settings.sky && environment.cycle) {
            set_depth.original(device, scene_depth->surface);
            DrawSky(device, camera);
        }
        set_depth.original(device, nullptr);
        auto shadowed = false;
        const auto copied = LightScene(device, camera, &shadowed);
        DrawFinish(device, camera, copied, shadowed, Glow::Blur(device));
        for (auto stage = 0u; stage < 9; ++stage) device->SetTexture(stage, nullptr);
        saved_state->Apply();
        set_depth.original(device, game_depth);
        ReleaseObject(game_depth);
        rendering = false;
        status = environment.cycle ? RendererStatus::Rendering : RendererStatus::OwnSky;
    }

    template <typename Call>
    void DrawWaterDepth(IDirect3DDevice9* device, Call&& call)
    {
        // Shadows on water are soft, so the water's depth is kept at half resolution, drawn without colour.
        const auto half_width = (width + 1) / 2, half_height = (height + 1) / 2;
        if (!water_depth.Create(device, half_width, half_height, D3DUSAGE_DEPTHSTENCIL, kReadableDepthFormat)) return;
        if (!water_target && FAILED(device->CreateRenderTarget(half_width, half_height, static_cast<D3DFORMAT>(MAKEFOURCC('N', 'U', 'L', 'L')), D3DMULTISAMPLE_NONE, 0, FALSE, &water_target, nullptr))) return;
        IDirect3DSurface9* game_target = nullptr;
        if (FAILED(device->GetRenderTarget(0, &game_target))) return;
        D3DVIEWPORT9 viewport{};
        RECT scissor{};
        device->GetViewport(&viewport);
        device->GetScissorRect(&scissor);
        constexpr std::array kStates = {D3DRS_COLORWRITEENABLE, D3DRS_ZENABLE, D3DRS_ZWRITEENABLE, D3DRS_ZFUNC, D3DRS_STENCILENABLE};
        std::array<DWORD, kStates.size()> saved{};
        for (size_t i = 0; i < kStates.size(); ++i) device->GetRenderState(kStates[i], &saved[i]);
        IDirect3DSurface9* scene_depth = nullptr;
        get_depth.original(device, &scene_depth);
        rendering = true;
        device->SetRenderTarget(0, water_target);
        set_depth.original(device, water_depth.surface);
        if (!water_depth_drawn) clear.original(device, 0, nullptr, D3DCLEAR_ZBUFFER, 0, 1.f, 0);
        water_depth_drawn = true;
        device->SetRenderState(D3DRS_COLORWRITEENABLE, 0);
        device->SetRenderState(D3DRS_ZENABLE, D3DZB_TRUE);
        device->SetRenderState(D3DRS_ZWRITEENABLE, TRUE);
        device->SetRenderState(D3DRS_ZFUNC, D3DCMP_LESSEQUAL);
        device->SetRenderState(D3DRS_STENCILENABLE, FALSE);
        call();
        set_depth.original(device, scene_depth);
        device->SetRenderTarget(0, game_target);
        device->SetViewport(&viewport);
        device->SetScissorRect(&scissor);
        rendering = false;
        ReleaseObject(scene_depth);
        ReleaseObject(game_target);
        for (size_t i = 0; i < kStates.size(); ++i) device->SetRenderState(kStates[i], saved[i]);
    }

    template <typename Call>
    HRESULT RunDraw(IDirect3DDevice9* device, const DrawBatch& batch, Call&& call)
    {
        GW::Hook::EnterHook();
        auto hide_depth = false;
        auto is_water = false;
        auto skip = false;
        auto glow = false;
        auto marker = false;
        auto gloss = false;
        auto soft_cutout = false;
        DWORD cutout_reference = 0;
        IDirect3DPixelShader9* game_pixel_shader = nullptr;
        IDirect3DPixelShader9* unshadowed = nullptr;
        if (enabled && resources_ready && !composed && !rendering) {
            DWORD depth_test = D3DZB_TRUE;
            device->GetRenderState(D3DRS_ZENABLE, &depth_test);
            if (depth_test) {
                const auto state = DrawSetup::Read(device);
                const auto depth_bound = IsWorldDepthBound(device);
                if (!world_drawn && depth_is_ready && depth_bound) world_drawn = true;
                hide_depth = world_drawn && environment.cycle && environment_settings.sky && state.Additive() && state.writes_depth;
                is_water = world_drawn && WaterMaterial::Bind(device);
                const auto agent_draw = world_drawn && !is_water && depth_bound && MapModels::ObserveDraw(device, state);
                const auto emissive = agent_draw && state.Additive();
                // With SSAO on the game draws the world into a target of its own, so the world is told by its depth, not the back buffer.
                const auto drawing_world = depth_bound && IsDrawingAtScreenSize(device);
                marker = drawing_world && !is_water && !agent_draw && ((world_drawn && MapModels::CurrentDrawIsMarker()) || IsInterfaceInWorld(device));
                glow = (world_drawn || marker) && !is_water && Glow::Wants(device, state, width, height, emissive, marker) && (emissive ? IsDrawingAtScreenSize(device) : drawing_world);
                gloss = world_drawn && !is_water && Gloss::Wants(device) && drawing_world;
                if (world_drawn && !is_water) {
                    if (!agent_draw && depth_bound) EffectLights::Observe(device, state);
                    FlameLights::Observe(device, state, batch, width, height);
                    rendering = true;
                    auto worn_cloth = false;
                    SunShadows::Observe(device, depth_bound);
                    if (Vector3 cloth; depth_bound && MapModels::CurrentCloth(device, state, batch, &cloth, &worn_cloth)) SunShadows::DrawCloth(device, batch, cloth, worn_cloth);
                    rendering = false;
                    auto late_game_sky = false;
                    if (depth_bound && IsDrawingAtScreenSize(device)) {
                        const auto game_sky = !state.writes_depth && MapModels::CurrentDrawIsSky(frame_camera.eye);
                        // The game's cloud layer can follow a draw that is not sky, after ours is already in place.
                        if (sky_drawn) late_game_sky = sky_replaced && game_sky;
                        else if (game_sky) game_sky_drawn = true;
                        else if (game_sky_drawn) DrawSkyAfterGameSky(device);
                    }
                    skip = SunShadows::HidesNativeShadow(state) || late_game_sky;
                    cutout_reference = state.alpha_reference;
                    soft_cutout = !skip && !agent_draw && state.blends && state.writes_depth && state.alpha_test && state.source == D3DBLEND_SRCALPHA && (cutout_reference & 0xff) < 64;
                    device->GetPixelShader(&game_pixel_shader);
                    unshadowed = skip ? nullptr : SunShadows::TerrainWithoutBakedShadow(device, game_pixel_shader);
                }
            }
            else if (world_drawn && IsScreenSpaceDraw(device)) {
                Compose(device);
            }
            else if (world_drawn && MapModels::CurrentDrawIsMarker()) {
                marker = true;
                glow = Glow::Wants(device, DrawSetup::Read(device), width, height, false, true);
            }
        }
        if (hide_depth) device->SetRenderState(D3DRS_ZWRITEENABLE, FALSE);
        if (unshadowed) device->SetPixelShader(unshadowed);
        // Grass blends with an alpha reference near zero, so its faint edges would carry its depth into the shadow pass.
        if (soft_cutout) device->SetRenderState(D3DRS_ZWRITEENABLE, FALSE);
        const auto result = skip ? D3D_OK : call();
        if (soft_cutout) {
            DWORD color_writes = 0xf;
            device->GetRenderState(D3DRS_COLORWRITEENABLE, &color_writes);
            device->SetRenderState(D3DRS_ZWRITEENABLE, TRUE);
            device->SetRenderState(D3DRS_COLORWRITEENABLE, 0);
            // Half-transparent leaves need depth too, or the finish reads them as the sky behind and leaves them unlit.
            device->SetRenderState(D3DRS_ALPHAREF, 64);
            rendering = true;
            call();
            rendering = false;
            device->SetRenderState(D3DRS_ALPHAREF, cutout_reference);
            device->SetRenderState(D3DRS_COLORWRITEENABLE, color_writes);
        }
        if (is_water && SUCCEEDED(result) && SunShadows::IsActive()) DrawWaterDepth(device, call);
        if (glow && SUCCEEDED(result)) {
            rendering = true;
            Glow::Capture(device, width, height, [&] { call(); }, marker);
            rendering = false;
        }
        if (gloss && SUCCEEDED(result)) {
            rendering = true;
            Gloss::Capture(device, width, height, [&] { call(); });
            rendering = false;
        }
        if (unshadowed) device->SetPixelShader(game_pixel_shader);
        if (game_pixel_shader) game_pixel_shader->Release();
        if (is_water) WaterMaterial::Unbind(device);
        if (hide_depth) device->SetRenderState(D3DRS_ZWRITEENABLE, TRUE);
        GW::Hook::LeaveHook();
        return result;
    }

    HRESULT WINAPI OnSetDepth(IDirect3DDevice9* device, IDirect3DSurface9* surface)
    {
        GW::Hook::EnterHook();
        const auto result = set_depth.original(device, enabled && !rendering ? ToReadableDepth(device, surface) : surface);
        GW::Hook::LeaveHook();
        return result;
    }

    HRESULT WINAPI OnGetDepth(IDirect3DDevice9* device, IDirect3DSurface9** surface)
    {
        GW::Hook::EnterHook();
        const auto result = get_depth.original(device, surface);
        if (!rendering && SUCCEEDED(result) && surface && *surface && *surface == world_depth.surface) {
            (*surface)->Release();
            *surface = world_depth.game_surface;
            (*surface)->AddRef();
        }
        GW::Hook::LeaveHook();
        return result;
    }

    HRESULT WINAPI OnClear(IDirect3DDevice9* device, const DWORD count, const D3DRECT* rects, const DWORD flags, const D3DCOLOR color, const float z, const DWORD stencil)
    {
        GW::Hook::EnterHook();
        const auto clears_depth = enabled && !rendering && flags & D3DCLEAR_ZBUFFER;
        if (clears_depth) {
            if (!(flags & D3DCLEAR_TARGET)) Compose(device);
            AdoptCurrentDepth(device);
        }
        const auto result = clear.original(device, count, rects, flags, color, z, stencil);
        if (clears_depth && SUCCEEDED(result) && world_depth.surface && IsWorldDepthBound(device)) {
            IDirect3DSurface9* bound = nullptr;
            get_depth.original(device, &bound);
            scene_depth = bound == game_readable_depth.surface ? &game_readable_depth : &world_depth;
            ReleaseObject(bound);
            depth_is_ready = z == 1.f;
            world_drawn = water_depth_drawn = false;
        }
        GW::Hook::LeaveHook();
        return result;
    }

    HRESULT WINAPI OnEndScene(IDirect3DDevice9* device)
    {
        GW::Hook::EnterHook();
        // With the interface hidden no screen-space draw follows the world, so nothing else would compose.
        if (enabled && !rendering) Compose(device);
        const auto result = end_scene.original(device);
        GW::Hook::LeaveHook();
        return result;
    }

    HRESULT WINAPI OnDraw(IDirect3DDevice9* device, const D3DPRIMITIVETYPE type, const UINT start, const UINT count)
    {
        return RunDraw(device, {type, 0, start, 0, count}, [&] { return draw.original(device, type, start, count); });
    }

    HRESULT WINAPI OnDrawIndexed(IDirect3DDevice9* device, const D3DPRIMITIVETYPE type, const INT base, const UINT min_index, const UINT vertex_count, const UINT start, const UINT count)
    {
        return RunDraw(device, {type, base, min_index, vertex_count, count, nullptr, 0, start, true}, [&] { return draw_indexed.original(device, type, base, min_index, vertex_count, start, count); });
    }

    HRESULT WINAPI OnDrawUp(IDirect3DDevice9* device, const D3DPRIMITIVETYPE type, const UINT count, const void* vertices, const UINT stride)
    {
        return RunDraw(device, {type, 0, 0, 0, count, vertices, stride}, [&] { return draw_up.original(device, type, count, vertices, stride); });
    }

    HRESULT WINAPI OnDrawIndexedUp(IDirect3DDevice9* device, const D3DPRIMITIVETYPE type, const UINT min_index, const UINT vertex_count, const UINT count, const void* indices, const D3DFORMAT format, const void* vertices, const UINT stride)
    {
        return RunDraw(device, {type, 0, min_index, vertex_count, count, vertices, stride}, [&] { return draw_indexed_up.original(device, type, min_index, vertex_count, count, indices, format, vertices, stride); });
    }

    template <typename Action>
    void ForEachHook(Action&& action)
    {
        action(set_depth, OnSetDepth, 39);
        action(get_depth, OnGetDepth, 40);
        action(end_scene, OnEndScene, 42);
        action(clear, OnClear, 43);
        action(draw, OnDraw, 81);
        action(draw_indexed, OnDrawIndexed, 82);
        action(draw_up, OnDrawUp, 83);
        action(draw_indexed_up, OnDrawIndexedUp, 84);
    }

    void RemoveHooks()
    {
        ForEachHook([](auto& hook, auto, int) {
            if (hook.target) GW::Hook::RemoveHook(hook.target);
            hook = {};
        });
        hooks_created = hooks_enabled = false;
    }

    // Turning the effects off leaves nothing behind but the hooks, so turning them on again starts as if for the first time.
    void ReleaseEverything()
    {
        ReleaseDeviceResources();
        SkyTextures::ReleaseTextures();
        WaterMaterial::Release();
        SunShadows::Release();
        Lights::Release();
        for (auto& row : sky_shaders) {
            for (auto& shader : row) ReleaseObject(shader);
        }
        ReleaseObject(finish_shader);
        ReleaseObject(shaft_shader);
        ReleaseObject(light_shader);
    }

    bool CreateHooks(IDirect3DDevice9* device)
    {
        if (hooks_created) return true;
        const auto vtable = *reinterpret_cast<void***>(device);
        hooks_created = true;
        ForEachHook([&](auto& hook, auto detour, const int slot) {
            hook.target = reinterpret_cast<decltype(hook.target)>(vtable[slot]);
            GW::Hook::CreateHook(reinterpret_cast<void**>(&hook.target), reinterpret_cast<void*>(detour), reinterpret_cast<void**>(&hook.original));
            hooks_created = hooks_created && hook.original;
        });
        if (!hooks_created) RemoveHooks();
        return hooks_created;
    }
} // namespace

namespace GwForever::SceneRenderer {
    bool Enable(IDirect3DDevice9* device)
    {
        if (enabled) return true;
        if (!device || !CreateHooks(device)) {
            Fail(RendererStatus::DeviceError, "could not attach to the graphics device");
            return false;
        }
        SkyTextures::RequestBake();
        composed = true;
        world_drawn = depth_is_ready = was_in_world = false;
        status = RendererStatus::WaitingForWorld;
        enabled = true;
        // Each hook change suspends every game thread, so the hooks stay attached and pass draws through while disabled.
        if (!hooks_enabled) ForEachHook([](auto& hook, auto, int) { GW::Hook::EnableHooks(hook.target); });
        hooks_enabled = true;
        return true;
    }

    void Disable(IDirect3DDevice9* device)
    {
        if (!enabled) return;
        enabled = false;
        RestoreGameDepth(device);
        ReleaseEverything();
        environment = {};
        status = RendererStatus::Off;
    }

    void BeginFrame(const EnvironmentSettings& next_environment, const ImageSettings& next_image, const WaterSettings& water, const LightSettings& lights, const ShadowSettings& shadows)
    {
        if (!enabled) return;
        environment_settings = next_environment;
        image_settings = next_image;
        SkyTextures::RequestBake();
        const auto in_world = GW::Map::GetIsMapLoaded() && !GW::UI::IsLoadingScreenShown();
        const auto entered_world = in_world && !was_in_world;
        was_in_world = in_world;
        if (!in_world) status = RendererStatus::WaitingForWorld;
        environment = in_world ? EvaluateEnvironment(environment_settings, GW::Map::GetMapID()) : EnvironmentState{};
        WaterMaterial::BeginFrame(water, environment);
        frame_camera_valid = ReadCamera(width, height, &frame_camera);
        const auto& camera = frame_camera;
        const auto has_camera = frame_camera_valid;
        Lights::BeginFrame(lights, environment, has_camera ? &camera : nullptr);
        Glow::BeginFrame(lights, environment.active && lights.enabled);
        highlight_strength = lights.highlights;
        Gloss::BeginFrame(environment.active && highlight_strength > 0.f);
        SunShadows::BeginFrame(shadows, environment, has_camera ? &camera : nullptr);
        // Entering a map and turning the effects on load the same way: every target and every caster at once, before the first effect.
        if (environment.active && (!resources_ready || entered_world)) {
            const auto device = GW::Render::GetDevice();
            resources_ready = resources_ready || (device && world_depth.surface && EnsureResources(device) &&                               point_light.Create(device, (width + 1) / 2, (height + 1) / 2, D3DUSAGE_RENDERTARGET, D3DFMT_A16B16G16R16F) &&
                              own_light.Create(device, (width + 1) / 2, (height + 1) / 2, D3DUSAGE_RENDERTARGET, D3DFMT_R16F) &&
                              shadow_half.Create(device, (width + 1) / 2, (height + 1) / 2, D3DUSAGE_RENDERTARGET, D3DFMT_R16F) && Glow::Prepare(device, width, height) &&
                              Gloss::Prepare(device, width, height) && SunShadows::Prepare(device));
            resources_ready = resources_ready && device && SkyTextures::UploadReady(device, AuroraPossible(environment_settings, environment.map_id));
            if (resources_ready) MapModels::Load(device);
            else was_in_world = false;
        }
        composed = !in_world;
        sky_drawn = game_sky_drawn = sky_replaced = false;
    }

    void OnDeviceReset(IDirect3DDevice9* device)
    {
        if (enabled) RestoreGameDepth(device);
        ReleaseDeviceResources();
        SunShadows::ReleaseDeviceResources();
        composed = true;
    }

    void Terminate()
    {
        Disable(GW::Render::GetDevice());
        ReleaseEverything();
        RemoveHooks();
    }

    bool IsEnabled() { return enabled; }
    RendererStatus GetStatus() { return status; }
    const EnvironmentState& GetEnvironment() { return environment; }
} // namespace GwForever::SceneRenderer
