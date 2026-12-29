// The including shader defines BlockerDistance(map, coord, depth): how far from the light the caster at that map coordinate is.

static const float2 Disk[12] = {
    float2(-.326, -.406), float2(-.840, -.074), float2(-.696, .457), float2(-.203, .621),
    float2(.962, -.195), float2(.473, -.480), float2(.519, .767), float2(.185, -.893),
    float2(.507, .064), float2(.896, .412), float2(-.322, -.933), float2(-.792, -.598),
};

float2x2 PixelSpin(float2 pixel)
{
    float noise = frac(52.9829189 * frac(dot(pixel, float2(.06711056, .00583715))));
    float angle = noise * 6.2831853;
    return float2x2(cos(angle), -sin(angle), sin(angle), cos(angle));
}

// A penumbra widens with the gap between caster and receiver; a point light's also narrows the further the caster is from it.
float2 SoftOcclusion(sampler2D map, float2 coord, float receiver, float4 depth, float texel, float coord_per_unit, float least, float softness, float perspective, float2x2 spin, float bias)
{
    float radius = max(least * coord_per_unit, texel);
    float blockers = 0, nearest = 0;
    [unroll] for (int j = 0; j < 8; ++j) {
        float blocker = BlockerDistance(map, coord + mul(spin, Disk[j + 4]) * radius * 4, depth);
        bool blocks = receiver - bias > blocker;
        blockers += blocks ? 1 : 0;
        nearest += blocks ? blocker : 0;
    }
    [branch] if (blockers == 0) return 0;
    float caster = nearest / blockers;
    float gap = (receiver - caster) / lerp(1, max(caster, 1), perspective);
    float spread = clamp(gap * softness * coord_per_unit, radius, radius * 16);
    float occluded = 0;
    [unroll] for (int i = 0; i < 12; ++i) {
        float blocker = BlockerDistance(map, coord + mul(spin, Disk[i]) * spread, depth);
        occluded += receiver - bias > blocker ? 1 : 0;
    }
    return float2(occluded / 12, occluded > 0 && occluded < 12 ? 1 : 0);
}
