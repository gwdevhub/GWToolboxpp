#include "stdafx.h"

#include <Windows/EnvironmentAndLighting/MapModels.h>
#include <Windows/EnvironmentAndLighting/EffectLights.h>
#include <Windows/EnvironmentAndLighting/TextureEmission.h>

namespace {
    using namespace EnvironmentAndLighting;

    constexpr float kMaxStrength = 1.5f;
    constexpr float kMinEmission = .01f;
    constexpr DWORD kForgetAfterMs = 3000;
    constexpr size_t kMaxParts = 256;

    struct Part {
        MapModels::EffectPart id;
        Rgb texture;
        float lit_strength = 0.f;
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
        float strength = 0.f;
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

    Rgb Tint(const Part& part, const uint32_t color)
    {
        const auto channel = [](const uint32_t value, const int shift) { return ((value >> shift) & 0xff) / 255.f; };
        const auto alpha = part.alpha_from_factor ? channel(color, 24) : 1.f;
        const Rgb tint = part.color_from_factor ? Rgb{channel(color, 16), channel(color, 8), channel(color, 0)} : Rgb{1.f, 1.f, 1.f};
        return Scale(tint, part.scale * alpha);
    }
} // namespace

namespace EnvironmentAndLighting::EffectLights {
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
        if (!MapModels::CurrentEffectPart(&id)) return;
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
        part.lit_strength = sample.lit_strength;
        parts.push_back(part);
    }

    void Collect(std::vector<Emitter>* out)
    {
        if (!active || parts.empty()) return;
        std::vector<Effect> effects;
        std::erase_if(parts, [&](const Part& part) {
            uint32_t color = 0;
            Vector3 center;
            float radius = 0.f;
            if (!MapModels::ReadEffectPart(part.id, &color, &center, &radius)) return true;
            const auto tint = Tint(part, color);
            const Rgb emitted = {part.texture.r * tint.r, part.texture.g * tint.g, part.texture.b * tint.b};
            const auto peak = Peak(emitted);
            const auto to_eye = center - eye;
            if (peak < kMinEmission || Dot(to_eye, to_eye) > settings.distance * settings.distance) return false;
            // The animated colour scales how strongly the texture shines; the texture's lit share sets how strong that is.
            const auto strength = part.lit_strength * Peak(tint);
            auto effect = std::ranges::find(effects, part.id.model, &Effect::model);
            if (effect == effects.end()) effect = effects.insert(effects.end(), {part.id.model});
            effect->weighted_center = effect->weighted_center + center * peak;
            effect->weight += peak;
            effect->radius = std::max(effect->radius, radius);
            effect->strength += strength;
            effect->emitted = {effect->emitted.r + emitted.r, effect->emitted.g + emitted.g, effect->emitted.b + emitted.b};
            return false;
        });
        for (const auto& effect : effects) {
            const auto hue = Scale(effect.emitted, 1.f / Peak(effect.emitted));
            const auto center = effect.weighted_center * (1.f / effect.weight);
            const auto to_eye = center - eye;
            const auto fade = DistanceFade(std::sqrt(Dot(to_eye, to_eye)), settings.distance);
            out->push_back({center, effect.radius, hue, std::min(effect.strength, kMaxStrength) * fade, false, false, false, 0.f, effect.model});
        }
    }

    void Release()
    {
        parts = {};
        active = false;
    }
} // namespace EnvironmentAndLighting::EffectLights
