#pragma once

#include <Windows/GwForever/Maths.h>

namespace GwForever {
    struct TextureSample {
        Rgb mean;
        Rgb bright;
        float bright_weight = 0.f;
        float lit_strength = 0.f;
        // The share of the texture at least half as bright as its brightest part: a glow sprite's core, without its faint halo.
        float core_share = 0.f;
    };

    namespace TextureEmission {
        void BeginFrame();
        // Many models keep a gloss mask in texture alpha, so alpha only counts when the draw blends or tests with it.
        [[nodiscard]] bool Measure(IDirect3DBaseTexture9* texture, bool uses_alpha, TextureSample* out);
        [[nodiscard]] bool MeasureBound(IDirect3DDevice9* device, bool uses_alpha, TextureSample* out);
    } // namespace TextureEmission
} // namespace GwForever
