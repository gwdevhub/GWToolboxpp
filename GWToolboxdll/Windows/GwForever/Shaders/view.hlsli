float4 Screen : register(c0);
float4 Right : register(c1);
float4 Up : register(c2);
float4 Ahead : register(c3);

static const float SkyDepth = .9999999;

float3 ViewRay(float2 uv)
{
    float2 plane = (uv * float2(2, -2) + float2(-1, 1)) * Screen.zw;
    return Ahead.xyz + plane.x * Right.xyz + plane.y * Up.xyz;
}

float ViewDistance(float depth, float4 range)
{
    return range.y / max(.000001, range.x - depth);
}

float3 FaceNormal(float3 position)
{
    return cross(ddx(position), ddy(position));
}
