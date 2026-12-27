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
    // A sun map is orthographic: a canopy nearer the sun than its depth range still shades, so it is flattened onto the near edge.
    if (all(Clip[3] == float4(0, 0, 0, 1))) o.position.z = max(o.position.z, 0);
    o.uv = uv;
    return o;
}
