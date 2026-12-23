#include "stdafx.h"

#include <Windows/GwForever/MapModels.h>
#include <Windows/GwForever/EffectLights.h>
#include <Windows/GwForever/TextureEmission.h>

namespace {
    using namespace GwForever;

    constexpr float kReach = 2400.f;
    constexpr float kMinRadius = 220.f;
    constexpr float kMaxRadius = 450.f;
    constexpr float kRadiusPerBound = 1.5f;
    constexpr float kGain = 1.6f;
    constexpr float kMaxStrength = .8f;
    constexpr float kMinEmission = .01f;
    constexpr DWORD kForgetAfterMs = 3000;
    constexpr size_t kMaxParts = 256;

    struct Part {
        MapModels::EffectPart id;
        Rgb texture;
        float scale = 1.f;
        bool color_from_factor = false;
        bool alpha_from_factor = false;
        DWORD drawn_at = 0;
    };

    struct Effect {
        uint32_t model = 0;
        Vector3 weighted_center;
        float weight = 0.f;
        float radius = 0.f;
        Rgb emitted;
    };

    LightSettings settings;
    EnvironmentState environment;
    Vector3 eye;
    bool active = false;
    std::vector<Part> parts;

    bool UsesFactor(const DWORD first, const DWORD second) { return (first & D3DTA_SELECTMASK) == D3DTA_TFACTOR || (second & D3DTA_SELECTMASK) == D3DTA_TFACTOR; }

    // The part's colour, keyframed by the game in its GrModel, reaches the screen as the first stage's texture factor.
    bool ReadStage(IDirect3DDevice9* device, const DWORD source, Part* part)
    {
        DWORD op = D3DTOP_DISABLE, first = 0, second = 0, alpha_first = 0, alpha_second = 0;
        device->GetTextureStageState(0, D3DTSS_COLOROP, &op);
        device->GetTextureStageState(0, D3DTSS_COLORARG1, &first);
        device->GetTextureStageState(0, D3DTSS_COLORARG2, &second);
        device->GetTextureStageState(0, D3DTSS_ALPHAARG1, &alpha_first);
        device->GetTextureStageState(0, D3DTSS_ALPHAARG2, &alpha_second);
        part->color_from_factor = UsesFactor(first, second);
        part->alpha_from_factor = source == D3DBLEND_SRCALPHA && UsesFactor(alpha_first, alpha_second);
        switch (op) {
            case D3DTOP_SELECTARG1:
            case D3DTOP_MODULATE:
                part->scale = 1.f;
                return true;
            case D3DTOP_MODULATE2X:
                part->scale = 2.f;
                return true;
            default:
                return false;
        }
    }

    Rgb Emitted(const Part& part, const uint32_t color)
    {
        const auto channel = [](const uint32_t value, const int shift) { return ((value >> shift) & 0xff) / 255.f; };
        const auto alpha = part.alpha_from_factor ? channel(color, 24) : 1.f;
        const Rgb tint = part.color_from_factor ? Rgb{channel(color, 16), channel(color, 8), channel(color, 0)} : Rgb{1.f, 1.f, 1.f};
        const auto scale = part.scale * alpha;
        return {part.texture.r * tint.r * scale, part.texture.g * tint.g * scale, part.texture.b * tint.b * scale};
    }
} // namespace

namespace GwForever::EffectLights {
    void BeginFrame(const LightSettings& next, const EnvironmentState& next_environment, const CameraBasis* camera)
    {
        settings = next;
        environment = next_environment;
        active = settings.enabled && settings.effects && environment.active && camera;
        if (!active) {
            parts.clear();
            return;
        }
        eye = camera->eye;
        const auto now = GetTickCount();
        std::erase_if(parts, [now](const Part& part) { return now - part.drawn_at > kForgetAfterMs; });
    }

    void Observe(IDirect3DDevice9* device, const DrawSetup& state)
    {
        if (!active || !state.Additive()) return;
        MapModels::EffectPart id;
        if (!MapModels::CurrentEffectPart(device, &id)) return;
        const auto now = GetTickCount();
        const auto known = std::ranges::find_if(parts, [&](const Part& part) { return part.id.model == id.model && part.id.submodel == id.submodel && part.id.geoset == id.geoset; });
        if (known != parts.end()) {
            known->drawn_at = now;
            return;
        }
        Part part = {id};
        TextureSample sample;
        part.drawn_at = now;
        if (parts.size() >= kMaxParts || !ReadStage(device, state.source, &part) || !TextureEmission::MeasureBound(device, state.UsesTextureAlpha(), &sample)) return;
        part.texture = sample.mean;
        parts.push_back(part);
    }

    void Collect(std::vector<PointLight>* out)
    {
        if (!active || parts.empty()) return;
        std::vector<Effect> effects;
        std::erase_if(parts, [&](const Part& part) {
            uint32_t color = 0;
            Vector3 center;
            float radius = 0.f;
            if (!MapModels::ReadEffectPart(part.id, &color, &center, &radius)) return true;
            const auto emitted = Emitted(part, color);
            const auto peak = Peak(emitted);
            const auto to_eye = center - eye;
            if (peak < kMinEmission || Dot(to_eye, to_eye) > kReach * kReach) return false;
            auto effect = std::ranges::find(effects, part.id.model, &Effect::model);
            if (effect == effects.end()) effect = effects.insert(effects.end(), {part.id.model});
            effect->weighted_center = effect->weighted_center + center * peak;
            effect->weight += peak;
            effect->radius = std::max(effect->radius, radius);
            effect->emitted = {effect->emitted.r + emitted.r, effect->emitted.g + emitted.g, effect->emitted.b + emitted.b};
            return false;
        });
        const auto boost = Lights::SceneBoost(environment);
        for (const auto& effect : effects) {
            const auto peak = Peak(effect.emitted);
            const auto radius = std::clamp(effect.radius * kRadiusPerBound, kMinRadius, kMaxRadius);
            out->push_back({effect.weighted_center * (1.f / effect.weight), radius, Scale(effect.emitted, 1.f / peak), settings.intensity * kGain * std::min(peak, kMaxStrength) * boost});
        }
    }
} // namespace GwForever::EffectLights
