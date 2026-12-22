float4 Clip[4] : register(c0);
float4 Bones[120] : register(c4);

struct Output
{
    float4 position : POSITION;
    float2 uv : TEXCOORD0;
};

Output main(float3 position : POSITION, float2 uv : TEXCOORD0, float group : TEXCOORD1)
{
    int bone = (int)(group + .5) * 3;
    float4 p = float4(position, 1);
    float4 world = float4(dot(Bones[bone], p), dot(Bones[bone + 1], p), dot(Bones[bone + 2], p), 1);
    Output o;
    o.position = float4(dot(Clip[0], world), dot(Clip[1], world), dot(Clip[2], world), dot(Clip[3], world));
    o.uv = uv;
    return o;
}
