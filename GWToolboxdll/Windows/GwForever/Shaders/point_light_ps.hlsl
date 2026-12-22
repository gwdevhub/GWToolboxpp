sampler2D Depth : register(s0);
sampler2D FireScenery : register(s1);
sampler2D FireActors : register(s2);

float4 Screen : register(c0);
float4 Right : register(c1);
float4 Up : register(c2);
float4 Ahead : register(c3);
float4 DepthRange : register(c6);
float4 Light : register(c7);
float4 Radiance : register(c8);
float4 FireSlot : register(c9);
float4 FireDepth : register(c10);
float4 FireCenter : register(c11);
float4 Shape : register(c12);

float FireVisibility(float3 position, float3 normal)
{
    float3 v = position - FireCenter.xyz;
    v += normal * (length(v) * 3 / FireSlot.z);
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
    float2 tile = float2(face < 3 ? face : face - 3, (face < 3 ? 0 : 1) + FireSlot.y) * FireSlot.z;
    float2 local = (.5 + float2(.5, -.5) * xy / z) * FireSlot.z;
    float tolerance = 1.5 + z * .012;
    float lit = 0;
    [unroll] for (int y = -1; y <= 1; ++y) {
        [unroll] for (int x = -1; x <= 1; ++x) {
            float2 uv = (tile + clamp(local + float2(x, y), .5, FireSlot.z - .5)) * FireDepth.zw;
            float blocker = tex2Dlod(FireScenery, float4(uv, 0, 0)).r;
            if (FireSlot.w > .5) blocker = min(blocker, tex2Dlod(FireActors, float4(uv, 0, 0)).r);
            lit += z <= FireDepth.y / (blocker - FireDepth.x) + tolerance ? 1 : 0;
        }
    }
    return lit / 9;
}

static const float NormalReach = 8;

float3 PositionAt(float2 uv)
{
    float2 plane = (uv * float2(2, -2) + float2(-1, 1)) * Screen.zw;
    float3 view = Ahead.xyz + plane.x * Right.xyz + plane.y * Up.xyz;
    return view * (DepthRange.y / max(.000001, DepthRange.x - tex2Dlod(Depth, float4(uv, 0, 0)).r));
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

float4 main(float2 pixel : VPOS) : COLOR0
{
    float2 uv = (pixel + .5) * Screen.xy;
    float2 plane = (uv * float2(2, -2) + float2(-1, 1)) * Screen.zw;
    float3 view = Ahead.xyz + plane.x * Right.xyz + plane.y * Up.xyz;
    float depth = tex2Dlod(Depth, float4(uv, 0, 0)).r;
    float3 position = view * (DepthRange.y / max(.000001, DepthRange.x - depth));
    float3 normal = cross(ddx(position), ddy(position));
    float pixelSpan = max(length(ddx(position)), length(ddy(position)));

    float3 toLight = Light.xyz - position;
    float d2 = dot(toLight, toLight);
    float r2 = Light.w * Light.w;
    [branch] if (depth >= .9999999 || d2 >= r2 || dot(normal, normal) < 1e-12) return 0;

    normal = normalize(WideNormal(uv, position, normal, pixelSpan));
    normal *= dot(normal, view) > 0 ? -1 : 1;
    float3 direction = toLight * rsqrt(max(d2, .0001));
    float cosine = lerp(dot(normal, direction), direction.z, smoothstep(.12, .5, normal.z));
    float edge = 1 - d2 / r2;
    float falloff = edge * edge / (1 + 16 * d2 / r2);
    // Wrapping the light past the terminator keeps neighbouring flat-shaded triangles from stepping.
    float visible = saturate((cosine + Shape.x) / (1 + Shape.x));
    [branch] if (FireSlot.x > .5 && visible > 0) visible *= FireVisibility(position, normal);
    return float4(Radiance.rgb * (Radiance.w * falloff * visible), 0);
}
