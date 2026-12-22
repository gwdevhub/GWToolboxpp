#include "stdafx.h"

#include <GWCA/GameEntities/Camera.h>
#include <GWCA/Managers/CameraMgr.h>
#include <GWCA/Managers/MapMgr.h>
#include <GWCA/Managers/RenderMgr.h>
#include <GWCA/Managers/UIMgr.h>
#include <GWCA/Utilities/Hooker.h>

#include <Logger.h>
#include <Utils/GameWorldCompositor.h>
#include <Windows/GwForever/FlameLights.h>
#include <Windows/GwForever/SceneRenderer.h>
#include <Windows/GwForever/SkyTextures.h>
#include <Windows/GwForever/Glow.h>
#include <Windows/GwForever/GlowLights.h>
#include <Windows/GwForever/MapModels.h>
#include <Windows/GwForever/SpellLights.h>
#include <Windows/GwForever/SunShadows.h>

#include "Shaders/finish_ps.h"
#include "Shaders/point_light_ps.h"
#include "Shaders/sky_day_clear_ps.h"
#include "Shaders/sky_day_clouds_ps.h"
#include "Shaders/sky_night_clear_ps.h"
#include "Shaders/sky_night_clouds_ps.h"

namespace {
    using namespace GwForever;

    constexpr auto kReadableDepthFormat = static_cast<D3DFORMAT>(MAKEFOURCC('I', 'N', 'T', 'Z'));
    constexpr DWORD kColorChannels = D3DCOLORWRITEENABLE_RED | D3DCOLORWRITEENABLE_GREEN | D3DCOLORWRITEENABLE_BLUE;

    template <typename T>
    void Release(T*& object)
    {
        if (!object) return;
        object->Release();
        object = nullptr;
    }

    struct Float4 {
        float x = 0.f, y = 0.f, z = 0.f, w = 0.f;
    };

    struct DepthBuffer {
        IDirect3DSurface9* game_surface = nullptr;
        IDirect3DTexture9* texture = nullptr;
        IDirect3DSurface9* surface = nullptr;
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
    bool enabled = false;
    bool rendering = false;
    bool world_drawn = false;
    CameraBasis frame_camera;
    bool frame_camera_valid = false;
    bool composed = false;
    bool depth_is_ready = false;
    auto status = RendererStatus::Off;

    UINT width = 0, height = 0;
    DepthBuffer world_depth;
    DepthBuffer water_depth;
    bool water_depth_drawn = false;
    IDirect3DTexture9* unlit_texture = nullptr;
    IDirect3DSurface9* unlit_surface = nullptr;
    IDirect3DStateBlock9* saved_state = nullptr;

    IDirect3DPixelShader9* sky_shaders[2][2] = {};
    IDirect3DPixelShader9* finish_shader = nullptr;
    IDirect3DPixelShader9* light_shader = nullptr;
    IDirect3DTexture9* shadow_half = nullptr;
    IDirect3DSurface9* shadow_half_surface = nullptr;
    IDirect3DTexture9* light_mask = nullptr;
    IDirect3DSurface9* light_mask_surface = nullptr;
    IDirect3DTexture9* point_light = nullptr;
    IDirect3DSurface9* point_light_surface = nullptr;
    bool point_lights_drawn = false;
    RECT point_light_bounds{};

    EnvironmentSettings environment_settings;
    ImageSettings image_settings;
    EnvironmentState environment;

    void ReleaseDeviceResources()
    {
        Release(saved_state);
        Release(unlit_surface);
        Release(unlit_texture);
        Release(light_mask_surface);
        Release(light_mask);
        Release(shadow_half_surface);
        Release(shadow_half);
        Release(point_light_surface);
        Release(point_light);
        Release(world_depth.surface);
        Release(world_depth.texture);
        Release(world_depth.game_surface);
        Release(water_depth.surface);
        Release(water_depth.texture);
        Glow::ReleaseDeviceResources();
        water_depth_drawn = false;
        width = height = 0;
        depth_is_ready = world_drawn = false;
    }

