// The including shader defines BlockerDistances(map, first, second, depth): how far from the light the casters at four map coordinates are.
// vkd3d compiles scalar by scalar and hoists nothing, so the disk is turned once and tapped four at a time.

static const float4 Disk[6] = {
    float4(-.326, -.406, -.840, -.074), float4(-.696, .457, -.203, .621),
    float4(.962, -.195, .473, -.480), float4(.519, .767, .185, -.893),
    float4(.507, .064, .896, .412), float4(-.322, -.933, -.792, -.598),
};

static float4 Turned[6];

void TurnDisk(float2 pixel)
{
    float noise = frac(52.9829189 * frac(dot(pixel, float2(.06711056, .00583715))));
    float angle = noise * 6.2831853;
    float c = cos(angle), s = sin(angle);
    [unroll] for (int i = 0; i < 6; ++i) {
        Turned[i] = c * Disk[i] + s * float4(-Disk[i].y, Disk[i].x, -Disk[i].w, Disk[i].z);
    }
}

// A penumbra widens with the gap between caster and receiver; a point light's also narrows the further the caster is from it.
float2 SoftOcclusion(sampler2D map, float2 coord, float receiver, float4 depth, float texel, float coord_per_unit, float least, float softness, float perspective, float bias)
{
    float radius = max(least * coord_per_unit, texel);
    float limit = receiver - bias;
    float search = radius * 4;
    float blockers = 0, nearest = 0;
    [unroll] for (int j = 2; j < 6; j += 2) {
        float4 casters = BlockerDistances(map, coord.xyxy + Turned[j] * search, coord.xyxy + Turned[j + 1] * search, depth);
        float4 blocks = limit > casters ? 1 : 0;
        blockers += dot(blocks, 1);
        nearest += dot(blocks, casters);
    }
    [branch] if (blockers == 0) return 0;
    float caster = nearest / blockers;
    float gap = (receiver - caster) / lerp(1, max(caster, 1), perspective);
    float spread = clamp(gap * softness * coord_per_unit, radius, radius * 16);
    float occluded = 0;
    [unroll] for (int i = 0; i < 6; i += 2) {
        float4 casters = BlockerDistances(map, coord.xyxy + Turned[i] * spread, coord.xyxy + Turned[i + 1] * spread, depth);
        float4 blocks = limit > casters ? 1 : 0;
        occluded += dot(blocks, 1);
    }
    return float2(occluded / 12, occluded > 0 && occluded < 12 ? 1 : 0);
}
