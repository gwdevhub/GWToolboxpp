#pragma once

namespace EnvironmentAndLighting {
    struct Rgb {
        float r = 0.f, g = 0.f, b = 0.f;
    };

    struct Float4 {
        float x = 0.f, y = 0.f, z = 0.f, w = 0.f;
    };

    inline float Saturate(const float value) { return std::clamp(value, 0.f, 1.f); }

    inline float Smoothstep(const float low, const float high, const float value)
    {
        const auto t = Saturate((value - low) / (high - low));
        return t * t * (3.f - 2.f * t);
    }

    inline Rgb Mix(const Rgb& a, const Rgb& b, const float t) { return {std::lerp(a.r, b.r, t), std::lerp(a.g, b.g, t), std::lerp(a.b, b.b, t)}; }
    inline Rgb Scale(const Rgb& color, const float scale) { return {color.r * scale, color.g * scale, color.b * scale}; }
    inline float Peak(const Rgb& color) { return std::max({color.r, color.g, color.b}); }
    inline Float4 Pack(const Rgb& color, const float w) { return {color.r, color.g, color.b, w}; }
} // namespace EnvironmentAndLighting