    void RestoreGameDepth(IDirect3DDevice9* device)
    {
        if (!device || !world_depth.surface) return;
        IDirect3DSurface9* current = nullptr;
        if (SUCCEEDED(get_depth.original(device, &current)) && current == world_depth.surface) set_depth.original(device, world_depth.game_surface);
        Release(current);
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
        Release(back_buffer);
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
        if (!surface || surface == world_depth.surface) return surface;
        if (surface == world_depth.game_surface) return world_depth.surface;
        if (world_depth.surface || !ReadBackBufferSize(device)) return surface;

        D3DSURFACE_DESC desc{};
        if (FAILED(surface->GetDesc(&desc)) || desc.Width != width || desc.Height != height || desc.MultiSampleType != D3DMULTISAMPLE_NONE) return surface;
        DepthBuffer created;
        if (FAILED(device->CreateTexture(width, height, 1, D3DUSAGE_DEPTHSTENCIL, kReadableDepthFormat, D3DPOOL_DEFAULT, &created.texture, nullptr)) ||
            FAILED(created.texture->GetSurfaceLevel(0, &created.surface))) {
            Release(created.texture);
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
        Release(current);
    }

    bool IsWorldDepthBound(IDirect3DDevice9* device)
    {
        IDirect3DSurface9* current = nullptr;
        if (FAILED(get_depth.original(device, &current)) || !current) return false;
        const auto result = current == world_depth.surface;
        Release(current);
        return result;
    }

    bool IsDrawingAtScreenSize(IDirect3DDevice9* device)
    {
        IDirect3DSurface9* target = nullptr;
        D3DSURFACE_DESC desc{};
        const auto result = SUCCEEDED(device->GetRenderTarget(0, &target)) && SUCCEEDED(target->GetDesc(&desc)) && desc.Width == width && desc.Height == height;
        Release(target);
        return result;
    }

    bool IsDrawingToBackBuffer(IDirect3DDevice9* device)
    {
        IDirect3DSurface9 *target = nullptr, *back_buffer = nullptr;
        device->GetRenderTarget(0, &target);
        device->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &back_buffer);
        const auto result = target && target == back_buffer;
        Release(target);
        Release(back_buffer);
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
        Release(vertex_shader);
        float m[16] = {};
        if (FAILED(device->GetVertexShaderConstantF(0, m, 4))) return false;
        const auto rotation = std::abs(m[1]) + std::abs(m[2]) + std::abs(m[4]) + std::abs(m[6]) + std::abs(m[12]) + std::abs(m[13]);
        return rotation < 1e-8f && std::abs(m[15] - 1.f) < 1e-5f;
    }

    Float4 Pack(const Rgb& color, const float w) { return {color.r, color.g, color.b, w}; }
    Float4 Pack(const Vector3& v, const float w = 0.f) { return {v.x, v.y, v.z, w}; }
    Rgb Mix(const Rgb& a, const Rgb& b, const float t) { return {std::lerp(a.r, b.r, t), std::lerp(a.g, b.g, t), std::lerp(a.b, b.b, t)}; }
    Rgb Scale(const Rgb& color, const float scale) { return {color.r * scale, color.g * scale, color.b * scale}; }

    float Smoothstep(const float low, const float high, const float value)
    {
        const auto t = std::clamp((value - low) / (high - low), 0.f, 1.f);
        return t * t * (3.f - 2.f * t);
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
        Float4 depth_range, tone, mist_day, mist_night, night, shaft, shaft_style, grade, detail, moon, point_lights, point_bounds;
    };
    static_assert(sizeof(FinishConstants) == 18 * sizeof(Float4));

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
        c.detail = {image.sharpen ? image.sharpen_strength : 0.f, s.cycle ? 1.f : 0.f, image.grade ? 1.f : 0.f, Glow::GetRadiance() ? 1.f : 0.f};
        c.moon = {s.moon_gain, s.moon_transmission, s.moon_envelope, moon_fill};
        return c;
    }

    bool EnsureShader(IDirect3DDevice9* device, const BYTE* code, IDirect3DPixelShader9*& shader)
    {
        return shader || SUCCEEDED(device->CreatePixelShader(reinterpret_cast<const DWORD*>(code), &shader));
    }

    bool EnsureResources(IDirect3DDevice9* device)
    {
        if (!EnsureShader(device, sky_day_clear_ps, sky_shaders[0][0]) || !EnsureShader(device, sky_day_clouds_ps, sky_shaders[0][1]) ||
            !EnsureShader(device, sky_night_clear_ps, sky_shaders[1][0]) || !EnsureShader(device, sky_night_clouds_ps, sky_shaders[1][1]) ||
            !EnsureShader(device, finish_ps, finish_shader) || !EnsureShader(device, point_light_ps, light_shader)) {
            return false;
        }
        if (!saved_state && FAILED(device->CreateStateBlock(D3DSBT_ALL, &saved_state))) return false;
        if (unlit_surface) return true;
        IDirect3DSurface9* target = nullptr;
        if (FAILED(device->GetRenderTarget(0, &target))) return false;
        D3DSURFACE_DESC desc{};
        target->GetDesc(&desc);
        Release(target);
        if (SUCCEEDED(device->CreateTexture(desc.Width, desc.Height, 1, D3DUSAGE_RENDERTARGET, desc.Format, D3DPOOL_DEFAULT, &unlit_texture, nullptr)) &&
            SUCCEEDED(unlit_texture->GetSurfaceLevel(0, &unlit_surface))) {
            return true;
        }
        Release(unlit_texture);
        return false;
    }

