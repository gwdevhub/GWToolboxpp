#include "stdafx.h"

#include <Windows/GwForever/MapModels.h>

#include <Windows/GwForever/FlameLights.h>

namespace {
    using namespace GwForever;

    constexpr GUID kWarmthKey = {0x3c1f5a72, 0x9d4e, 0x4b61, {0x8a, 0x27, 0x51, 0xe3, 0x0c, 0x94, 0x6d, 0xb8}};
    constexpr UINT kTexturesPerFrame = 2;
    constexpr float kMergeDistance = 80.f;
    constexpr float kDrawDistance = 2400.f;
    constexpr uint32_t kSettleHits = 10;
    constexpr uint64_t kSettleMs = 1000;
    constexpr uint64_t kForgetMs = 30000;
    constexpr uint64_t kVanishMs = 4000;
    constexpr size_t kMaxTracked = 48;
    constexpr Rgb kFlameColor = {1.f, .49f, .14f};

    enum class Warmth : uint8_t { Unknown, Warm, Cold };

    struct TrackedFlame {
        Vector3 position;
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
    UINT textures_read = 0;
    std::vector<TrackedFlame> flames;
    std::unordered_map<IDirect3DVertexShader9*, bool> clip_shaders;
    GW::Constants::MapID map_id = static_cast<GW::Constants::MapID>(0);

    float Saturate(const float value) { return std::clamp(value, 0.f, 1.f); }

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

    Warmth MeasureWarmth(IDirect3DTexture9* texture)
    {
        TextureSample sample;
        if (!FlameLights::SampleTexture(texture, &sample)) return Warmth::Cold;
        return sample.bright_weight > .2f && IsWarm(sample.bright.r, sample.bright.g, sample.bright.b) ? Warmth::Warm : Warmth::Cold;
    }

    bool HasWarmTexture(IDirect3DDevice9* device)
    {
        IDirect3DBaseTexture9* base = nullptr;
        device->GetTexture(0, &base);
        if (!base) return false;
        auto warmth = Warmth::Unknown;
        if (base->GetType() == D3DRTYPE_TEXTURE) {
            DWORD size = sizeof(warmth);
            if (FAILED(base->GetPrivateData(kWarmthKey, &warmth, &size)) && textures_read < kTexturesPerFrame) {
                ++textures_read;
                warmth = MeasureWarmth(static_cast<IDirect3DTexture9*>(base));
                base->SetPrivateData(kWarmthKey, &warmth, sizeof(warmth), 0);
            }
        }
        base->Release();
        return warmth == Warmth::Warm;
    }

    void Track(const Vector3& position)
    {
        for (auto& flame : flames) {
            const auto d = flame.position - position;
            if (Dot(d, d) > kMergeDistance * kMergeDistance) continue;
            flame.position = flame.position + (position - flame.position) * .1f;
            flame.last_seen = now;
            ++flame.hits;
            return;
        }
        if (flames.size() >= kMaxTracked) return;
        const auto phase = std::fmod(std::abs(position.x * .0137f + position.y * .0071f), 6.2831853f);
        flames.push_back({position, now, now, 1, phase});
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
    bool SampleTexture(IDirect3DTexture9* texture, TextureSample* out)
    {
        D3DSURFACE_DESC desc{};
        if (FAILED(texture->GetLevelDesc(0, &desc)) || desc.Pool == D3DPOOL_DEFAULT || desc.Width < 4 || desc.Height < 4 || desc.Width > 1024 || desc.Height > 1024) return false;
        const auto is_dxt1 = desc.Format == D3DFMT_DXT1;
        const auto is_block = is_dxt1 || desc.Format == D3DFMT_DXT3 || desc.Format == D3DFMT_DXT5;
        const auto is_argb = desc.Format == D3DFMT_A8R8G8B8 || desc.Format == D3DFMT_X8R8G8B8;
        if (!is_block && !is_argb) return false;
        D3DLOCKED_RECT lock{};
        if (FAILED(texture->LockRect(0, &lock, nullptr, D3DLOCK_READONLY | D3DLOCK_NOSYSLOCK))) return false;
        const auto columns = is_block ? desc.Width / 4 : desc.Width;
        const auto rows = is_block ? desc.Height / 4 : desc.Height;
        const auto bytes = static_cast<const uint8_t*>(lock.pBits);
        float sum[3] = {}, total[3] = {}, weight = 0.f;
        for (UINT y = 0; y < 8; ++y) {
            for (UINT x = 0; x < 8; ++x) {
                const auto column = (2 * x + 1) * columns / 16, row = (2 * y + 1) * rows / 16;
                float rgb[3], alpha = 1.f;
                if (is_block) {
                    const auto block = bytes + row * lock.Pitch + column * (is_dxt1 ? 8 : 16);
                    const auto colors = block + (is_dxt1 ? 0 : 8);
                    uint16_t ends[2];
                    memcpy(ends, colors, sizeof(ends));
                    for (auto c = 0; c < 3; ++c) rgb[c] = 0.f;
                    for (const auto e : ends) {
                        rgb[0] += ((e >> 11) & 31) / 62.f;
                        rgb[1] += ((e >> 5) & 63) / 126.f;
                        rgb[2] += (e & 31) / 62.f;
                    }
                    if (desc.Format == D3DFMT_DXT5) alpha = (block[0] + block[1]) / 510.f;
                    if (desc.Format == D3DFMT_DXT3) {
                        auto total = 0;
                        for (auto i = 0; i < 8; ++i) total += (block[i] & 15) + (block[i] >> 4);
                        alpha = total / 240.f;
                    }
                }
                else {
                    const auto texel = bytes + row * lock.Pitch + column * 4;
                    rgb[0] = texel[2] / 255.f;
                    rgb[1] = texel[1] / 255.f;
                    rgb[2] = texel[0] / 255.f;
                    if (desc.Format == D3DFMT_A8R8G8B8) alpha = texel[3] / 255.f;
                }
                for (auto c = 0; c < 3; ++c) total[c] += rgb[c] * alpha;
                const auto w = alpha * std::max({rgb[0], rgb[1], rgb[2]});
                if (w <= .03f) continue;
                for (auto c = 0; c < 3; ++c) sum[c] += rgb[c] * w;
                weight += w;
            }
        }
        texture->UnlockRect(0);
        constexpr auto kSamples = 64.f;
        out->mean = {total[0] / kSamples, total[1] / kSamples, total[2] / kSamples};
        out->bright_weight = weight;
        out->bright = weight > 0.f ? Rgb{sum[0] / weight, sum[1] / weight, sum[2] / weight} : Rgb{};
        return true;
    }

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
        textures_read = 0;
        std::erase_if(flames, IsGone);
    }

