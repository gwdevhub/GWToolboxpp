sampler2D Depth : register(s0);
sampler2D WorldShadow : register(s1);
sampler2D CharacterShadow : register(s2);
sampler2D TerrainField : register(s3);
sampler2D WaterDepth : register(s4);
sampler2D SwayShadow : register(s5);
sampler2D Coarse : register(s6);
sampler2D FarShadow : register(s7);

#include "view.hlsli"
float4 DepthRange : register(c4);
float4 World[3] : register(c5);
float4 Character[3] : register(c8);
float4 Texel : register(c11);
float4 Sun : register(c12);
float4 Shade : register(c13);
float4 FieldPlace : register(c14);
float4 FieldSize : register(c15);
float4 Eye : register(c16);
float4 Sway[3] : register(c18);
float4 SwayTexel : register(c21);
float4 CoarseTexel : register(c22);
float4 Far[3] : register(c23);
float4 FarTexel : register(c26);

// How far the surface at a screen position is from the eye, or -1 for the sky.
float DistanceAt(float2 uv)
{
    float depth = tex2Dlod(Depth, float4(uv, 0, 0)).r;
    return depth >= SkyDepth ? -1 : length(ViewRay(uv) * ViewDistance(depth, DepthRange));
}

float BlockerDistance(sampler2D map, float2 coord, float4 depth)
{
    return tex2Dlod(map, float4(coord, 0, 0)).r / depth.x;
}

#include "soft_shadow.hlsli"

float3 ToLight(float4 rows[3], float3 position)
{
    float4 p = float4(position, 1);
    return float3(dot(rows[0], p), dot(rows[1], p), dot(rows[2], p));
}

float2 Occlusion(sampler2D map, float3 light, float texel, float uv_per_unit, float2x2 spin, float bias, float depth_per_unit)
{
    float edge = max(abs(light.x), abs(light.y));
    [branch] if (edge >= .98) return 0;
    float2 uv = light.xy * float2(.5, -.5) + .5;
    float2 shadow = SoftOcclusion(map, uv, light.z / depth_per_unit, float4(depth_per_unit, 0, 0, 0), texel, uv_per_unit, Sun.w, Shade.w, 0, spin, bias / depth_per_unit);
    return float2(shadow.x * (1 - smoothstep(.82, .98, edge)), shadow.y);
}

float4 FieldTexel(float2 cell)
{
    return tex2Dlod(TerrainField, float4((cell + .5) * FieldSize.zw, 0, 0));
}

float4 Ground(float2 world)
{
    float2 grid = float2(world.x - FieldPlace.x, FieldPlace.y - world.y) * FieldPlace.zw;
    float2 cell = floor(grid);
    float2 f = grid - cell;
    float4 a = FieldTexel(cell), b = FieldTexel(cell + float2(1, 0));
    float4 c = FieldTexel(cell + float2(0, 1)), d = FieldTexel(cell + 1);
    float known = min(min(a.z, b.z), min(c.z, d.z));
    float4 ground = lerp(lerp(a, b, f.x), lerp(c, d, f.x), f.y);
    return known > 0 ? ground : 0;
}

