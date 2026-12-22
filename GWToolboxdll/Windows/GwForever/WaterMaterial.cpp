#include "stdafx.h"

#include <GWCA/GameEntities/Agent.h>
#include <GWCA/Managers/AgentMgr.h>

#include <Windows/GwForever/SkyTextures.h>
#include <Windows/GwForever/WaterMaterial.h>

#include "Shaders/water_ps.h"
#include "Shaders/water_vs.h"

namespace {
    using namespace GwForever;

    constexpr DWORD kGameWaterPixelShader[] = {
        0xffff0101, 0x00000051, 0xa00f0003, 0x00000000, 0x00000000, 0x00000000, 0x3f800000, 0x00000042, 0xb00f0000, 0x00000043, 0xb00f0001, 0xb0e40000, 0x00000042, 0xb00f0002,
        0x00000043, 0xb00f0003, 0xb0e40000, 0x00000005, 0xb00f0003, 0xb0e40003, 0xa0e40000, 0x00000005, 0xb00f0001, 0xb0e40001, 0xa0e40001, 0x00000005, 0xb0080001, 0xb0ff0002,
        0xa0ff0001, 0x00000005, 0xb0070001, 0xb0e40001, 0xb0ff0001, 0x00000012, 0x80070000, 0xb0ff0003, 0xb0e40003, 0xb0e40001, 0x40000005, 0x80080000, 0xb6ff0003, 0xb6ff0001,
        0x00000012, 0x80070000, 0x90ff0000, 0x80e40000, 0xa0e40002, 0x40000004, 0x80080000, 0x81ff0000, 0x90ff0000, 0xa0ff0003, 0x0000ffff
    };
    constexpr DWORD kGameWaterVertexShader[] = {
        0xfffe0101, 0x00000051, 0xa00f0015, 0x3f800000, 0x00000000, 0x00000000, 0x00000000, 0x0000001f, 0x80000000, 0x900f0000, 0x00000009, 0xc0010000, 0x90e40000, 0xa0e40000,
        0x00000009, 0xc0020000, 0x90e40000, 0xa0e40001, 0x00000009, 0xc0040000, 0x90e40000, 0xa0e40002, 0x00000009, 0xc0080000, 0x90e40000, 0xa0e40003, 0x00000009, 0x80010000,
        0x90e40000, 0xa0e40007, 0x00000009, 0x80020000, 0x90e40000, 0xa0e40008, 0x00000001, 0x80080000, 0xa0000015, 0x00000009, 0x80040000, 0x90e40000, 0xa0e40009, 0x00000009,
        0x80010001, 0x90e40000, 0xa0e40004, 0x00000009, 0x80020001, 0x90e40000, 0xa0e40005, 0x00000009, 0x80040001, 0x90e40000, 0xa0e40006, 0x00000009, 0xe0010000, 0x80e40000,
        0xa0e4000d, 0x00000002, 0x80070001, 0x81e40001, 0xa0e40011, 0x00000009, 0xe0020000, 0x80e40000, 0xa0e4000e, 0x00000008, 0x80010001, 0x80e40001, 0x80e40001, 0x00000009,
        0xe0010003, 0x80e40000, 0xa0e4000f, 0x00000007, 0x80080001, 0x80000001, 0x00000009, 0xe0020003, 0x80e40000, 0xa0e40010, 0x00000005, 0x80080003, 0x80aa0001, 0x80ff0001,
        0x00000004, 0x80080002, 0x90aa0000, 0xa1aa0012, 0xa0ff0012, 0x00000004, 0x80080001, 0x80aa0000, 0xa1aa0013, 0xa0ff0013, 0x0000000a, 0x80080002, 0x80ff0002, 0x80ff0001,
        0x00000001, 0x80080001, 0xa0000015, 0x00000004, 0x80080001, 0x80aa0000, 0xa1550012, 0x80ff0001, 0x00000005, 0xe0030002, 0x81ff0003, 0xa0000014, 0x0000000b, 0x80080001,
        0x80ff0002, 0x80ff0001, 0x0000000b, 0x80080001, 0x80ff0001, 0xa0550015, 0x00000009, 0x80010001, 0x80e40000, 0xa0e4000a, 0x00000009, 0x80020001, 0x80e40000, 0xa0e4000b,
        0x00000009, 0x80040001, 0x80e40000, 0xa0e4000c, 0x0000000a, 0xd0080000, 0x80ff0001, 0xa0000015, 0x00000001, 0xe00f0001, 0x80a40001, 0x00000001, 0xc00f0001, 0xa0000015,
        0x00000001, 0xd0070000, 0xa0000015, 0x0000ffff
    };

