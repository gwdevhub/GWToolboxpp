#include "stdafx.h"

#include <GWCA/GameEntities/Camera.h>
#include <GWCA/Managers/CameraMgr.h>
#include <GWCA/Managers/MapMgr.h>
#include <GWCA/Managers/RenderMgr.h>
#include <GWCA/Managers/UIMgr.h>
#include <GWCA/Utilities/Hooker.h>

#include <Logger.h>
#include <Utils/GameWorldCompositor.h>
#include <Windows/EnvironmentAndLighting/D3DResources.h>
#include <Windows/EnvironmentAndLighting/FlameLights.h>
#include <Windows/EnvironmentAndLighting/SceneRenderer.h>
#include <Windows/EnvironmentAndLighting/SkyTextures.h>
#include <Windows/EnvironmentAndLighting/GameSky.h>
#include <Windows/EnvironmentAndLighting/SkyOpenness.h>
#include <Windows/EnvironmentAndLighting/Glow.h>
#include <Windows/EnvironmentAndLighting/Gloss.h>
#include <Windows/EnvironmentAndLighting/Lights.h>
#include <Windows/EnvironmentAndLighting/MapModels.h>
#include <Windows/EnvironmentAndLighting/EffectLights.h>
#include <Windows/EnvironmentAndLighting/SunShadows.h>

#include "Shaders/finish_ps.h"
#include "Shaders/shaft_ps.h"
#include "Shaders/point_light_ps.h"
#include "Shaders/small_light_ps.h"
#include "Shaders/sky_day_clear_ps.h"
#include "Shaders/sky_day_clouds_ps.h"
#include "Shaders/sky_night_clear_ps.h"
#include "Shaders/sky_day_cloud_layer_ps.h"
#include "Shaders/sky_night_cloud_layer_ps.h"
#include "Shaders/sky_night_clouds_ps.h"

namespace {
    using namespace EnvironmentAndLighting;

    constexpr DWORD kColorChannels = D3DCOLORWRITEENABLE_RED | D3DCOLORWRITEENABLE_GREEN | D3DCOLORWRITEENABLE_BLUE;


    struct DepthBuffer : RenderTexture {
        IDirect3DSurface9* game_surface = nullptr;
    };

    template <typename Fn>
    struct DeviceHook {
        Fn target = nullptr;
        Fn original = nullptr;
    };

    constexpr int kFirstEffectSortGroup = 15;

    DeviceHook<HRESULT(WINAPI*)(IDirect3DDevice9*, DWORD, IDirect3DSurface9*)> set_target;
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
    bool was_map_loaded = false;
    GW::HookEntry map_context_hook;
    bool enabled = false;
    bool rendering = false;
    bool world_drawn = false;
    CameraBasis frame_camera;
    bool frame_camera_valid = false;
    bool composed = false;
    bool sky_drawn = false;
    bool game_sky_drawn = false;
    bool depth_is_ready = false;
    bool game_depth_on_readable = false;
    // Asking the device on every draw is costly, so both answers are kept until the game rebinds.
    enum class Binding : uint8_t { Unknown, No, Yes };
    Binding world_depth_bound = Binding::Unknown, screen_sized_target = Binding::Unknown;

    void ForgetBindings() { world_depth_bound = screen_sized_target = Binding::Unknown; }
    auto status = RendererStatus::Off;
    const char* failure = nullptr;

    UINT width = 0, height = 0;
    DepthBuffer world_depth;
    RenderTexture game_readable_depth;
    const RenderTexture* scene_depth = &world_depth;
    DepthBuffer water_depth;
    IDirect3DSurface9* water_target = nullptr;
    bool water_depth_drawn = false;
    RenderTexture unlit, early_shadow;
    bool shadows_applied = false;
    IDirect3DStateBlock9* saved_state = nullptr;

    IDirect3DPixelShader9* sky_light_shaders[2][2] = {};
    IDirect3DPixelShader9* cloud_layer_shaders[2] = {};
    // Bound in place of the game's cloud texture, its zero alpha leaves the panorama alone.
    IDirect3DTexture9* clear_texture = nullptr;
    IDirect3DPixelShader9* finish_shader = nullptr;
    IDirect3DPixelShader9* shaft_shader = nullptr;
    IDirect3DPixelShader9* light_shader = nullptr;
    IDirect3DPixelShader9* small_light_shader = nullptr;
    RenderTexture shadow_half, point_light, own_light;
    bool point_lights_drawn = false;
    std::vector<PointLight> light_candidates;
    std::vector<PointLight> small_light_candidates;

    struct SmallLightVertex {
        float x, y, z, rhw;
        Float4 light, radiance, shape;
    };
    constexpr DWORD kSmallLightFormat = D3DFVF_XYZRHW | D3DFVF_TEX3 | D3DFVF_TEXCOORDSIZE4(0) | D3DFVF_TEXCOORDSIZE4(1) | D3DFVF_TEXCOORDSIZE4(2);
    std::vector<SmallLightVertex> small_light_quads;
    RECT point_light_bounds{};

    EnvironmentSettings environment_settings;
    // The game's own sky is tinted by the time of day whenever the clock runs.
    bool game_sky_tinted = false;
    EnvironmentState game_sky_reference;
    ImageSettings image_settings;
    EnvironmentState environment;
    float highlight_strength = 0.f;

