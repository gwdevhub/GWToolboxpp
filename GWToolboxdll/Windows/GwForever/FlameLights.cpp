#include "stdafx.h"

#include <Windows/GwForever/D3DResources.h>
#include <Windows/GwForever/MapModels.h>

#include <Windows/GwForever/FlameLights.h>
#include <Windows/GwForever/TextureEmission.h>

namespace {
    using namespace GwForever;

    constexpr float kMergeDistance = 80.f;
    constexpr float kDrawDistance = 2400.f;
    constexpr uint32_t kSettleHits = 10;
    constexpr uint64_t kSettleMs = 1000;
    constexpr uint64_t kForgetMs = 30000;
    constexpr uint64_t kVanishMs = 4000;
    constexpr size_t kMaxTracked = 48;
    struct TrackedFlame {
        Vector3 position;
        Rgb color;
        uint64_t first_seen = 0;
        uint64_t last_seen = 0;
        uint32_t hits = 0;
        float phase = 0.f;
    };

    LightSettings settings;
    EnvironmentState environment;
    CameraBasis camera;
    bool active = false;
    uint64_t now = 0;
    std::vector<TrackedFlame> flames;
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

    bool WarmTextureColor(IDirect3DDevice9* device, const DrawSetup& state, Rgb* color)
    {
        TextureSample sample;
        if (!TextureEmission::MeasureBound(device, state.UsesTextureAlpha(), &sample) || sample.bright_weight <= .2f || !IsWarm(sample.bright.r, sample.bright.g, sample.bright.b)) return false;
        *color = Scale(sample.bright, 1.f / Peak(sample.bright));
        return true;
    }

    void Track(const Vector3& position, const Rgb& color)
    {
        for (auto& flame : flames) {
            const auto d = flame.position - position;
            if (Dot(d, d) > kMergeDistance * kMergeDistance) continue;
            flame.position = flame.position + (position - flame.position) * .1f;
            flame.color = Mix(flame.color, color, .1f);
            flame.last_seen = now;
            ++flame.hits;
            return;
        }
        if (flames.size() >= kMaxTracked) return;
        const auto phase = std::fmod(std::abs(position.x * .0137f + position.y * .0071f), 6.2831853f);
        flames.push_back({position, color, now, now, 1, phase});
    }

    bool IsSettled(const TrackedFlame& flame) { return flame.hits >= kSettleHits && flame.last_seen - flame.first_seen >= kSettleMs; }

    bool IsInView(const Vector3& position)
    {
        const auto relative = ZUp(position - camera.eye);
        const auto w = Dot(relative, camera.ahead);
        return w > 1.f && w < kDrawDistance && std::abs(Dot(relative, camera.right) * camera.scale_x) < w && std::abs(Dot(relative, camera.up) * camera.scale_y) < w;
    }

    bool IsGone(const TrackedFlame& flame)
    {
        const auto unseen = now - flame.last_seen;
        if (!IsSettled(flame)) return unseen > kSettleMs * 2;
        return unseen > kForgetMs || (unseen > kVanishMs && IsInView(flame.position));
    }
} // namespace

namespace GwForever::FlameLights {
    void BeginFrame(const LightSettings& next, const EnvironmentState& next_environment, const CameraBasis* next_camera)
    {
        settings = next;
        environment = next_environment;
        active = settings.enabled && settings.intensity > 0.f && environment.active && next_camera;
        if (map_id != environment.map_id) {
            map_id = environment.map_id;
            flames.clear();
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
        if (!active || batch.primitives < 2 || !IsAdditiveParticle(state)) return;
        if (!CoversScreen(device, width, height)) return;
        Vector3 position;
        Rgb color;
        if (!HasClipTransform(device) || !WarmTextureColor(device, state, &color) || !MapModels::CurrentFlamePosition(&position)) return;
        const auto to_eye = position - camera.eye;
        if (Dot(to_eye, to_eye) > kDrawDistance * kDrawDistance) return;
        Track(position, color);
    }

    void Collect(std::vector<PointLight>* out)
    {
        if (!active) return;
        const auto seconds = static_cast<double>(now) * .001;
        const auto boost = Lights::SceneBoost(environment);
        for (const auto& flame : flames) {
            const auto d = flame.position - camera.eye;
            const auto distance = std::sqrt(Dot(d, d));
            if (!IsSettled(flame) || distance >= kDrawDistance) continue;
            const auto flicker = settings.flicker ? 1.f + .045f * static_cast<float>(std::sin(9.7 * seconds + flame.phase)) + .025f * static_cast<float>(std::sin(17.3 * seconds + 1.7 * flame.phase)) : 1.f;
            const auto fade = 1.f - Saturate((distance - kDrawDistance * .8f) / (kDrawDistance * .2f));
            out->push_back({flame.position, settings.radius, flame.color, settings.intensity * flicker * fade * boost, .4f, true});
        }
    }

    void Release()
    {
        for (const auto& shader : clip_shaders | std::views::keys) shader->Release();
        clip_shaders.clear();
        flames.clear();
        active = false;
    }

    size_t GetTrackedCount()
    {
        return std::ranges::count_if(flames, IsSettled);
    }
} // namespace GwForever::FlameLights