    constexpr UINT kFirstConstant = 4;
    constexpr DWORD kCloudStage = 4;
    constexpr uint64_t kStepLifetimeMs = 620;
    constexpr uint64_t kStepIntervalMs = 317;

    struct Float4 {
        float x = 0.f, y = 0.f, z = 0.f, w = 0.f;
    };

    struct WaterConstants {
        Float4 reflection_bump, shore_bump, drift, control, light, glint, incident, sky, cloud_color, cloud_drift, cloud_frame, cloud_shape, bank, glow;
        Float4 steps[2];
    };
    constexpr UINT kConstantCount = sizeof(WaterConstants) / sizeof(Float4);

    struct Step {
        GW::Vec3f position;
        uint64_t time = 0;
    };

    constexpr std::pair<D3DSAMPLERSTATETYPE, DWORD> kCloudSampler[] = {
        {D3DSAMP_ADDRESSU, D3DTADDRESS_WRAP}, {D3DSAMP_ADDRESSV, D3DTADDRESS_WRAP}, {D3DSAMP_MINFILTER, D3DTEXF_LINEAR}, {D3DSAMP_MAGFILTER, D3DTEXF_LINEAR}, {D3DSAMP_MIPFILTER, D3DTEXF_NONE}, {D3DSAMP_SRGBTEXTURE, FALSE}
    };

    struct SavedBindings {
        IDirect3DPixelShader9* pixel_shader = nullptr;
        IDirect3DVertexShader9* vertex_shader = nullptr;
        IDirect3DBaseTexture9* texture = nullptr;
        std::array<DWORD, std::size(kCloudSampler)> sampler = {};
        Float4 constants[kConstantCount];
    };

    IDirect3DPixelShader9* game_shader = nullptr;
    std::unordered_set<IDirect3DPixelShader9*> other_shaders;
    IDirect3DPixelShader9* pixel_shader = nullptr;
    IDirect3DVertexShader9* vertex_shader = nullptr;
    bool shaders_failed = false;

    bool active = false;
    WaterConstants frame;
    SavedBindings saved;
    GW::Constants::MapID map_id = static_cast<GW::Constants::MapID>(0);
    std::array<Step, 2> steps;
    double drift_phase = 0.;
    uint64_t previous_tick = 0;
    uint32_t draws = 0, last_draws = 0;

    template <typename T>
    void ReleaseObject(T*& object)
    {
        if (!object) return;
        object->Release();
        object = nullptr;
    }

    template <typename Shader, size_t N>
    bool HasCode(Shader* shader, const DWORD (&expected)[N])
    {
        UINT size = 0;
        if (FAILED(shader->GetFunction(nullptr, &size)) || size != sizeof(expected)) return false;
        DWORD code[N];
        return SUCCEEDED(shader->GetFunction(code, &size)) && memcmp(code, expected, sizeof(expected)) == 0;
    }

    bool IsGameWater(IDirect3DDevice9* device)
    {
        IDirect3DPixelShader9* current = nullptr;
        device->GetPixelShader(&current);
        if (!current) return false;
        current->Release();
        if (current != game_shader) {
            if (other_shaders.contains(current)) return false;
            if (!HasCode(current, kGameWaterPixelShader)) {
                other_shaders.insert(current);
                return false;
            }
            ReleaseObject(game_shader);
            game_shader = current;
            game_shader->AddRef();
        }
        IDirect3DVertexShader9* current_vertex = nullptr;
        device->GetVertexShader(&current_vertex);
        if (!current_vertex) return false;
        const auto matches = HasCode(current_vertex, kGameWaterVertexShader);
        current_vertex->Release();
        return matches;
    }

    bool EnsureShaders(IDirect3DDevice9* device)
    {
        if (shaders_failed) return false;
        if (!pixel_shader) shaders_failed |= FAILED(device->CreatePixelShader(reinterpret_cast<const DWORD*>(&water_ps), &pixel_shader));
        if (!vertex_shader) shaders_failed |= FAILED(device->CreateVertexShader(reinterpret_cast<const DWORD*>(&water_vs), &vertex_shader));
        return !shaders_failed;
    }

    bool ReadBumpMatrix(IDirect3DDevice9* device, const DWORD stage, Float4& out)
    {
        constexpr D3DTEXTURESTAGESTATETYPE states[] = {D3DTSS_BUMPENVMAT00, D3DTSS_BUMPENVMAT01, D3DTSS_BUMPENVMAT10, D3DTSS_BUMPENVMAT11};
        float values[4] = {};
        for (auto i = 0; i < 4; ++i) {
            DWORD bits = 0;
            if (FAILED(device->GetTextureStageState(stage, states[i], &bits))) return false;
            values[i] = std::bit_cast<float>(bits);
            if (!std::isfinite(values[i])) return false;
        }
        out = {values[0], values[1], values[2], values[3]};
        return true;
    }

