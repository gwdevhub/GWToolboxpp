float4 Screen : register(c0);
float4 Right : register(c1);
float4 Up : register(c2);
float4 Ahead : register(c3);

static const float SkyDepth = .9999999;
// Light shafts fade below 1/255 further than about 41 degrees from the light.
static const float ShaftReach = .75;

float3 ViewRay(float2 uv)
{
    float2 plane = (uv * float2(2, -2) + float2(-1, 1)) * Screen.zw;
    return Ahead.xyz + plane.x * Right.xyz + plane.y * Up.xyz;
}

// How shadowed a pixel is, stored negative and less one where the shadow sampler's per-pixel rotation leaves speckle.
// The scene copy's alpha holds it in 8 bits: the upper half for clean pixels, the lower for speckled ones.
float LightMask(float alpha)
{
    float v = alpha * 255;
    return v < 127.5 ? -1 - v / 127 : (v - 128) / 127;
}

float ViewDistance(float depth, float4 range)
{
    return range.y / max(.000001, range.x - depth);
}

float3 FaceNormal(float3 position)
{
    return cross(ddx(position), ddy(position));
}
