float4 Clip[4] : register(c0);

struct Output
{
    float4 position : POSITION;
    float2 uv : TEXCOORD0;
};

Output main(float3 position : POSITION, float2 uv : TEXCOORD0)
{
    float4 p = float4(position, 1);
    Output o;
    o.position = float4(dot(Clip[0], p), dot(Clip[1], p), dot(Clip[2], p), dot(Clip[3], p));
    o.uv = uv;
    return o;
}
