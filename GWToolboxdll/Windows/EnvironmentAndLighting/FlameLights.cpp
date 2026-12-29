#include "stdafx.h"

#include <Windows/EnvironmentAndLighting/D3DResources.h>
#include <Windows/EnvironmentAndLighting/MapModels.h>

#include <Windows/EnvironmentAndLighting/FlameLights.h>
#include <Windows/EnvironmentAndLighting/TextureEmission.h>

namespace {
    using namespace EnvironmentAndLighting;

    constexpr float kMergeDistance = 80.f;
    constexpr uint32_t kSettleHits = 5;
    constexpr uint64_t kSettleMs = 250;
    constexpr uint64_t kForgetMs = 30000;
    constexpr uint64_t kVanishMs = 4000;
    constexpr size_t kMaxTracked = 48;
    constexpr uint64_t kCarriedForgetMs = 250;
    // Dust, mist, smoke and spray are pale; a glow that is not additive fire has to be clearly coloured to cast light.
    constexpr float kGlowSaturation = .45f;
    struct TrackedFlame {
        Vector3 position;
        Rgb color;
        float size = 0.f;
        float strength = 0.f;
        uint64_t first_seen = 0;
        uint64_t last_seen = 0;
        uint32_t hits = 0;
        float phase = 0.f;
        bool warm = true;
        uint64_t source = 0;
    };

    LightSettings settings;
    EnvironmentState environment;
    CameraBasis camera;
    bool active = false;
    uint64_t now = 0;
    std::vector<TrackedFlame> flames;
    struct CarriedFlame {
        Vector3 position;
        Rgb color;
        float size = 0.f;
        float strength = 0.f;
        uint64_t last_seen = 0;
    };
    std::unordered_map<uint64_t, CarriedFlame> carried;
    std::unordered_map<IDirect3DVertexShader9*, bool> clip_shaders;
    GW::Constants::MapID map_id = static_cast<GW::Constants::MapID>(0);


    bool IsWarm(const float r, const float g, const float b) { return r > .12f && g > r * .16f && r > g * 1.08f && g > b * 1.25f; }

    bool ReadsClipFromFirstInput(const DWORD* code, const size_t words)
    {
        constexpr DWORD kMatrix4x4 = 0x14, kDot4 = 0x09, kDeclare = 0x1f, kDefine = 0x51, kComment = 0xfffe, kEnd = 0xffff;
        constexpr DWORD kClipPosition = 0xc00f0000, kInput0 = 0x90e40000;
        for (size_t i = 1; i < words;) {
            const auto opcode = code[i] & 0xffff;
            if (opcode == kEnd) return false;
            if (opcode == kComment) {
                i += 1 + ((code[i] >> 16) & 0x7fff);
                continue;
            }
            const auto length = opcode == kDefine ? 5u : opcode == kDeclare ? 2u : 0u;
            if (length) {
                i += 1 + length;
                continue;
            }
            if (i + 3 >= words) return false;
            if (opcode == kMatrix4x4) return code[i + 1] == kClipPosition && code[i + 2] == kInput0 && code[i + 3] == 0xa0e40000;
            return opcode == kDot4 && (code[i + 1] & 0xfff0ffff) == (kClipPosition & 0xfff0ffff) && code[i + 2] == kInput0 && code[i + 3] == 0xa0e40000;
        }
        return false;
    }

    bool HasClipTransform(IDirect3DDevice9* device)
    {
        IDirect3DVertexShader9* shader = nullptr;
        device->GetVertexShader(&shader);
        if (!shader) return false;
        const auto found = clip_shaders.find(shader);
        auto result = found != clip_shaders.end() && found->second;
        if (found == clip_shaders.end()) {
            UINT size = 0;
            std::vector<DWORD> code;
            if (SUCCEEDED(shader->GetFunction(nullptr, &size)) && size >= 8) {
                code.resize(size / sizeof(DWORD));
                result = SUCCEEDED(shader->GetFunction(code.data(), &size)) && ReadsClipFromFirstInput(code.data(), code.size());
            }
            shader->AddRef();
            clip_shaders.emplace(shader, result);
        }
        shader->Release();
        return result;
    }

    // Sparkle cards on map props fade with ordinary alpha blending and write no depth.
    bool IsBlendedGlow(const DrawSetup& s)
    {
        return !s.writes_depth && s.blends && s.operation == D3DBLENDOP_ADD && s.source == D3DBLEND_SRCALPHA && s.destination == D3DBLEND_INVSRCALPHA;
    }

    bool BrightTexture(IDirect3DDevice9* device, const DrawSetup& state, Rgb* color, float* strength, bool* warm)
    {
        TextureSample sample;
        if (!TextureEmission::MeasureBound(device, state.UsesTextureAlpha(), &sample) || sample.bright_weight <= .2f) return false;
        const auto& bright = sample.bright;
        auto lit = sample.lit_strength;
        // A blended glow fades through the texture factor's alpha.
        if (IsBlendedGlow(state)) {
            DWORD factor = 0xffffffff;
            device->GetRenderState(D3DRS_TEXTUREFACTOR, &factor);
            lit *= static_cast<float>(factor >> 24) / 255.f;
        }
        const auto peak = Peak(bright);
        if (peak <= 0.f) return false;
        *warm = IsWarm(bright.r, bright.g, bright.b);
        const auto lowest = std::min({bright.r, bright.g, bright.b});
        if ((!*warm || IsBlendedGlow(state)) && peak - lowest < kGlowSaturation * peak) return false;
        *color = Scale(bright, 1.f / peak);
        *strength = lit;
        return true;
    }



