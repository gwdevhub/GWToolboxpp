sampler2D Depth : register(s0);
sampler2D WorldShadow : register(s1);
sampler2D CharacterShadow : register(s2);
sampler2D TerrainField : register(s3);
sampler2D WaterDepth : register(s4);
sampler2D SwayShadow : register(s5);
sampler2D Coarse : register(s6);
sampler2D FarShadow : register(s7);

float4 Screen : register(c0);
float4 Right : register(c1);
float4 Up : register(c2);
float4 Ahead : register(c3);
float4 DepthRange : register(c4);
float4 World[3] : register(c5);
float4 Character[3] : register(c8);
float4 Texel : register(c11);
float4 Sun : register(c12);
float4 Shade : register(c13);
float4 FieldPlace : register(c14);
float4 FieldSize : register(c15);
float4 Eye : register(c16);
float4 ShadeTint : register(c17);
float4 Sway[3] : register(c18);
float4 SwayTexel : register(c21);
float4 CoarseTexel : register(c22);
float4 Far[3] : register(c23);
float4 FarTexel : register(c26);

static const float2 Disk[12] = {
    float2(-.326, -.406), float2(-.840, -.074), float2(-.696, .457), float2(-.203, .621),
    float2(.962, -.195), float2(.473, -.480), float2(.519, .767), float2(.185, -.893),
    float2(.507, .064), float2(.896, .412), float2(-.322, -.933), float2(-.792, -.598),
};

float3 ToLight(float4 rows[3], float3 position)
{
    float4 p = float4(position, 1);
    return float3(dot(rows[0], p), dot(rows[1], p), dot(rows[2], p));
}

float2 Occlusion(sampler2D map, float3 light, float texel, float uv_per_unit, float2x2 spin, float bias, float depth_per_unit)
{
    float edge = max(abs(light.x), abs(light.y));
    [branch] if (edge >= .98) return 0;
    float radius = max(Sun.w * uv_per_unit, texel);
    float2 uv = light.xy * float2(.5, -.5) + .5;
    float blockers = 0, nearest = 0;
    [unroll] for (int j = 0; j < 8; ++j) {
        float blocker = tex2Dlod(map, float4(uv + mul(spin, Disk[j + 4]) * radius * 4, 0, 0)).r;
        bool blocks = light.z - bias > blocker;
        blockers += blocks ? 1 : 0;
        nearest += blocks ? blocker : 0;
    }
    [branch] if (blockers == 0) return 0;
    float height = (light.z - nearest / blockers) / depth_per_unit;
    float spread = clamp(height * Shade.w * uv_per_unit, radius, radius * 16);
    float occluded = 0;
    [unroll] for (int i = 0; i < 12; ++i) {
        float blocker = tex2Dlod(map, float4(uv + mul(spin, Disk[i]) * spread, 0, 0)).r;
        occluded += light.z - bias > blocker ? 1 : 0;
    }
    float mixed = occluded > 0 && occluded < 12 ? 1 : 0;
    return float2(occluded / 12 * (1 - smoothstep(.82, .98, edge)), mixed);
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

float4 main(float2 pixel : VPOS) : COLOR0
{
    float2 uv = (pixel * DepthRange.w + .5) * Screen.xy;
    float depth = tex2Dlod(Depth, float4(uv, 0, 0)).r;
    [branch] if (depth >= .9999999) return float4(1, 1, 1, 0);

    float2 plane = (uv * float2(2, -2) + float2(-1, 1)) * Screen.zw;
    float3 view = Ahead.xyz + plane.x * Right.xyz + plane.y * Up.xyz;
    float3 position = view * (DepthRange.y / max(.000001, DepthRange.x - depth));
    float3 normal = cross(ddx(position), ddy(position));
    normal = dot(normal, normal) > 1e-12 ? normalize(normal) : float3(0, 0, 1);
    normal *= dot(normal, view) > 0 ? -1 : 1;

    float distance = length(position);
    // Where the four nearest half-resolution results agree, this pixel would get the same answer.
    [branch] if (CoarseTexel.z > .5) {
        float2 base = floor(pixel * .5);
        float3 low = 2, high = -1;
        bool agree = true;
        [unroll] for (int i = 0; i < 4; ++i) {
            float4 s = tex2Dlod(Coarse, float4((base + float2(i & 1, i >> 1) + .5) * CoarseTexel.xy, 0, 0));
            agree = agree && s.a < 0 && abs(-s.a - distance) < distance * .02;
            low = min(low, s.rgb);
            high = max(high, s.rgb);
        }
        [branch] if (agree && all(high - low < .004)) return float4((low + high) * .5, -distance);
    }

    float noise = frac(52.9829189 * frac(dot(pixel, float2(.06711056, .00583715))));
    float angle = noise * 6.2831853;
    float2x2 spin = float2x2(cos(angle), -sin(angle), sin(angle), cos(angle));

    float2 shadow = ShadowAt(position, normal, spin, false);
    [branch] if (DepthRange.z > .5) {
        float water = tex2Dlod(WaterDepth, float4(uv, 0, 0)).r;
        [branch] if (water < depth) {
            float3 surface = view * (DepthRange.y / max(.000001, DepthRange.x - water));
            float thickness = length(position - surface);
            float2 on_water = ShadowAt(surface, float3(0, 0, 1), spin, true);
            float blend = saturate(thickness / 40);
            shadow = float2(lerp(shadow.x, on_water.x, blend), max(shadow.y, blend > 0 ? on_water.y : 0));
        }
    }

    float3 lit = lerp(1, (1 - Shade.x) * ShadeTint.rgb, shadow.x);
    return float4(lit, shadow.y > 0 ? distance : -distance);
}