    bool HasProjectedReflection(IDirect3DDevice9* device)
    {
        DWORD transform = 0;
        device->GetTextureStageState(1, D3DTSS_TEXTURETRANSFORMFLAGS, &transform);
        if (transform != D3DTTFF_PROJECTED) return false;
        for (auto stage = 0u; stage < 4; ++stage) {
            IDirect3DBaseTexture9* texture = nullptr;
            device->GetTexture(stage, &texture);
            const auto is_flat = texture && texture->GetType() == D3DRTYPE_TEXTURE;
            ReleaseObject(texture);
            if (!is_flat) return false;
        }
        return true;
    }

    Float4 GetShoreTexel(IDirect3DDevice9* device)
    {
        IDirect3DBaseTexture9* texture = nullptr;
        device->GetTexture(3, &texture);
        if (!texture) return {};
        D3DSURFACE_DESC desc{};
        static_cast<IDirect3DTexture9*>(texture)->GetLevelDesc(0, &desc);
        texture->Release();
        return desc.Width && desc.Height ? Float4{2.f / desc.Width, 2.f / desc.Height} : Float4{};
    }

    bool IsPremultiplied(IDirect3DDevice9* device)
    {
        constexpr std::pair<D3DRENDERSTATETYPE, DWORD> expected[] = {
            {D3DRS_ZWRITEENABLE, FALSE}, {D3DRS_ALPHABLENDENABLE, TRUE}, {D3DRS_ALPHATESTENABLE, FALSE}, {D3DRS_SRCBLEND, D3DBLEND_ONE}, {D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA}
        };
        return std::ranges::all_of(expected, [device](const auto& item) {
            DWORD value = 0;
            return SUCCEEDED(device->GetRenderState(item.first, &value)) && value == item.second;
        });
    }

    float Saturate(const float value) { return std::clamp(value, 0.f, 1.f); }
    Rgb Mix(const Rgb& a, const Rgb& b, const float t) { return {std::lerp(a.r, b.r, t), std::lerp(a.g, b.g, t), std::lerp(a.b, b.b, t)}; }
    Float4 Pack(const Rgb& color, const float scale, const float w) { return {color.r * scale, color.g * scale, color.b * scale, w}; }

    void TrackSteps(const uint64_t now)
    {
        const auto player = GW::Agents::GetControlledCharacter();
        if (!player || !player->GetIsMoving() || now - steps[0].time < kStepIntervalMs) return;
        steps[1] = steps[0];
        steps[0] = {{player->pos.x, player->pos.y, player->z}, now};
    }

    void FillLight(const EnvironmentState& s)
    {
        const auto is_moon = s.moon_gain > 0.f;
        const auto power = Saturate(is_moon ? s.moon_gain : s.sun_gain);
        const auto warmth = Saturate(s.dawn + s.dusk);
        const auto height = Saturate(s.light_direction.b);
        const auto color = is_moon ? Rgb{.73f, .88f, 1.f} : Mix({1.f, .98f, .90f}, {1.f, .64f, .25f}, warmth);
        frame.light = {s.light_direction.r, s.light_direction.g, s.light_direction.b, .34f};
        frame.glint = Pack(color, power * (is_moon ? 6.6f : 4.15f), 0.f);
        frame.incident = Pack(color, power * (is_moon ? .66f : 1.04f) * (.82f + .18f * height), .11f + .18f * height);
    }

    void FillSky(const EnvironmentState& s)
    {
        const auto& palette = GetSkyPalette(s.profile, s.map_id);
        const auto twilight = Saturate(s.dawn + s.dusk);
        const auto daylight = Mix(FromHex(palette.daylight), FromHex(palette.sunset), twilight);
        const auto cloud = Mix(Mix({.92f, .94f, .96f}, FromHex(palette.cloud_base), .35f + .4f * twilight), {.10f, .15f, .26f}, s.night);
        frame.sky = Pack(Mix(daylight, FromHex(palette.night_rim), s.night), 1.f, .34f);
        frame.cloud_color = Pack(cloud, 1.f, 0.f);
        frame.cloud_drift = {s.cloud_x, s.cloud_y, s.cloud_scale, kCloudProjection};
        frame.cloud_frame = {s.cloud_frame[0], s.cloud_frame[1], s.cloud_frame[2], s.cloud_frame[3]};
        frame.cloud_shape = {s.cloud_cutoff, s.cloud_inverse_width, s.cloud_opacity, 0.f};
    }

