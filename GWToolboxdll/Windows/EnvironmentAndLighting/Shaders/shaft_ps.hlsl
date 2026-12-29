sampler2D Depth : register(s0);

#include "view.hlsli"
float4 Light : register(c4);
float4 Shaft : register(c11);

// Each half-resolution pixel marches for the 2x2 block it covers; the finish blends four of them, which also hides the march's dither.
float4 main(float2 pixel : VPOS) : COLOR0
{
    float2 uv = (pixel * 2 + 1) * Screen.xy;
    [branch] if (dot(normalize(ViewRay(uv)), Light.xyz) < ShaftReach) return 0;
    // Evenly spaced steps each see a copy of the skyline; starting every pixel at its own offset blends the copies into rays.
    float offset = frac(52.9829189 * frac(dot(pixel, float2(.06711056, .00583715))));
    float freePath = 0;
    [unroll] for (int i = 0; i < 16; ++i)
    {
        float t = (i + offset) / 16;
        freePath += step(SkyDepth, tex2Dlod(Depth, float4(lerp(Shaft.xy, uv, t * (.44 + .56 * t)), 0, 0)).r) * (1.5 - t);
    }
    return freePath / 16;
}