    void Track(const MapModels::FlameSource& source, const Rgb& color, const float strength, const bool warm)
    {
        const auto& position = source.position;
        for (auto& flame : flames) {
            const auto d = flame.position - position;
            if (flame.source != source.key || Dot(d, d) > kMergeDistance * kMergeDistance) continue;
            // Particles spread and fade, so a flame's size and strength are smoothed like its position.
            flame.position = flame.position + (position - flame.position) * .1f;
            flame.color = Mix(flame.color, color, .1f);
            flame.size = std::lerp(flame.size, source.size, .1f);
            flame.strength = std::lerp(flame.strength, strength, .1f);
            flame.last_seen = now;
            ++flame.hits;
            return;
        }
        if (flames.size() >= kMaxTracked) return;
        const auto phase = std::fmod(std::abs(position.x * .0137f + position.y * .0071f), 6.2831853f);
        flames.push_back({position, color, source.size, strength, now, now, 1, phase, warm, source.key});
    }

    bool IsSettled(const TrackedFlame& flame) { return flame.hits >= kSettleHits && flame.last_seen - flame.first_seen >= kSettleMs; }

    bool IsInView(const Vector3& position)
    {
        const auto relative = ZUp(position - camera.eye);
        const auto w = Dot(relative, camera.ahead);
        return w > 1.f && w < settings.distance && std::abs(Dot(relative, camera.right) * camera.scale_x) < w && std::abs(Dot(relative, camera.up) * camera.scale_y) < w;
    }

    bool IsGone(const TrackedFlame& flame)
    {
        const auto unseen = now - flame.last_seen;
        if (!IsSettled(flame)) return unseen > kSettleMs * 2;
        return unseen > kForgetMs || (unseen > kVanishMs && IsInView(flame.position));
    }
} // namespace

namespace EnvironmentAndLighting::FlameLights {
    void BeginFrame(const LightSettings& next, const EnvironmentState& next_environment, const CameraBasis* next_camera)
    {
        settings = next;
        environment = next_environment;
        active = settings.enabled && settings.intensity > 0.f && environment.active && next_camera;
        if (map_id != environment.map_id) {
            map_id = environment.map_id;
            flames.clear();
            carried.clear();
        }
        if (!active) return;
        camera = *next_camera;
        now = GetTickCount64();
        std::erase_if(flames, IsGone);
    }

    bool IsAdditiveParticle(const DrawSetup& state)
    {
        const auto& s = state;
        return !s.writes_depth && s.blends && s.operation == D3DBLENDOP_ADD && s.depth_bias == 0 && (s.source == D3DBLEND_ONE || s.source == D3DBLEND_SRCALPHA) &&
               (s.destination == D3DBLEND_ONE || s.destination == D3DBLEND_INVSRCCOLOR);
    }

    void Observe(IDirect3DDevice9* device, const DrawSetup& state, const DrawBatch& batch, const UINT width, const UINT height)
    {
        if (!active || batch.primitives < 2 || (!IsAdditiveParticle(state) && !IsBlendedGlow(state))) return;
        if (!CoversScreen(device, width, height)) return;
        Rgb color;
        auto strength = 0.f;
        auto warm = false;
        MapModels::FlameSource source;
        if (!HasClipTransform(device) || !BrightTexture(device, state, &color, &strength, &warm) || !MapModels::CurrentFlame(&source)) return;
        // Spell particles on characters are lit by EffectLights and additive meshes by the glow lights; only fire is taken from those.
        if (source.carried && (!warm || IsBlendedGlow(state))) return;
        if (!warm && !source.particle && !IsBlendedGlow(state)) return;
        if (IsBlendedGlow(state)) source.position.z += source.to_middle;
        const auto to_eye = source.position - camera.eye;
        if (Dot(to_eye, to_eye) > settings.distance * settings.distance) return;
        if (!source.carried) {
            Track(source, color, strength, warm);
            return;
        }
        auto& flame = carried[source.key];
        const auto first = flame.last_seen == 0;
        flame.position = source.position;
        flame.color = first ? color : Mix(flame.color, color, .1f);
        flame.size = first ? source.size : std::lerp(flame.size, source.size, .1f);
        flame.strength = first ? strength : std::lerp(flame.strength, strength, .1f);
        flame.last_seen = now;
    }

    void Collect(std::vector<Emitter>* out)
    {
        if (!active) return;
        for (const auto& flame : flames) {
            const auto d = flame.position - camera.eye;
            const auto distance = std::sqrt(Dot(d, d));
            if (!IsSettled(flame) || distance >= settings.distance) continue;
            const auto fade = DistanceFade(distance, settings.distance);
            out->push_back({flame.position, flame.size, flame.color, flame.strength * fade, true, false, flame.warm, flame.phase, flame.source});
        }
        std::erase_if(carried, [](const auto& entry) { return now - entry.second.last_seen > kCarriedForgetMs; });
        for (const auto& [key, flame] : carried) out->push_back({flame.position, flame.size, flame.color, flame.strength, false, true, true, static_cast<float>(key % 628) * .01f, key});
    }

    void Release()
    {
        for (const auto& shader : clip_shaders | std::views::keys) shader->Release();
        clip_shaders.clear();
        flames.clear();
        carried.clear();
        active = false;
    }

    size_t GetTrackedCount()
    {
        return std::ranges::count_if(flames, IsSettled);
    }
} // namespace EnvironmentAndLighting::FlameLights