float2 ShadowAt(float3 position, float3 normal, float2x2 spin, bool flat_water)
{
    float terminator = 0;
    [branch] if (Eye.w > .5 && !flat_water) {
        float3 world = position + Eye.xyz;
        float4 ground = Ground(world.xy);
        [branch] if (ground.z > 0 && abs(world.z - ground.w) < 24) {
            normal = normalize(ground.xyz);
            terminator = 1 - smoothstep(-.03, .12, dot(normal, Sun.xyz));
        }
    }

    float facing = dot(normal, Sun.xyz);
    float grazing = 1 + 2 * (1 - saturate(abs(facing)));
    float3 world = ToLight(World, position + normal * (Texel.z * 1.5 * grazing));
    float2 shadow = Occlusion(WorldShadow, world, Texel.x, Texel.x / Texel.z, spin, Shade.z * Texel.z * grazing, Shade.z);
    // Past the near map's edge, the far map of props and terrain takes over.
    float handoff = smoothstep(.82, .98, max(abs(world.x), abs(world.y)));
    [branch] if (FarTexel.z > 0 && handoff > 0) {
        float3 distant = ToLight(Far, position + normal * (FarTexel.y * 1.5 * grazing));
        float2 far_shadow = Occlusion(FarShadow, distant, FarTexel.x, FarTexel.x / FarTexel.y, spin, FarTexel.w * FarTexel.y * grazing, FarTexel.w);
        shadow = float2(shadow.x + far_shadow.x * handoff, max(shadow.y, far_shadow.y));
    }

    [branch] if (Shade.y > 0 && shadow.x < 1) {
        float3 actor = ToLight(Character, position + normal * (Texel.w * 1.5 * grazing));
        shadow = max(shadow, Occlusion(CharacterShadow, actor, Texel.y, Texel.y / Texel.w, spin, Shade.z * Texel.w * grazing, Shade.z));
    }
    [branch] if (SwayTexel.z > 0 && shadow.x < 1) {
        float3 swaying = ToLight(Sway, position + normal * (SwayTexel.y * 1.5 * grazing));
        shadow = max(shadow, Occlusion(SwayShadow, swaying, SwayTexel.x, SwayTexel.x / SwayTexel.y, spin, Shade.z * SwayTexel.y * grazing, Shade.z));
    }
    return float2(max(shadow.x, terminator), shadow.y);
}

// The half-resolution pass keeps the signed value in its own target; the full pass packs it into the scene copy's alpha (LightMask in view.hlsli).
float4 encode(float shade, bool noisy)
{
    return DepthRange.w > 1.5 ? (noisy ? -1 - shade : shade) : float4(0, 0, 0, ((noisy ? 0 : 128) + 127 * shade) / 255);
}

float4 main(float2 pixel : VPOS) : COLOR0
{
    float2 uv = (pixel * DepthRange.w + .5) * Screen.xy;
    float depth = tex2Dlod(Depth, float4(uv, 0, 0)).r;
    [branch] if (depth >= SkyDepth) return encode(0, false);

    float3 view = ViewRay(uv);
    float3 position = view * ViewDistance(depth, DepthRange);
    float3 normal = FaceNormal(position);
    normal = dot(normal, normal) > 1e-12 ? normalize(normal) : float3(0, 0, 1);
    normal *= dot(normal, view) > 0 ? -1 : 1;

    float distance = length(position);
    // Where the four nearest half-resolution results agree, this pixel would get the same answer.
    [branch] if (CoarseTexel.z > .5) {
        float2 base = floor(pixel * .5);
        float low = 2, high = -1;
        bool agree = true;
        [unroll] for (int i = 0; i < 4; ++i) {
            float2 texel = base + float2(i & 1, i >> 1);
            float s = tex2Dlod(Coarse, float4((texel + .5) * CoarseTexel.xy, 0, 0)).r;
            float other = DistanceAt((texel * 2 + .5) * Screen.xy);
            agree = agree && s >= 0 && other > 0 && abs(other - distance) < distance * .02;
            low = min(low, s);
            high = max(high, s);
        }
        [branch] if (agree && high - low < .004) return encode((low + high) * .5, false);
    }

    float2x2 spin = PixelSpin(pixel);

    float2 shadow = ShadowAt(position, normal, spin, false);
    [branch] if (DepthRange.z > .5) {
        float water = tex2Dlod(WaterDepth, float4(uv, 0, 0)).r;
        [branch] if (water < depth) {
            float3 surface = view * ViewDistance(water, DepthRange);
            float thickness = length(position - surface);
            float2 on_water = ShadowAt(surface, float3(0, 0, 1), spin, true);
            float blend = saturate(thickness / 40);
            shadow = float2(lerp(shadow.x, on_water.x, blend), max(shadow.y, blend > 0 ? on_water.y : 0));
        }
    }

    return encode(shadow.x, shadow.y > 0);
}
