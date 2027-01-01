#include "stdafx.h"

#include <cmath>

#include <GWCA/Utilities/Scanner.h>
#include <Utils/ItemDye.h>

namespace {
    // The game's own dye colour routine: cdecl(packed dye nibbles, tint, float out[5]), writing the five draw parameters
    // [offset, scale, hue angle, saturation, value]. Found from its assertion "packed != ITEM_COLOR_IDENTITY".
    using DyeColourFn = void(__cdecl*)(uint32_t nibbles, int32_t tint, float* out);

    DyeColourFn GameDyeColour()
    {
        static const DyeColourFn game_dye_colour_func = reinterpret_cast<DyeColourFn>(GW::Scanner::ToFunctionStart(
            GW::Scanner::FindAssertion("ConstItemColor.cpp", "packed != ITEM_COLOR_IDENTITY", 0, 0)));
        SCAN_ASSERT(game_dye_colour_func);
        return game_dye_colour_func;
    }

    // GW's draw parameters for the applied dye slots. nibbles packs the four dye slots, dye 1 lowest, as the game expects.
    bool DrawParams(uint32_t nibbles, uint8_t tint, float out[5])
    {
        const auto fn = GameDyeColour();
        if (!fn || !nibbles)
            return false;
        fn(nibbles, static_cast<int32_t>(tint), out);
        return true;
    }

    using Affine = ItemDye::Transform;

    void MulAffine(const Affine& x, const Affine& y, Affine& z)
    {
        for (int i = 0; i < 3; ++i) {
            for (int j = 0; j < 3; ++j)
                z[i][j] = x[i][0] * y[0][j] + x[i][1] * y[1][j] + x[i][2] * y[2][j];
            z[i][3] = x[i][0] * y[0][3] + x[i][1] * y[1][3] + x[i][2] * y[2][3] + x[i][3];
        }
    }

    // GW's colour transform for a dyed icon: brightness/contrast (offset, scale), then a hue rotation with saturation and
    // value applied in the basis of (1/sqrt2, 1/sqrt6, 1/sqrt3) that GW uses. Matrix is I * H * F * BC, as in GW's draw code.
    void TransformFromParams(const float p[5], Affine& m)
    {
        const float s = p[1];
        const float t = (2.0f * p[0] + 1.0f - s) * 0.5f; // GW stores this translation in 0..255 units: x128 of the same expression
        const Affine bc = {{{s, 0, 0, t}, {0, s, 0, t}, {0, 0, s, t}}};
        const Affine fwd = {{{0.70710677f, 0, -0.70710677f, 0}, {-0.40824829f, 0.81649658f, -0.40824829f, 0}, {0.57735027f, 0.57735027f, 0.57735027f, 0}}};
        const Affine inv = {{{0.70710677f, -0.40824829f, 0.57735027f, 0}, {0, 0.81649658f, 0.57735027f, 0}, {-0.70710677f, -0.40824829f, 0.57735027f, 0}}};
        const float c = std::cos(p[2]) * p[3];
        const float sn = -std::sin(p[2]) * p[3]; // GW's basis rotates the opposite way to the hue angle; negated to match the in-game purple
        const Affine hue = {{{c, sn, 0, 0}, {-sn, c, 0, 0}, {0, 0, p[4], 0}}};
        Affine a, b;
        MulAffine(fwd, bc, a);
        MulAffine(hue, a, b);
        MulAffine(inv, b, m);
    }
}

namespace ItemDye {
    void Initialize()
    {
        GameDyeColour();
    }

    GW::DyeInfo FromPacked(uint32_t dyes, uint8_t tint)
    {
        GW::DyeInfo dye{};
        dye.dye_tint = tint;
        dye.dye1 = static_cast<GW::DyeColor>(dyes & 0xF);
        dye.dye2 = static_cast<GW::DyeColor>((dyes >> 8) & 0xF);
        dye.dye3 = static_cast<GW::DyeColor>((dyes >> 16) & 0xF);
        dye.dye4 = static_cast<GW::DyeColor>((dyes >> 24) & 0xF);
        return dye;
    }

    bool ComputeTransform(const GW::DyeInfo& dye, Transform& out)
    {
        const uint32_t nibbles = static_cast<uint32_t>(dye.dye1)
            | (static_cast<uint32_t>(dye.dye2) << 4)
            | (static_cast<uint32_t>(dye.dye3) << 8)
            | (static_cast<uint32_t>(dye.dye4) << 12);
        float params[5];
        if (!DrawParams(nibbles, dye.dye_tint, params))
            return false;
        TransformFromParams(params, out);
        return true;
    }
}
