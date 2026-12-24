sampler2D Depth : register(s0);
sampler2D SceneryShadow : register(s1);
sampler2D ActorShadow : register(s2);
sampler2D Gloss : register(s3);

#include "view.hlsli"
float4 DepthRange : register(c6);
float4 Light : register(c7);
float4 Radiance : register(c8);
float4 ShadowSlot : register(c9);
float4 ShadowDepth : register(c10);
float4 ShadowCenter : register(c11);
float4 Shape : register(c12);

// A fire's flames are about this wide, which sets how fast its shadows soften away from what casts them.
static const float FlameWidth = 12;

float BlockerDistance(sampler2D map, float2 coord, float4 depth)
{
    float2 uv = (depth.zw + clamp(coord, .5, ShadowSlot.z - .5)) * ShadowDepth.zw;
    float blocker = tex2Dlod(map, float4(uv, 0, 0)).r;
    if (ShadowSlot.w > .5) blocker = min(blocker, tex2Dlod(ActorShadow, float4(uv, 0, 0)).r);
    return depth.y / (blocker - depth.x);
}

#include "soft_shadow.hlsli"

float ShadowVisibility(float3 position, float3 normal, float2x2 spin)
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
    return 1 - SoftOcclusion(SceneryShadow, local, z, float4(ShadowDepth.xy, tile), 1, ShadowSlot.z / (2 * z), 0, FlameWidth, 1, spin, tolerance).x;
}

static const float NormalReach = 8;

float3 PositionAt(float2 uv)
{
    return ViewRay(uv) * ViewDistance(tex2Dlod(Depth, float4(uv, 0, 0)).r, DepthRange);
}

float3 WideNormal(float2 uv, float3 position, float3 flat, float pixelSpan)
{
    float2 offset = NormalReach * Screen.xy;
    float3 east = PositionAt(uv + float2(offset.x, 0)) - position, west = position - PositionAt(uv - float2(offset.x, 0));
    float3 south = PositionAt(uv + float2(0, offset.y)) - position, north = position - PositionAt(uv - float2(0, offset.y));
    // Across a silhouette the far side is another surface, so take the nearer neighbour on each axis.
    float3 across = dot(east, east) < dot(west, west) ? east : west;
    float3 down = dot(south, south) < dot(north, north) ? south : north;
    float reach = NormalReach * pixelSpan * 3;
    float3 wide = cross(across, down);
    return length(across) < reach && length(down) < reach && dot(wide, wide) > 1e-12 ? wide : flat;
}

struct Output {
    float4 light : COLOR0;
    float4 own : COLOR1;
};

Output main(float2 pixel : VPOS)
{
    Output output = (Output)0;
    float2 uv = (pixel * Shape.z + .5) * Screen.xy;
    float3 view = ViewRay(uv);
    float depth = tex2Dlod(Depth, float4(uv, 0, 0)).r;
    float3 position = view * ViewDistance(depth, DepthRange);
    float3 normal = FaceNormal(position);
    float pixelSpan = max(length(ddx(position)), length(ddy(position)));

    float3 toLight = Light.xyz - position;
    float d2 = dot(toLight, toLight);
    float r2 = Light.w * Light.w;
    [branch] if (depth >= SkyDepth || d2 >= r2 || dot(normal, normal) < 1e-12) return output;

    normal = normalize(WideNormal(uv, position, normal, pixelSpan));
    normal *= dot(normal, view) > 0 ? -1 : 1;
    float3 direction = toLight * rsqrt(max(d2, .0001));
    float cosine = lerp(dot(normal, direction), direction.z, smoothstep(.12, .5, normal.z));
    float edge = 1 - d2 / r2;
    float falloff = edge * edge / (1 + 16 * d2 / r2);
    // Wrapping the light past the terminator keeps neighbouring flat-shaded triangles from stepping.
    float visible = saturate((cosine + Shape.x) / (1 + Shape.x));
    float shadow = 1;
    [branch] if (ShadowSlot.x > .5 && visible > 0) shadow = ShadowVisibility(position, normal, PixelSpin(pixel));
    // The mesh a light sits in, such as a fire's logs or a glowing marker, is lit by it whichever way it faces.
    float within = 1 - smoothstep(Shape.w * .5, Shape.w, sqrt(d2));
    visible = lerp(visible, 1, within);
    shadow = lerp(shadow, 1, within);
    float highlight = 0;
    [branch] if (Shape.y > 0) {
        float gloss = tex2Dlod(Gloss, float4(uv, 0, 0)).r;
        float3 halfway = normalize(direction - normalize(view));
        highlight = gloss * pow(saturate(dot(normal, halfway)), 20) * saturate(dot(normal, direction) * 4) * shadow * Shape.y * 6;
    }
    output.light = float4(Radiance.rgb * (Radiance.w * falloff * visible * shadow), Radiance.w * falloff * highlight * max(Radiance.r, max(Radiance.g, Radiance.b)));
    output.own = within;
    return output;
}