    bool IsAdditiveParticle(IDirect3DDevice9* device)
    {
        DWORD writes_depth = TRUE, blends = FALSE, op = 0, source = 0, destination = 0, bias = 0;
        device->GetRenderState(D3DRS_ZWRITEENABLE, &writes_depth);
        device->GetRenderState(D3DRS_ALPHABLENDENABLE, &blends);
        if (writes_depth || !blends) return false;
        device->GetRenderState(D3DRS_BLENDOP, &op);
        device->GetRenderState(D3DRS_SRCBLEND, &source);
        device->GetRenderState(D3DRS_DESTBLEND, &destination);
        device->GetRenderState(D3DRS_DEPTHBIAS, &bias);
        return op == D3DBLENDOP_ADD && bias == 0 && (source == D3DBLEND_ONE || source == D3DBLEND_SRCALPHA) && (destination == D3DBLEND_ONE || destination == D3DBLEND_INVSRCCOLOR);
    }

    void Observe(IDirect3DDevice9* device, const DrawBatch& batch, const UINT width, const UINT height)
    {
        if (!active || batch.primitives < 2 || !IsAdditiveParticle(device)) return;
        D3DVIEWPORT9 viewport{};
        device->GetViewport(&viewport);
        if (viewport.X || viewport.Y || viewport.Width != width || viewport.Height != height) return;
        Vector3 position;
        if (!HasClipTransform(device) || !HasWarmTexture(device) || !MapModels::CurrentFlamePosition(&position)) return;
        const auto to_eye = position - camera.eye;
        if (Dot(to_eye, to_eye) > kDrawDistance * kDrawDistance) return;
        Track(position);
    }

    size_t Collect(std::array<PointLight, kMaxPointLights>& out)
    {
        if (!active) return 0;
        std::array<std::pair<float, const TrackedFlame*>, kMaxTracked> nearest;
        size_t count = 0;
        for (const auto& flame : flames) {
            if (!IsSettled(flame)) continue;
            const auto d = flame.position - camera.eye;
            const auto distance = std::sqrt(Dot(d, d));
            if (distance < kDrawDistance) nearest[count++] = {distance, &flame};
        }
        const auto used = std::min({count, out.size(), static_cast<size_t>(std::max(settings.max_lights, 0))});
        std::partial_sort(nearest.begin(), nearest.begin() + used, nearest.begin() + count);

        const auto seconds = static_cast<double>(now) * .001;
        const auto warmth = Saturate(environment.dawn + environment.dusk);
        const auto scene_scale = 1.f + .7f * environment.night + .22f * warmth + .08f * environment.cloud_cover;
        for (size_t i = 0; i < used; ++i) {
            const auto [distance, flame] = nearest[i];
            const auto flicker = settings.flicker ? 1.f + .045f * static_cast<float>(std::sin(9.7 * seconds + flame->phase)) + .025f * static_cast<float>(std::sin(17.3 * seconds + 1.7 * flame->phase)) : 1.f;
            const auto fade = 1.f - Saturate((distance - kDrawDistance * .8f) / (kDrawDistance * .2f));
            out[i] = {flame->position, settings.radius, kFlameColor, settings.intensity * flicker * fade * scene_scale};
        }
        return used;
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