    void Save(IDirect3DDevice9* device)
    {
        device->GetPixelShader(&saved.pixel_shader);
        device->GetVertexShader(&saved.vertex_shader);
        device->GetTexture(kCloudStage, &saved.texture);
        for (size_t i = 0; i < saved.sampler.size(); ++i) device->GetSamplerState(kCloudStage, kCloudSampler[i].first, &saved.sampler[i]);
        device->GetPixelShaderConstantF(kFirstConstant, &saved.constants[0].x, kConstantCount);
    }
} // namespace

namespace GwForever::WaterMaterial {
    void BeginFrame(const WaterSettings& settings, const EnvironmentState& environment)
    {
        last_draws = std::exchange(draws, 0);
        active = settings.enabled && settings.strength > 0.f && environment.active && environment.profile.biome != Biome::Volcanic;
        if (map_id != environment.map_id) {
            map_id = environment.map_id;
            other_shaders.clear();
            steps = {};
        }
        if (!active) return;

        const auto now = GetTickCount64();
        const auto elapsed = std::min<uint64_t>(now - previous_tick, 125);
        previous_tick = now;
        const auto wave_scale = 1.f + .06f * environment.wind;
        drift_phase = std::fmod(drift_phase + elapsed * settings.speed * wave_scale / 64000., 1.);
        const auto phase = static_cast<float>(drift_phase);

        TrackSteps(now);
        FillLight(environment);
        FillSky(environment);
        const auto is_warm_water = environment.profile.biome == Biome::Coast || environment.profile.biome == Biome::Jungle;
        const auto glow = is_warm_water ? .27f * Saturate((environment.night - .55f) / .45f) : 0.f;
        frame.drift = {phase * 2.f, phase * 3.f, phase * -4.f, phase};
        frame.control = {settings.strength, settings.ripples * wave_scale, settings.sparkle, settings.tint};
        frame.glow = {glow, .26f, .14f, 0.f};
        for (size_t i = 0; i < steps.size(); ++i) {
            const auto& [position, time] = steps[i];
            const auto age = time ? static_cast<float>(now - time) / kStepLifetimeMs : 1.f;
            frame.steps[i] = {position.x, position.y, position.z, std::min(age, 1.f)};
        }
    }

    bool Bind(IDirect3DDevice9* device)
    {
        if (!active || !IsGameWater(device) || !EnsureShaders(device) || !HasProjectedReflection(device)) return false;
        auto constants = frame;
        if (!ReadBumpMatrix(device, 1, constants.reflection_bump) || !ReadBumpMatrix(device, 3, constants.shore_bump)) return false;
        constants.bank = GetShoreTexel(device);
        constants.bank.z = .24f;
        constants.bank.w = .14f;
        if (!IsPremultiplied(device)) constants.glow.z = 0.f;
        const auto clouds = SkyTextures::Get(device, SkyTextures::Id::Clouds);
        if (!clouds) constants.cloud_shape.z = 0.f;

        Save(device);
        device->SetTexture(kCloudStage, clouds);
        for (const auto& [state, value] : kCloudSampler) device->SetSamplerState(kCloudStage, state, value);
        device->SetPixelShaderConstantF(kFirstConstant, &constants.reflection_bump.x, kConstantCount);
        device->SetVertexShader(vertex_shader);
        device->SetPixelShader(pixel_shader);
        ++draws;
        return true;
    }

    void Unbind(IDirect3DDevice9* device)
    {
        device->SetPixelShader(saved.pixel_shader);
        device->SetVertexShader(saved.vertex_shader);
        device->SetPixelShaderConstantF(kFirstConstant, &saved.constants[0].x, kConstantCount);
        device->SetTexture(kCloudStage, saved.texture);
        for (size_t i = 0; i < saved.sampler.size(); ++i) device->SetSamplerState(kCloudStage, kCloudSampler[i].first, saved.sampler[i]);
        ReleaseObject(saved.pixel_shader);
        ReleaseObject(saved.vertex_shader);
        ReleaseObject(saved.texture);
    }

    void Release()
    {
        active = false;
        ReleaseObject(game_shader);
        ReleaseObject(pixel_shader);
        ReleaseObject(vertex_shader);
        other_shaders.clear();
        shaders_failed = false;
        draws = last_draws = 0;
    }

    uint32_t GetDrawCount() { return last_draws; }
} // namespace GwForever::WaterMaterial