    void BindTexture(IDirect3DDevice9* device, const DWORD stage, IDirect3DTexture9* texture, const D3DTEXTUREFILTERTYPE filter, const D3DTEXTUREADDRESS address_u = D3DTADDRESS_CLAMP, const D3DTEXTUREADDRESS address_v = D3DTADDRESS_CLAMP)
    {
        device->SetTexture(stage, texture);
        device->SetSamplerState(stage, D3DSAMP_MINFILTER, filter);
        device->SetSamplerState(stage, D3DSAMP_MAGFILTER, filter);
        device->SetSamplerState(stage, D3DSAMP_MIPFILTER, D3DTEXF_NONE);
        device->SetSamplerState(stage, D3DSAMP_ADDRESSU, address_u);
        device->SetSamplerState(stage, D3DSAMP_ADDRESSV, address_v);
        device->SetSamplerState(stage, D3DSAMP_SRGBTEXTURE, FALSE);
    }

    void DrawFullscreen(IDirect3DDevice9* device, const float depth)
    {
        struct Vertex {
            float x, y, z, rhw, u, v;
        };
        const auto right = static_cast<float>(width) - .5f;
        const auto bottom = static_cast<float>(height) - .5f;
        const Vertex quad[] = {{-.5f, -.5f, depth, 1.f, 0.f, 0.f}, {right, -.5f, depth, 1.f, 1.f, 0.f}, {-.5f, bottom, depth, 1.f, 0.f, 1.f}, {right, bottom, depth, 1.f, 1.f, 1.f}};
        draw_up.original(device, D3DPT_TRIANGLESTRIP, 2, quad, sizeof(Vertex));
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
        device->SetFVF(D3DFVF_XYZRHW | D3DFVF_TEX1);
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
            const auto aurora = SkyTextures::Get(device, Id::Aurora);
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

    struct LightConstants {
        Float4 screen, right, up, ahead, sun, phase, depth_range, light, radiance, fire_slot, fire_depth, fire_center, shape;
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
        std::array<PointLight, kMaxPointLights> lights;
        auto count = FlameLights::Collect(lights);
        SunShadows::PrepareFireShadows(device, lights.data(), count);
        count += SpellLights::Collect(std::span(lights).subspan(count));
        count += GlowLights::Collect(std::span(lights).subspan(count));
        if (!count) return false;
        constexpr auto z_near = GameWorldCompositor::kZNear;
        constexpr auto z_far = GameWorldCompositor::kZFar;
        constexpr auto depth_scale = z_far / (z_far - z_near);
        LightConstants c;
        FillView(camera, c);
        c.depth_range = {depth_scale, depth_scale * z_near, 0.f, 0.f};
        BindTexture(device, 0, world_depth.texture, D3DTEXF_POINT);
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
        IDirect3DSurface9* mask = nullptr;
        // Lights go to their own target and the finish adds them, so the light mask is not read back and rewritten.
        if (point_light_surface && all.right > all.left && SUCCEEDED(device->GetRenderTarget(0, &mask)) && SUCCEEDED(device->SetRenderTarget(0, point_light_surface))) {
            const D3DRECT area = {all.left, all.top, all.right, all.bottom};
            device->Clear(1, &area, D3DCLEAR_TARGET, 0, 1.f, 0);
            point_lights_drawn = true;
            point_light_bounds = all;
        }
        device->SetRenderState(D3DRS_SCISSORTESTENABLE, TRUE);
        device->SetPixelShader(light_shader);
        for (size_t i = 0; i < count; ++i) {
            if (!visible[i]) continue;
            const auto& light = lights[i];
            const auto center = ZUp(light.position - camera.eye);
            c.light = Pack(center, light.radius);
            c.radiance = Pack(light.color, light.gain);
            c.shape = {light.wrap, 0.f, 0.f, 0.f};
            std::array<float, 12> shadow{};
            SunShadows::FireShadowFor(camera, light.position, &shadow);
            std::ranges::copy(shadow, &c.fire_slot.x);
            device->SetScissorRect(&bounds[i]);
            device->SetPixelShaderConstantF(0, &c.screen.x, sizeof(c) / sizeof(Float4));
            DrawFullscreen(device, 0.f);
        }
        device->SetRenderState(D3DRS_SCISSORTESTENABLE, FALSE);
        if (mask) {
            device->SetRenderTarget(0, mask);
            Release(mask);
        }
        device->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_SRCALPHA);
        device->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA);
        return true;
    }

    constexpr auto kDepthScale = GameWorldCompositor::kZFar / (GameWorldCompositor::kZFar - GameWorldCompositor::kZNear);

    bool LightScene(IDirect3DDevice9* device, const CameraBasis& camera)
    {
        if (!light_mask && (FAILED(device->CreateTexture(width, height, 1, D3DUSAGE_RENDERTARGET, D3DFMT_A16B16G16R16F, D3DPOOL_DEFAULT, &light_mask, nullptr)) ||
                            FAILED(light_mask->GetSurfaceLevel(0, &light_mask_surface)))) {
            Release(light_mask);
            return false;
        }
        if (!point_light && (FAILED(device->CreateTexture(width, height, 1, D3DUSAGE_RENDERTARGET, D3DFMT_A16B16G16R16F, D3DPOOL_DEFAULT, &point_light, nullptr)) ||
                             FAILED(point_light->GetSurfaceLevel(0, &point_light_surface)))) {
            Release(point_light);
        }
        point_lights_drawn = false;
        IDirect3DSurface9* scene = nullptr;
        if (FAILED(device->GetRenderTarget(0, &scene))) return false;
        if (!shadow_half && (FAILED(device->CreateTexture((width + 1) / 2, (height + 1) / 2, 1, D3DUSAGE_RENDERTARGET, D3DFMT_A16B16G16R16F, D3DPOOL_DEFAULT, &shadow_half, nullptr)) ||
                             FAILED(shadow_half->GetSurfaceLevel(0, &shadow_half_surface)))) {
            Release(shadow_half);
        }
        device->SetRenderTarget(0, light_mask_surface);
        device->SetRenderState(D3DRS_COLORWRITEENABLE, 0xf);
        auto lit = SunShadows::Apply(device, camera, world_depth.texture, water_depth_drawn ? water_depth.texture : nullptr, width, height, shadow_half, shadow_half_surface, kDepthScale, kDepthScale * GameWorldCompositor::kZNear);
        // The shadow pass writes every pixel, so the mask only needs clearing when it did not run.
        if (!lit) device->Clear(0, nullptr, D3DCLEAR_TARGET, D3DCOLOR_ARGB(0, 255, 255, 255), 1.f, 0);
        device->SetRenderState(D3DRS_COLORWRITEENABLE, D3DCOLORWRITEENABLE_RED | D3DCOLORWRITEENABLE_GREEN | D3DCOLORWRITEENABLE_BLUE);
        lit = DrawLights(device, camera) || lit;
        device->SetRenderState(D3DRS_COLORWRITEENABLE, 0xf);
        device->SetRenderTarget(0, scene);
        lit = lit && SUCCEEDED(device->StretchRect(scene, nullptr, unlit_surface, nullptr, D3DTEXF_NONE));
        Release(scene);
        return lit;
    }

    void DrawFinish(IDirect3DDevice9* device, const CameraBasis& camera, const bool scene_lit, IDirect3DTexture9* bloom)
    {
        if (!scene_lit) {
            IDirect3DSurface9* target = nullptr;
            if (FAILED(device->GetRenderTarget(0, &target))) return;
            const auto copied = SUCCEEDED(device->StretchRect(target, nullptr, unlit_surface, nullptr, D3DTEXF_NONE));
            Release(target);
            if (!copied) return;
        }
        auto constants = BuildFinishConstants(camera);
        constants.point_lights.y = bloom ? 1.f : 0.f;
        constants.point_lights.z = scene_lit ? 1.f : 0.f;
        BindTexture(device, 0, unlit_texture, D3DTEXF_POINT);
        BindTexture(device, 1, world_depth.texture, D3DTEXF_POINT);
        BindTexture(device, 2, Glow::GetRadiance(), D3DTEXF_POINT);
        BindTexture(device, 3, point_lights_drawn ? point_light : nullptr, D3DTEXF_POINT);
        BindTexture(device, 4, scene_lit ? light_mask : nullptr, D3DTEXF_POINT);
        BindTexture(device, 5, bloom, D3DTEXF_LINEAR);
        device->SetRenderState(D3DRS_ZENABLE, D3DZB_FALSE);
        device->SetRenderState(D3DRS_ALPHABLENDENABLE, FALSE);
        device->SetPixelShader(finish_shader);
        device->SetPixelShaderConstantF(0, &constants.screen.x, sizeof(constants) / sizeof(Float4));
        DrawFullscreen(device, 0.f);
    }

    void Compose(IDirect3DDevice9* device)
    {
        if (composed || rendering || !world_drawn || !depth_is_ready || !IsDrawingToBackBuffer(device)) return;
        composed = true;
        if (!environment.active) return;
        if (!frame_camera_valid) return;
        // The game eases its camera struct while zooming or turning; the terrain draw has the camera it really drew with.
        if (CameraBasis drawn; SunShadows::GetDrawnCamera(&drawn)) frame_camera = drawn;
        const auto& camera = frame_camera;
        if (!EnsureResources(device) || FAILED(saved_state->Capture())) {
            Fail(RendererStatus::DeviceError, "the graphics device refused a resource the effects need");
            return;
        }
        rendering = true;
        IDirect3DSurface9* game_depth = nullptr;
        get_depth.original(device, &game_depth);
        SetPassStates(device);
        if (environment_settings.sky && environment.cycle) {
            set_depth.original(device, world_depth.surface);
            DrawSky(device, camera);
        }
        set_depth.original(device, nullptr);
        const auto scene_lit = LightScene(device, camera);
        DrawFinish(device, camera, scene_lit, Glow::Blur(device));
        for (auto stage = 0u; stage < 6; ++stage) device->SetTexture(stage, nullptr);
        saved_state->Apply();
        set_depth.original(device, game_depth);
        Release(game_depth);
        rendering = false;
        status = environment.cycle ? RendererStatus::Rendering : RendererStatus::OwnSky;
    }

    bool IsAdditive(IDirect3DDevice9* device)
    {
        DWORD blends = FALSE, destination = D3DBLEND_ZERO;
        device->GetRenderState(D3DRS_ALPHABLENDENABLE, &blends);
        if (blends) device->GetRenderState(D3DRS_DESTBLEND, &destination);
        return blends && destination == D3DBLEND_ONE;
    }

    bool IsGlowWritingDepth(IDirect3DDevice9* device)
    {
        DWORD writes_depth = FALSE;
        if (!IsAdditive(device)) return false;
        device->GetRenderState(D3DRS_ZWRITEENABLE, &writes_depth);
        return writes_depth;
    }

    template <typename Call>
    void DrawWaterDepth(IDirect3DDevice9* device, Call&& call)
    {
        if (!water_depth.surface &&
            (FAILED(device->CreateTexture(width, height, 1, D3DUSAGE_DEPTHSTENCIL, kReadableDepthFormat, D3DPOOL_DEFAULT, &water_depth.texture, nullptr)) ||
             FAILED(water_depth.texture->GetSurfaceLevel(0, &water_depth.surface)))) {
            Release(water_depth.texture);
            return;
        }
        constexpr std::array kStates = {D3DRS_COLORWRITEENABLE, D3DRS_ZENABLE, D3DRS_ZWRITEENABLE, D3DRS_ZFUNC, D3DRS_STENCILENABLE};
        std::array<DWORD, kStates.size()> saved{};
        for (size_t i = 0; i < kStates.size(); ++i) device->GetRenderState(kStates[i], &saved[i]);
        IDirect3DSurface9* scene_depth = nullptr;
        get_depth.original(device, &scene_depth);
        rendering = true;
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
        rendering = false;
        Release(scene_depth);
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
        auto soft_cutout = false;
        DWORD cutout_reference = 0;
        IDirect3DPixelShader9* game_pixel_shader = nullptr;
        IDirect3DPixelShader9* unshadowed = nullptr;
        if (enabled && !composed && !rendering) {
            DWORD depth_test = D3DZB_TRUE;
            device->GetRenderState(D3DRS_ZENABLE, &depth_test);
            if (depth_test) {
                const auto depth_bound = IsWorldDepthBound(device);
                if (!world_drawn) world_drawn = depth_is_ready && depth_bound;
                hide_depth = world_drawn && environment.cycle && environment_settings.sky && IsGlowWritingDepth(device);
                is_water = world_drawn && WaterMaterial::Bind(device);
                const auto agent_draw = world_drawn && !is_water && depth_bound && MapModels::ObserveDraw(device);
                const auto emissive = agent_draw && IsAdditive(device);
                glow = world_drawn && !is_water && Glow::Wants(device, width, height, emissive) && (emissive ? IsDrawingAtScreenSize(device) : IsDrawingToBackBuffer(device));
                if (world_drawn && !is_water) {
                    if (!agent_draw && depth_bound) SpellLights::Observe(device);
                    FlameLights::Observe(device, batch, width, height);
                    rendering = true;
                    SunShadows::Observe(device, depth_bound);
                    rendering = false;
                    skip = SunShadows::HidesNativeShadow(device);
                    DWORD blends = FALSE, writes_depth = FALSE, alpha_test = FALSE, source = 0;
                    device->GetRenderState(D3DRS_ALPHABLENDENABLE, &blends);
                    device->GetRenderState(D3DRS_ZWRITEENABLE, &writes_depth);
                    device->GetRenderState(D3DRS_ALPHATESTENABLE, &alpha_test);
                    device->GetRenderState(D3DRS_SRCBLEND, &source);
                    device->GetRenderState(D3DRS_ALPHAREF, &cutout_reference);
                    soft_cutout = !skip && !agent_draw && blends && writes_depth && alpha_test && source == D3DBLEND_SRCALPHA && (cutout_reference & 0xff) < 128;
                    device->GetPixelShader(&game_pixel_shader);
                    unshadowed = skip ? nullptr : SunShadows::TerrainWithoutBakedShadow(device, game_pixel_shader);
                }
            }
            else if (world_drawn && IsScreenSpaceDraw(device)) {
                Compose(device);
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
            device->SetRenderState(D3DRS_ALPHAREF, 128);
            rendering = true;
            call();
            rendering = false;
            device->SetRenderState(D3DRS_ALPHAREF, cutout_reference);
            device->SetRenderState(D3DRS_COLORWRITEENABLE, color_writes);
        }
        if (is_water && SUCCEEDED(result) && SunShadows::IsActive()) DrawWaterDepth(device, call);
        if (glow && SUCCEEDED(result)) {
            rendering = true;
            Glow::Capture(device, width, height, [&] { call(); });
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
        hooks_created = false;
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
        world_drawn = depth_is_ready = false;
        status = RendererStatus::WaitingForWorld;
        enabled = true;
        ForEachHook([](auto& hook, auto, int) { GW::Hook::EnableHooks(hook.target); });
        return true;
    }

    void Disable(IDirect3DDevice9* device)
    {
        if (!enabled) return;
        enabled = false;
        RestoreGameDepth(device);
        ForEachHook([](auto& hook, auto, int) { GW::Hook::DisableHooks(hook.target); });
        ReleaseDeviceResources();
        SkyTextures::ReleaseTextures();
        WaterMaterial::Release();
        FlameLights::Release();
        SunShadows::Release();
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
        if (!in_world) status = RendererStatus::WaitingForWorld;
        environment = in_world ? EvaluateEnvironment(environment_settings, GW::Map::GetMapID()) : EnvironmentState{};
        WaterMaterial::BeginFrame(water, environment);
        frame_camera_valid = ReadCamera(width, height, &frame_camera);
        const auto& camera = frame_camera;
        const auto has_camera = frame_camera_valid;
        FlameLights::BeginFrame(lights, environment, has_camera ? &camera : nullptr);
        Glow::BeginFrame(lights, environment.active && lights.enabled);
        SpellLights::BeginFrame(lights, environment, has_camera ? &camera : nullptr);
        GlowLights::BeginFrame(lights, environment, has_camera ? &camera : nullptr);
        SunShadows::BeginFrame(shadows, environment, has_camera ? &camera : nullptr);
        composed = !in_world;
    }

    void OnDeviceReset(IDirect3DDevice9* device)
    {
        if (!enabled) return;
        RestoreGameDepth(device);
        ReleaseDeviceResources();
        SunShadows::ReleaseDeviceResources();
        composed = true;
    }

    void Terminate()
    {
        Disable(GW::Render::GetDevice());
        RemoveHooks();
        for (auto& row : sky_shaders) {
            for (auto& shader : row) Release(shader);
        }
        Release(finish_shader);
        Release(light_shader);
    }

    bool IsEnabled() { return enabled; }
    RendererStatus GetStatus() { return status; }
    const EnvironmentState& GetEnvironment() { return environment; }
} // namespace GwForever::SceneRenderer
