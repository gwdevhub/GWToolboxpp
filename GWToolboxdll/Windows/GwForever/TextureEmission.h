#pragma once

#include <Windows/GwForever/Maths.h>

namespace GwForever {
    struct TextureSample {
        Rgb mean;
        Rgb bright;
        float bright_weight = 0.f;
        float lit_strength = 0.f;
    };

    namespace TextureEmission {
        void BeginFrame();
        [[nodiscard]] bool Measure(IDirect3DBaseTexture9* texture, TextureSample* out);
        [[nodiscard]] bool MeasureBound(IDirect3DDevice9* device, TextureSample* out);
    } // namespace TextureEmission
} // namespace GwForever
