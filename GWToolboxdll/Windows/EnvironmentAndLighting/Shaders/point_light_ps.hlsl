sampler2D SceneryShadow : register(s1);
sampler2D ActorShadow : register(s2);

#include "point_light.hlsli"
float4 Light : register(c7);
float4 Radiance : register(c8);
float4 ShadowSlot : register(c9);
float4 ShadowDepth : register(c10);
float4 ShadowCenter : register(c11);
float4 Shape : register(c12);

// A fire's flames are about this wide, which sets how fast its shadows soften away from what casts them.
static const float FlameWidth = 12;

float4 BlockerDistances(sampler2D map, float4 first, float4 second, float4 depth)
{
    float4 low = .5, high = ShadowSlot.z - .5;
    float4 a = (depth.zwzw + clamp(first, low, high)) * ShadowDepth.zwzw;
    float4 b = (depth.zwzw + clamp(second, low, high)) * ShadowDepth.zwzw;
    float4 blockers = float4(tex2Dlod(map, float4(a.xy, 0, 0)).r, tex2Dlod(map, float4(a.zw, 0, 0)).r,
                             tex2Dlod(map, float4(b.xy, 0, 0)).r, tex2Dlod(map, float4(b.zw, 0, 0)).r);
    if (ShadowSlot.w > .5) {
        blockers = min(blockers, float4(tex2Dlod(ActorShadow, float4(a.xy, 0, 0)).r, tex2Dlod(ActorShadow, float4(a.zw, 0, 0)).r,
                                        tex2Dlod(ActorShadow, float4(b.xy, 0, 0)).r, tex2Dlod(ActorShadow, float4(b.zw, 0, 0)).r));
    }
    return depth.y / (blockers - depth.x);
}

#include "soft_shadow.hlsli"

float ShadowVisibility(float3 position, float3 normal)
{
    float3 v = position - ShadowCenter.xyz;
    v += normal * (length(v) * 3 / ShadowSlot.z);
    float3 g = float3(v.x, v.y, -v.z);
    float3 a = abs(g);
    float z, face;
    float2 xy;
    if (a.z >= a.x && a.z >= a.y) {
        z = a.z;
        face = g.z > 0 ? 4 : 5;
        xy = float2(g.x, g.z > 0 ? -g.y : g.y);
    }
    else if (a.x >= a.y) {
        z = a.x;
        face = g.x > 0 ? 0 : 1;
        xy = float2(g.x > 0 ? g.y : -g.y, g.z);
    }
    else {
        z = a.y;
        face = g.y > 0 ? 2 : 3;
        xy = float2(g.y > 0 ? -g.x : g.x, g.z);
    }
    float2 tile = float2(ShadowCenter.w, ShadowSlot.y) + float2(face < 3 ? face : face - 3, face < 3 ? 0 : 1) * ShadowSlot.z;
    float2 local = (.5 + float2(.5, -.5) * xy / z) * ShadowSlot.z;
    float tolerance = 1.5 + z * .012;
    return 1 - SoftOcclusion(SceneryShadow, local, z, float4(ShadowDepth.xy, tile), 1, ShadowSlot.z / (2 * z), 0, FlameWidth, 1, tolerance).x;
}

Output main(float2 pixel : VPOS)
{
    Output output = (Output)0;
    Surface s = ReadSurface(pixel, Shape.z);
    float3 toLight = Light.xyz - s.position;
    float d2 = dot(toLight, toLight);
    [branch] if (OutOfReach(s, d2, Light.w)) return output;

    float3 normal = SmoothNormal(s);
    float3 direction = toLight * rsqrt(max(d2, .0001));
    float visible = Facing(normal, direction, Shape.x);
    float shadow = 1;
    [branch] if (ShadowSlot.x > .5 && visible > 0) {
        TurnDisk(pixel);
        shadow = ShadowVisibility(s.position, normal);
    }
    float within = Within(d2, Shape.w);
    visible = lerp(visible, 1, within);
    shadow = lerp(shadow, 1, within);
    float highlight = 0;
    [branch] if (Shape.y > 0) highlight = Highlight(s, normal, direction, Shape.y) * shadow;
    float falloff = Falloff(d2, Light.w);
    output.light = float4(Radiance.rgb * (Radiance.w * falloff * visible * shadow), Radiance.w * falloff * highlight * max(Radiance.r, max(Radiance.g, Radiance.b)));
    output.own = within;
    return output;
}
