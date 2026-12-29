sampler2D Depth : register(s0);
sampler2D Gloss : register(s3);

#include "view.hlsli"
float4 DepthRange : register(c6);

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

struct Surface {
    float2 uv;
    float3 view;
    float3 position;
    float3 normal;
    float pixelSpan;
    float depth;
};

Surface ReadSurface(float2 pixel, float scale)
{
    Surface s;
    s.uv = (pixel * scale + .5) * Screen.xy;
    s.view = ViewRay(s.uv);
    s.depth = tex2Dlod(Depth, float4(s.uv, 0, 0)).r;
    s.position = s.view * ViewDistance(s.depth, DepthRange);
    s.normal = FaceNormal(s.position);
    s.pixelSpan = max(length(ddx(s.position)), length(ddy(s.position)));
    return s;
}

bool OutOfReach(Surface s, float d2, float radius)
{
    return s.depth >= SkyDepth || d2 >= radius * radius || dot(s.normal, s.normal) < 1e-12;
}

float3 SmoothNormal(Surface s)
{
    float3 normal = normalize(WideNormal(s.uv, s.position, s.normal, s.pixelSpan));
    return normal * (dot(normal, s.view) > 0 ? -1 : 1);
}

float Falloff(float d2, float radius)
{
    float ratio = d2 / (radius * radius);
    float edge = 1 - ratio;
    return edge * edge / (1 + 16 * ratio);
}

// Wrapping the light past the terminator keeps neighbouring flat-shaded triangles from stepping.
float Facing(float3 normal, float3 direction, float wrap)
{
    float cosine = lerp(dot(normal, direction), direction.z, smoothstep(.12, .5, normal.z));
    return saturate((cosine + wrap) / (1 + wrap));
}

// The mesh a light sits in, such as a fire's logs or a glowing marker, is lit by it whichever way it faces.
float Within(float d2, float body)
{
    return 1 - smoothstep(body * .5, body, sqrt(d2));
}

float Highlight(Surface s, float3 normal, float3 direction, float strength)
{
    float gloss = tex2Dlod(Gloss, float4(s.uv, 0, 0)).r;
    float3 halfway = normalize(direction - normalize(s.view));
    return gloss * pow(saturate(dot(normal, halfway)), 20) * saturate(dot(normal, direction) * 4) * strength * 6;
}