    void ReleaseDeviceResources()
    {
        ReleaseObject(saved_state);
        for (auto* target : {&unlit, &early_shadow, &shadow_half, &point_light, &own_light}) target->Release();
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
        ForgetBindings();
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
        if (status != reason || failure != message) {
            Log::Warning("Environment and Lighting: %s", message);
            EventLog.Add("%s", message);
        }
        failure = message;
        status = reason;
    }

    // The game may not rebind its main depth until a device reset, so after a late load SSAO's is the only one seen.
    bool HasSceneDepth() { return world_depth.surface || game_readable_depth.surface; }

    bool ReadBackBufferSize(IDirect3DDevice9* device)
    {
        if (width && height) return true;
        IDirect3DSurface9* back_buffer = nullptr;
        if (FAILED(device->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &back_buffer)) || !back_buffer) return false;
        D3DSURFACE_DESC desc{};
        back_buffer->GetDesc(&desc);
        ReleaseObject(back_buffer);
        if (desc.MultiSampleType != D3DMULTISAMPLE_NONE) {
            Fail(RendererStatus::Multisampled, "Turn off the game's anti-aliasing to use the effects.");
            return false;
        }
        width = desc.Width;
        height = desc.Height;
        return width && height;
    }

    IDirect3DSurface9* ToReadableDepth(IDirect3DDevice9* device, IDirect3DSurface9* surface)
    {
        if (!surface || surface == world_depth.surface || surface == game_readable_depth.surface) return surface;
        // With SSAO on the world's depth is in the game's readable depth, so the passes after it test against that.
        if (surface == world_depth.game_surface) return scene_depth->surface ? scene_depth->surface : world_depth.surface;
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
            Fail(RendererStatus::DepthUnavailable, "This graphics device has no readable depth buffer.");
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
        world_depth_bound = Binding::Unknown;
        ReleaseObject(current);
    }

    bool IsWorldDepthBound(IDirect3DDevice9* device)
    {
        if (world_depth_bound != Binding::Unknown) return world_depth_bound == Binding::Yes;
        IDirect3DSurface9* current = nullptr;
        if (FAILED(get_depth.original(device, &current)) || !current) return false;
        const auto result = current == world_depth.surface || current == game_readable_depth.surface;
        world_depth_bound = result ? Binding::Yes : Binding::No;
        ReleaseObject(current);
        return result;
    }

    bool IsDrawingAtScreenSize(IDirect3DDevice9* device)
    {
        if (screen_sized_target != Binding::Unknown) return screen_sized_target == Binding::Yes;
        IDirect3DSurface9* target = nullptr;
        D3DSURFACE_DESC desc{};
        const auto result = SUCCEEDED(device->GetRenderTarget(0, &target)) && SUCCEEDED(target->GetDesc(&desc)) && desc.Width == width && desc.Height == height;
        screen_sized_target = result ? Binding::Yes : Binding::No;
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
        Float4 horizon, source, cloud_base;
        Float4 cloud_drift, cloud_frame, family_a, family_b, cloud_shape;
        Float4 options, night_sky, moon, aurora;
    };
    static_assert(sizeof(SkyConstants) == 18 * sizeof(Float4));

    struct FinishConstants {
        Float4 screen, right, up, ahead, light, phase;
        Float4 depth_range, tone, mist_day, mist_night, night, shaft, shaft_style, grade, detail, moon, point_lights, point_bounds, point_texel, shade;
        Float4 shelter;
        Float4 game_sky_horizon, game_sky_middle, game_sky_zenith;
    };
    static_assert(sizeof(FinishConstants) == 24 * sizeof(Float4));

    template <typename Constants>
    void FillView(const CameraBasis& camera, Constants& c, const EnvironmentState& s = environment)
    {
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

    struct SkyBands {
        Rgb horizon, middle, zenith;
    };

    SkyBands SkyColours(const EnvironmentState& s)
    {
        const auto& settings = environment_settings;
        const auto warmth = Warmth(s);
        const auto overcast = s.cloud_cover;
        SkyBands bands;
        bands.horizon = Mix({.77f, .85f, .92f}, {1.f, .64f, .48f}, warmth);
        bands.horizon = Mix(bands.horizon, {.74f, .78f, .85f}, overcast * .74f);
        bands.horizon = Mix(bands.horizon, Scale({.066f, .099f, .174f}, .57f + .69f * settings.night_light), s.night);
        bands.middle = Mix({.625f, .842f, .965f}, {.988f, .648f, .55f}, warmth);
        bands.middle = Mix(bands.middle, Scale({.049f, .149f, .293f}, .85f + .39f * settings.night_light), s.night);
        bands.zenith = Mix({.21f, .46f, .74f}, {.23f, .18f, .39f}, warmth);
        bands.zenith = Mix(bands.zenith, {.008f, .015f, .048f}, s.night);
        return bands;
    }

    SkyConstants BuildSkyConstants(const CameraBasis& camera, const EnvironmentState& s)
    {
        const auto& settings = environment_settings;
        const auto warmth = Warmth(s);
        const auto overcast = s.cloud_cover;
        const auto source = Mix(Mix({1.f, .96f, .78f}, {1.f, .55f, .24f}, warmth), {.73f, .85f, 1.f}, s.night);
        const auto shaded_cloud = Mix({.455f, .559f, .714f}, {.254f, .218f, .397f}, warmth);
        const auto galaxy_angle = settings.galaxy_angle * .0174532925f;
        const auto& families = s.cloud_families;

        SkyConstants c;
        FillView(camera, c, s);
        c.horizon = Pack(SkyColours(s).horizon, 0.f);
        c.source = Pack(source, 1.f - s.moon_envelope * (1.f - s.moon_transmission));
        c.cloud_base = Pack(shaded_cloud, std::lerp(1.f, .735f, overcast * overcast));
        c.cloud_drift = {s.cloud_x, s.cloud_y, s.cloud_scale, kCloudProjection};
        c.cloud_frame = {s.cloud_frame[0], s.cloud_frame[1], s.cloud_frame[2], s.cloud_frame[3]};
        c.family_a = {families[0], families[1], s.cloud_opacity, s.cloud_light};
        c.family_b = {families[2], families[3], families[4], families[5]};
        c.cloud_shape = {s.cloud_cutoff, s.cloud_inverse_width, s.cloud_thickness, families[6]};
        c.options = {overcast, settings.sun_and_moon ? 1.f : 0.f, DirectionalWeight(), settings.style_strength * (1.f - .64f * overcast)};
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
        const auto warmth = Warmth(s);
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
        c.shelter = {SkyOpenness::GetExposure(), 0.f, 0.f, 0.f};
        c.shaft.z *= c.shelter.x;
        if (game_sky_tinted) {
            // The game's sky shows the map's own time, so it is tinted by how our sky at this hour differs from ours at that time.
            const auto now = SkyColours(s), then = SkyColours(game_sky_reference);
            const auto ratio = [](const Rgb& a, const Rgb& b) { return Rgb{std::min(2.f, a.r / std::max(.001f, b.r)), std::min(2.f, a.g / std::max(.001f, b.g)), std::min(2.f, a.b / std::max(.001f, b.b))}; };
            c.game_sky_horizon = Pack(ratio(now.horizon, then.horizon), 1.f);
            c.game_sky_middle = Pack(ratio(now.middle, then.middle), 0.f);
            c.game_sky_zenith = Pack(ratio(now.zenith, then.zenith), 0.f);
        }
        return c;
    }

    bool EnsureResources(IDirect3DDevice9* device)
    {
        if (!EnsurePixelShader(device, sky_day_clear_ps, &sky_light_shaders[0][0]) || !EnsurePixelShader(device, sky_day_clouds_ps, &sky_light_shaders[0][1]) ||
            !EnsurePixelShader(device, sky_night_clear_ps, &sky_light_shaders[1][0]) || !EnsurePixelShader(device, sky_night_clouds_ps, &sky_light_shaders[1][1]) ||
            !EnsurePixelShader(device, sky_day_cloud_layer_ps, &cloud_layer_shaders[0]) || !EnsurePixelShader(device, sky_night_cloud_layer_ps, &cloud_layer_shaders[1]) ||
            !EnsurePixelShader(device, finish_ps, &finish_shader) || !EnsurePixelShader(device, shaft_ps, &shaft_shader) || !EnsurePixelShader(device, point_light_ps, &light_shader) ||
            !EnsurePixelShader(device, small_light_ps, &small_light_shader)) {
            return false;
        }
        if (!saved_state && !EventLog.Check(device->CreateStateBlock(D3DSBT_ALL, &saved_state), "a state block")) return false;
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

    // Our clouds go right over the game's sky, and its lights over the finished scene.
    enum class SkyLayer { Clouds, Lights };

    void DrawSky(IDirect3DDevice9* device, const CameraBasis& camera, const SkyLayer layer)
    {
        using SkyTextures::Id;
        // Clouds over the game's sky are lit at the map's own time, as its panorama is, so the finish takes both to the hour alike.
        const auto& state = layer == SkyLayer::Clouds ? game_sky_reference : environment;
        const auto is_night = state.night > 0.f;
        const auto cloud_sheet = environment_settings.clouds ? SkyTextures::Get(device, Id::Clouds) : nullptr;
        const auto cloud_variants = environment_settings.clouds ? SkyTextures::Get(device, Id::CloudVariants) : nullptr;
        const auto has_clouds = cloud_sheet && cloud_variants;
        if (layer == SkyLayer::Clouds && !has_clouds) return;
        auto constants = BuildSkyConstants(camera, state);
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
        device->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_ONE);
        device->SetRenderState(D3DRS_DESTBLEND, layer == SkyLayer::Clouds ? D3DBLEND_INVSRCALPHA : D3DBLEND_ONE);
        device->SetPixelShader(layer == SkyLayer::Clouds ? cloud_layer_shaders[is_night] : sky_light_shaders[is_night][has_clouds]);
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
        if (!SphereInView(camera, center, radius, GameWorldCompositor::kZNear)) return false;
        const auto w = Dot(center, camera.ahead);
        auto left = -1.f, top = -1.f, right = 1.f, bottom = 1.f;
        // The sphere's tangents through the eye bound it on screen exactly; one reaching behind the near plane may cover it all.
        if (w - radius > GameWorldCompositor::kZNear) {
            const auto bound = [&](const float a, const float scale, float* low, float* high) {
                const auto spread = radius * std::sqrt(a * a + w * w - radius * radius);
                const auto depth = w * w - radius * radius;
                *low = (a * w - spread) / depth * scale;
                *high = (a * w + spread) / depth * scale;
            };
            bound(Dot(center, camera.right), camera.scale_x, &left, &right);
            bound(Dot(center, camera.up), camera.scale_y, &top, &bottom);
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
        Lights::Collect(&lights, &small_light_candidates);
        const auto count = lights.size();
        SunShadows::PrepareLightShadows(device, lights.data(), count);
        if (!count && small_light_candidates.empty()) return false;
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
        small_light_quads.clear();
        for (const auto& light : small_light_candidates) {
            if (small_light_quads.size() >= kMaxSmallLights * 6) break;
            const auto center = ZUp(light.position - camera.eye);
            RECT bound;
            if (!ProjectLightBounds(camera, center, light.radius, &bound)) continue;
            all = {std::min(all.left, bound.left), std::min(all.top, bound.top), std::max(all.right, bound.right), std::max(all.bottom, bound.bottom)};
            const auto half = to_half(bound);
            const auto left = static_cast<float>(half.left) - .5f, top = static_cast<float>(half.top) - .5f;
            const auto right = static_cast<float>(half.right) - .5f, bottom = static_cast<float>(half.bottom) - .5f;
            const SmallLightVertex corner = {0.f, 0.f, 0.f, 1.f, Pack(center, light.radius), Pack(light.color, light.gain), {light.wrap, light.body, 0.f, 0.f}};
            const std::array<std::pair<float, float>, 6> corners = {{{left, top}, {right, top}, {left, bottom}, {left, bottom}, {right, top}, {right, bottom}}};
            for (const auto& [x, y] : corners) {
                small_light_quads.push_back(corner);
                small_light_quads.back().x = x;
                small_light_quads.back().y = y;
            }
        }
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
        if (point_lights_drawn && !small_light_quads.empty()) {
            const Float4 detail = {gloss ? highlight_strength : 0.f, kPointLightScale, 0.f, 0.f};
            device->SetPixelShader(small_light_shader);
            device->SetPixelShaderConstantF(0, &c.screen.x, 7);
            device->SetPixelShaderConstantF(7, &detail.x, 1);
            device->SetFVF(kSmallLightFormat);
            draw_up.original(device, D3DPT_TRIANGLELIST, static_cast<UINT>(small_light_quads.size() / 3), small_light_quads.data(), sizeof(SmallLightVertex));
            device->SetFVF(kScreenVertexFormat);
        }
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

    bool ApplySunShadows(IDirect3DDevice9* device, const CameraBasis& camera, RenderTexture& coarse)
    {
        coarse.Create(device, (width + 1) / 2, (height + 1) / 2, D3DUSAGE_RENDERTARGET, D3DFMT_R16F);
        return SunShadows::Apply(device, camera, scene_depth->texture, water_depth_drawn ? water_depth.texture : nullptr, width, height, coarse.texture, coarse.surface, kDepthScale, kDepthScale * GameWorldCompositor::kZNear);
    }

    bool LightScene(IDirect3DDevice9* device, const CameraBasis& camera, bool* shadowed)
    {
        *shadowed = false;
        point_light.Create(device, (width + 1) / 2, (height + 1) / 2, D3DUSAGE_RENDERTARGET, D3DFMT_A16B16G16R16F);
        own_light.Create(device, (width + 1) / 2, (height + 1) / 2, D3DUSAGE_RENDERTARGET, D3DFMT_R16F);
        point_lights_drawn = false;
        SkyOpenness::Measure(device, {environment.light_direction.r, environment.light_direction.g, environment.light_direction.b});
        IDirect3DSurface9* scene = nullptr;
        if (FAILED(device->GetRenderTarget(0, &scene))) return false;
        if (FAILED(device->StretchRect(scene, nullptr, unlit.surface, nullptr, D3DTEXF_NONE))) {
            ReleaseObject(scene);
            return false;
        }
        device->SetRenderTarget(0, unlit.surface);
        device->SetRenderState(D3DRS_COLORWRITEENABLE, D3DCOLORWRITEENABLE_ALPHA);
        *shadowed = !shadows_applied && ApplySunShadows(device, camera, shadow_half);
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
        // The shadow pass is done with the half-resolution target by now, so the shafts' march reuses it.
        const auto shafts = constants.shaft.z > 0.f && shadow_half.surface;
        if (shafts) {
            DeviceState state(device);
            state.RenderTarget(shadow_half.surface);
            BindTexture(device, 0, scene_depth->texture, D3DTEXF_POINT);
            device->SetPixelShader(shaft_shader);
            device->SetPixelShaderConstantF(0, &constants.screen.x, sizeof(constants) / sizeof(Float4));
            const auto quad = ScreenQuad(shadow_half.width, shadow_half.height);
            draw_up.original(device, D3DPT_TRIANGLESTRIP, 2, quad.data(), sizeof(ScreenVertex));
        }
        constants.shaft.z = shafts ? constants.shaft.z : 0.f;
        constants.point_lights.y = bloom ? 1.f : 0.f;
        constants.point_lights.z = shadows_applied ? 2.f : shadowed ? 1.f : 0.f;
        const auto gloss = Gloss::GetMask();
        constants.point_lights.w = gloss ? highlight_strength : 0.f;
        BindTexture(device, 0, unlit.texture, D3DTEXF_POINT);
        BindTexture(device, 1, scene_depth->texture, D3DTEXF_POINT);
        BindTexture(device, 2, Glow::GetRadiance(), D3DTEXF_POINT);
        BindTexture(device, 3, point_lights_drawn ? point_light.texture : nullptr, D3DTEXF_POINT);
        BindTexture(device, 4, shadows_applied ? early_shadow.texture : nullptr, D3DTEXF_POINT);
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
        if (!game_sky_tinted || !environment_settings.clouds || !UseDrawnCamera()) return;
        if (!EnsureResources(device) || FAILED(saved_state->Capture())) return;
        rendering = true;
        IDirect3DSurface9* game_depth = nullptr;
        get_depth.original(device, &game_depth);
        SetPassStates(device);
        set_depth.original(device, scene_depth->surface);
        DrawSky(device, frame_camera, SkyLayer::Clouds);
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
            Fail(RendererStatus::DeviceError, "The graphics device stopped accepting a resource the effects need. Turn Mod effects off and on to retry.");
            return;
        }
        rendering = true;
        IDirect3DSurface9* game_depth = nullptr;
        get_depth.original(device, &game_depth);
        SetPassStates(device);
        set_depth.original(device, nullptr);
        auto shadowed = false;
        const auto copied = LightScene(device, camera, &shadowed);
        DrawFinish(device, camera, copied, shadowed, Glow::Blur(device));
        if (game_sky_tinted && (environment.night > 0.f || environment_settings.sun_and_moon)) {
            set_depth.original(device, scene_depth->surface);
            DrawSky(device, camera, SkyLayer::Lights);
        }
        for (auto stage = 0u; stage < 9; ++stage) device->SetTexture(stage, nullptr);
        saved_state->Apply();
        set_depth.original(device, game_depth);
        ReleaseObject(game_depth);
        rendering = false;
        status = environment.cycle ? RendererStatus::Rendering : RendererStatus::OwnSky;
    }

    // See-through effects such as falling snow write no depth, so the sun's shadows must be down before the game draws them.
    void ShadeBeforeEffects(IDirect3DDevice9* device)
    {
        if (!environment.active || !UseDrawnCamera() || !EnsureResources(device)) return;
        if (FAILED(saved_state->Capture())) return;
        IDirect3DSurface9 *scene = nullptr, *game_depth = nullptr;
        if (FAILED(device->GetRenderTarget(0, &scene))) return;
        rendering = true;
        get_depth.original(device, &game_depth);
        SetPassStates(device);
        set_depth.original(device, nullptr);
        if (SUCCEEDED(device->StretchRect(scene, nullptr, unlit.surface, nullptr, D3DTEXF_NONE))) {
            device->SetRenderTarget(0, unlit.surface);
            device->SetRenderState(D3DRS_COLORWRITEENABLE, D3DCOLORWRITEENABLE_ALPHA);
            // Its half-resolution first pass is kept, so the finish still knows where the shade fell.
            shadows_applied = ApplySunShadows(device, frame_camera, early_shadow);
            device->SetRenderTarget(0, scene);
        }
        if (shadows_applied) {
            const auto radiance = Glow::GetRadiance();
            auto constants = BuildFinishConstants(frame_camera);
            constants.detail = {0.f, 0.f, 0.f, radiance ? 1.f : 0.f};
            constants.point_lights = {0.f, 0.f, 1.f, 0.f};
            constants.shaft.z = 0.f;
            constants.shelter.x = 1.f;
            constants.game_sky_horizon.w = 0.f;
            SetPassStates(device);
            device->SetRenderState(D3DRS_ZENABLE, D3DZB_FALSE);
            device->SetRenderState(D3DRS_ALPHABLENDENABLE, FALSE);
            BindTexture(device, 0, unlit.texture, D3DTEXF_POINT);
            BindTexture(device, 1, scene_depth->texture, D3DTEXF_POINT);
            BindTexture(device, 2, radiance, D3DTEXF_POINT);
            device->SetPixelShader(finish_shader);
            device->SetPixelShaderConstantF(0, &constants.screen.x, sizeof(constants) / sizeof(Float4));
            DrawFullscreen(device, 0.f);
        }
        for (auto stage = 0u; stage < 9; ++stage) device->SetTexture(stage, nullptr);
        saved_state->Apply();
        set_depth.original(device, game_depth);
        ReleaseObject(game_depth);
        ReleaseObject(scene);
        rendering = false;
    }

    template <typename Call>
    void DrawWaterDepth(IDirect3DDevice9* device, Call&& call)
    {
        // Shadows on water are soft, so the water's depth is kept at half resolution, drawn without colour.
        const auto half_width = (width + 1) / 2, half_height = (height + 1) / 2;
        if (!water_depth.Create(device, half_width, half_height, D3DUSAGE_DEPTHSTENCIL, kReadableDepthFormat)) return;
        if (!water_target && !EventLog.Check(device->CreateRenderTarget(half_width, half_height, static_cast<D3DFORMAT>(MAKEFOURCC('N', 'U', 'L', 'L')), D3DMULTISAMPLE_NONE, 0, FALSE, &water_target, nullptr), "the water shadow target")) return;
        DeviceState state(device);
        IDirect3DSurface9* scene_depth = nullptr;
        get_depth.original(device, &scene_depth);
        rendering = true;
        state.RenderTarget(water_target);
        set_depth.original(device, water_depth.surface);
        if (!water_depth_drawn) clear.original(device, 0, nullptr, D3DCLEAR_ZBUFFER, 0, 1.f, 0);
        water_depth_drawn = true;
        constexpr std::pair<D3DRENDERSTATETYPE, DWORD> kStates[] = {{D3DRS_COLORWRITEENABLE, 0}, {D3DRS_ZENABLE, D3DZB_TRUE}, {D3DRS_ZWRITEENABLE, TRUE}, {D3DRS_ZFUNC, D3DCMP_LESSEQUAL}, {D3DRS_STENCILENABLE, FALSE}};
        state.RenderStates(kStates);
        call();
        set_depth.original(device, scene_depth);
        rendering = false;
        ReleaseObject(scene_depth);
    }

    bool EnsureClearTexture(IDirect3DDevice9* device)
    {
        if (clear_texture) return true;
        if (!EventLog.Check(device->CreateTexture(1, 1, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &clear_texture, nullptr), "the blank cloud texture")) return false;
        D3DLOCKED_RECT lock{};
        if (SUCCEEDED(clear_texture->LockRect(0, &lock, nullptr, 0))) {
            *static_cast<uint32_t*>(lock.pBits) = 0;
            clear_texture->UnlockRect(0);
        }
        return true;
    }

    template <typename Call>
    HRESULT RunDraw(IDirect3DDevice9* device, const DrawBatch& batch, Call&& call)
    {
        GW::Hook::EnterHook();
        auto is_water = false;
        auto skip = false;
        auto glow = false;
        auto lamps = false;
        auto clear_map_clouds = false;
        auto marker = false;
        auto gloss = false;
        auto soft_cutout = false;
        IDirect3DPixelShader9* game_pixel_shader = nullptr;
        IDirect3DPixelShader9* unshadowed = nullptr;
        if (enabled && resources_ready && !composed && !rendering) {
            MapModels::BeginDraw(device);
            DWORD depth_test = D3DZB_TRUE;
            device->GetRenderState(D3DRS_ZENABLE, &depth_test);
            if (depth_test) {
                const auto state = DrawSetup::Read(device);
                const auto depth_bound = IsWorldDepthBound(device);
                if (!world_drawn && depth_is_ready && depth_bound) world_drawn = true;
                // With SSAO on the game draws the world into a target of its own, so the world is told by its depth, not the back buffer.
                const auto drawing_world = depth_bound && IsDrawingAtScreenSize(device);
                if (world_drawn && drawing_world && !shadows_applied && MapModels::CurrentDrawSortGroup() >= kFirstEffectSortGroup) ShadeBeforeEffects(device);
                const auto map_part = MapModels::CurrentDrawIsMapPart();
                device->GetPixelShader(&game_pixel_shader);
                is_water = world_drawn && WaterMaterial::Bind(device, game_pixel_shader);
                const auto agent_draw = world_drawn && !is_water && depth_bound && MapModels::ObserveDraw(device, state);
                const auto emissive = agent_draw && state.Additive();
                marker = drawing_world && !is_water && !agent_draw && !map_part && ((world_drawn && MapModels::CurrentDrawIsMarker()) || IsInterfaceInWorld(device));
                lamps = drawing_world && world_drawn && !is_water && !agent_draw && MapModels::CurrentDrawHasLamps(device, game_pixel_shader);
                glow = (world_drawn || marker) && !is_water && drawing_world && Glow::Wants(device, state, width, height, emissive, marker, lamps);
                gloss = world_drawn && !is_water && drawing_world && Gloss::Wants(device, game_pixel_shader);
                if (world_drawn && !is_water) {
                    if (!agent_draw && depth_bound) EffectLights::Observe(device, state);
                    FlameLights::Observe(device, state, batch, width, height);
                    rendering = true;
                    auto worn_cloth = false;
                    SunShadows::Observe(device, depth_bound);
                    if (Vector3 cloth; depth_bound && MapModels::CurrentCloth(device, state, batch, &cloth, &worn_cloth)) SunShadows::DrawCloth(device, batch, cloth, worn_cloth);
                    rendering = false;
                    auto hidden_layer = false;
                    if (drawing_world) {
                        const auto game_sky = !state.writes_depth && !map_part && MapModels::CurrentDrawIsSky(frame_camera.eye);
                        const auto game_sun = game_sky && MapModels::CurrentDrawIsSkySun();
                        const auto canopy = game_sky && !game_sun && state.blends && GameSky::ObserveSkyLayer(device);
                        // Custom clouds stand in for the map's own, so they hide them the same way the setting does.
                        const auto hides_map_clouds = !environment_settings.map_clouds || environment_settings.clouds;
                        // The map's sun stays where the map set it, so it gives way to our sun and moon.
                        const auto hides_game_sun = game_sky_tinted && (environment.night > 0.f || environment_settings.sun_and_moon);
                        const auto kept_sky_layer = game_sky && state.blends && (game_sun ? !hides_game_sun : canopy ? environment_settings.map_canopy : !hides_map_clouds);
                        hidden_layer = game_sky && (game_sun ? hides_game_sun : state.blends && !kept_sky_layer);
                        clear_map_clouds = game_sky && !game_sun && !state.blends && hides_map_clouds && EnsureClearTexture(device);
                        // Our clouds go under the map's kept cloud layers, and otherwise after the last draw of the game's sky, so over its sun.
                        if (!sky_drawn && ((kept_sky_layer && !game_sun) || (!game_sky && game_sky_drawn))) DrawSkyAfterGameSky(device);
                        game_sky_drawn = game_sky_drawn || game_sky;
                    }
                    skip = SunShadows::HidesNativeShadow(state) || hidden_layer;
                    soft_cutout = !skip && !agent_draw && state.blends && state.writes_depth && state.alpha_test && state.source == D3DBLEND_SRCALPHA && (state.alpha_reference & 0xff) < 64;
                    unshadowed = skip ? nullptr : SunShadows::TerrainWithoutBakedShadow(device, game_pixel_shader);
                }
            }
            else if (world_drawn && IsScreenSpaceDraw(device)) {
                Compose(device);
            }
            else if (world_drawn && MapModels::CurrentDrawIsMarker()) {
                const auto state = DrawSetup::Read(device);
                marker = true;
                glow = Glow::Wants(device, state, width, height, false, true);
                FlameLights::Observe(device, state, batch, width, height);
            }
        }
        if (unshadowed) device->SetPixelShader(unshadowed);
        auto result = D3D_OK;
        {
            DeviceState state(device);
            // Grass blends with an alpha reference near zero, so its faint edges would carry its depth into the shadow pass.
            if (soft_cutout) state.RenderState(D3DRS_ZWRITEENABLE, FALSE);
            if (clear_map_clouds) state.Texture(1, clear_texture);
            if (!skip) result = call();
            if (soft_cutout) {
                device->SetRenderState(D3DRS_ZWRITEENABLE, TRUE);
                state.RenderState(D3DRS_COLORWRITEENABLE, 0);
                // Half-transparent leaves need depth too, or the finish reads them as the sky behind and leaves them unlit.
                state.RenderState(D3DRS_ALPHAREF, 64);
                rendering = true;
                call();
                rendering = false;
            }
        }
        if (is_water && SUCCEEDED(result) && SunShadows::IsActive()) DrawWaterDepth(device, call);
        if (glow && SUCCEEDED(result)) {
            rendering = true;
            Glow::Capture(device, width, height, [&] { call(); }, marker, lamps);
            rendering = false;
        }
        if (gloss && SUCCEEDED(result)) {
            rendering = true;
            Gloss::Capture(device, width, height, [&] { call(); });
            rendering = false;
        }
        if (unshadowed) device->SetPixelShader(game_pixel_shader);
        if (game_pixel_shader) game_pixel_shader->Release();
        if (is_water) WaterMaterial::Unbind();
        GW::Hook::LeaveHook();
        return result;
    }

    HRESULT WINAPI OnSetTarget(IDirect3DDevice9* device, const DWORD index, IDirect3DSurface9* surface)
    {
        GW::Hook::EnterHook();
        const auto result = set_target.original(device, index, surface);
        if (!index) screen_sized_target = Binding::Unknown;
        GW::Hook::LeaveHook();
        return result;
    }

    HRESULT WINAPI OnSetDepth(IDirect3DDevice9* device, IDirect3DSurface9* surface)
    {
        GW::Hook::EnterHook();
        const auto chosen = enabled && !rendering ? ToReadableDepth(device, surface) : surface;
        if (!rendering) game_depth_on_readable = surface && surface == world_depth.game_surface && chosen == game_readable_depth.surface;
        const auto result = set_depth.original(device, chosen);
        world_depth_bound = Binding::Unknown;
        GW::Hook::LeaveHook();
        return result;
    }

    HRESULT WINAPI OnGetDepth(IDirect3DDevice9* device, IDirect3DSurface9** surface)
    {
        GW::Hook::EnterHook();
        const auto result = get_depth.original(device, surface);
        const auto bound = SUCCEEDED(result) && surface ? *surface : nullptr;
        const auto stands_in = bound && (bound == world_depth.surface || (game_depth_on_readable && bound == game_readable_depth.surface));
        if (!rendering && stands_in && world_depth.game_surface) {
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
        if (clears_depth && SUCCEEDED(result) && HasSceneDepth() && IsWorldDepthBound(device)) {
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
        action(set_target, OnSetTarget, 37);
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
        SkyOpenness::ReleaseDeviceResources();
        SkyTextures::ReleaseTextures();
        WaterMaterial::Release();
        SunShadows::Release();
        Lights::Release();
        for (auto& row : sky_light_shaders) {
            for (auto& shader : row) ReleaseObject(shader);
        }
        for (auto& shader : cloud_layer_shaders) ReleaseObject(shader);
        ReleaseObject(clear_texture);
        ReleaseObject(finish_shader);
        ReleaseObject(shaft_shader);
        ReleaseObject(light_shader);
        ReleaseObject(small_light_shader);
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

namespace EnvironmentAndLighting::SceneRenderer {
    bool Enable(IDirect3DDevice9* device)
    {
        if (enabled) return true;
        if (!device || !CreateHooks(device)) {
            Fail(RendererStatus::DeviceError, "Could not attach to the graphics device. Restart the game and try again.");
            return false;
        }
        EventLog.AddDeviceSummary(device, "Effects on");
        SkyTextures::RequestBake();
        composed = true;
        world_drawn = depth_is_ready = was_map_loaded = false;
        status = RendererStatus::WaitingForWorld;
        enabled = true;
        GW::UI::RegisterUIMessageCallback(
            &map_context_hook, GW::UI::UIMessage::kLoadMapContext, [](GW::HookStatus*, GW::UI::UIMessage, void*, void*) { was_map_loaded = false; }, 0x8000);
        // Each hook change suspends every game thread, so the hooks stay attached and pass draws through while disabled.
        if (!hooks_enabled) ForEachHook([](auto& hook, auto, int) { GW::Hook::EnableHooks(hook.target); });
        hooks_enabled = true;
        return true;
    }

    void Disable(IDirect3DDevice9* device)
    {
        if (!enabled) return;
        enabled = false;
        GW::UI::RemoveUIMessageCallback(&map_context_hook);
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
        const auto map_loaded = GW::Map::GetIsMapLoaded();
        const auto entered_map = map_loaded && !was_map_loaded;
        was_map_loaded = map_loaded;
        if (!map_loaded) status = RendererStatus::WaitingForWorld;
        environment = map_loaded ? EvaluateEnvironment(environment_settings, GW::Map::GetMapID()) : EnvironmentState{};
        game_sky_tinted = environment.cycle;
        if (game_sky_tinted) {
            auto map_time = environment_settings;
            map_time.change_time = map_time.place_sun = false;
            map_time.sun_and_moon = true;
            game_sky_reference = EvaluateEnvironment(map_time, environment.map_id);
            game_sky_reference.cloud_cover = environment.cloud_cover;
        }
        WaterMaterial::BeginFrame(water, environment);
        frame_camera_valid = ReadCamera(width, height, &frame_camera);
        const auto& camera = frame_camera;
        const auto has_camera = frame_camera_valid;
        SkyOpenness::BeginFrame(environment.map_id, environment.active, image_settings.eye_adaptation);
        Lights::BeginFrame(lights, environment, has_camera ? &camera : nullptr);
        Glow::BeginFrame(lights, environment.active && lights.enabled);
        highlight_strength = lights.highlights;
        Gloss::BeginFrame(environment.active && highlight_strength > 0.f);
        SunShadows::BeginFrame(shadows, environment, has_camera ? &camera : nullptr);
        GameSky::BeginFrame(environment.map_id);
        // Entering a map and turning the effects on load the same way: every target and every caster at once, before the first effect.
        if (environment.active && (!resources_ready || entered_map)) {
            const auto device = GW::Render::GetDevice();
            if (!resources_ready && device && HasSceneDepth()) {
                const auto half_width = (width + 1) / 2, half_height = (height + 1) / 2;
                const auto failed_part = !EnsureResources(device) ? "Could not create the shaders or the screen copy. Update your graphics driver, or lower the game's resolution, then turn Mod effects off and on."
                                         : !point_light.Create(device, half_width, half_height, D3DUSAGE_RENDERTARGET, D3DFMT_A16B16G16R16F) ||
                                                 !own_light.Create(device, half_width, half_height, D3DUSAGE_RENDERTARGET, D3DFMT_R16F) ||
                                                 !shadow_half.Create(device, half_width, half_height, D3DUSAGE_RENDERTARGET, D3DFMT_R16F)
                                             ? "Could not create the light buffers. Your graphics card may be out of memory or too old. Lower the game's resolution, then turn Mod effects off and on."
                                         : !Glow::Prepare(device, width, height)  ? "Could not create the glow buffers. Set Glow around flames and spells to 0 under Advanced > Lights, then turn Mod effects off and on."
                                         : !Gloss::Prepare(device, width, height) ? "Could not create the highlight buffer. Set Highlights on shiny equipment to 0 under Advanced > Lights, then turn Mod effects off and on."
                                         : !SunShadows::Prepare(device)           ? "Could not create the shadow maps. Untick High-resolution shadows, or Sun and moon shadows and Lights cast shadows, then turn Mod effects off and on."
                                                                                  : nullptr;
                if (failed_part) Fail(RendererStatus::DeviceError, failed_part);
                resources_ready = !failed_part;
            }
            resources_ready = resources_ready && device && SkyTextures::UploadReady(device, AuroraPossible(environment_settings, environment.map_id));
            if (resources_ready) MapModels::Load(device);
            else was_map_loaded = false;
        }
        const auto waiting = status == RendererStatus::WaitingForWorld || status == RendererStatus::Preparing || status == RendererStatus::NoDepthSurface || status == RendererStatus::NoWorldDraw;
        if (environment.active && waiting) status = !HasSceneDepth() ? RendererStatus::NoDepthSurface : resources_ready ? RendererStatus::NoWorldDraw : RendererStatus::Preparing;
        composed = !map_loaded;
        sky_drawn = game_sky_drawn = shadows_applied = false;
        ForgetBindings();
    }

    void OnDeviceReset(IDirect3DDevice9* device)
    {
        if (enabled) RestoreGameDepth(device);
        ReleaseDeviceResources();
        SunShadows::ReleaseDeviceResources();
        SkyOpenness::ReleaseDeviceResources();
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
    const char* GetFailure() { return failure; }
    const EnvironmentState& GetEnvironment() { return environment; }
} // namespace EnvironmentAndLighting::SceneRenderer
