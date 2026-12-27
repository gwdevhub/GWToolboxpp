#include "point_light.hlsli"
float4 Detail : register(c7);

// Small lights share one draw: each comes in on its own quad, carrying its position, colour and shape.
Output main(float2 pixel : VPOS, float4 light : TEXCOORD0, float4 radiance : TEXCOORD1, float4 shape : TEXCOORD2)
{
    Output output = (Output)0;
    Surface s = ReadSurface(pixel, Detail.y);
    float3 toLight = light.xyz - s.position;
    float d2 = dot(toLight, toLight);
    [branch] if (OutOfReach(s, d2, light.w)) return output;

    float3 normal = SmoothNormal(s);
    float3 direction = toLight * rsqrt(max(d2, .0001));
    float within = Within(d2, shape.y);
    float visible = lerp(Facing(normal, direction, shape.x), 1, within);
    float highlight = 0;
    [branch] if (Detail.x > 0) highlight = Highlight(s, normal, direction, Detail.x);
    float falloff = Falloff(d2, light.w);
    output.light = float4(radiance.rgb * (radiance.w * falloff * visible), radiance.w * falloff * highlight * max(radiance.r, max(radiance.g, radiance.b)));
    output.own = within;
    return output;
}
