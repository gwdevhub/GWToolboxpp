float4 Clip[4] : register(c0);
float4 World[3] : register(c4);
float4 View[3] : register(c7);
float4 Reflection[3] : register(c10);
float4 Surface[2] : register(c13);
float4 Shore[2] : register(c15);
float4 Eye : register(c17);
float4 FogDepth : register(c18);
float4 FogHeight : register(c19);
float4 Fresnel : register(c20);

struct Output
{
    float4 position : POSITION;
    float4 surfaceAndShore : TEXCOORD0;
    float3 reflection : TEXCOORD1;
    float4 fromEye : TEXCOORD2;
    float4 world : TEXCOORD3;
};

Output main(float4 position : POSITION)
{
    Output o;
    o.position = float4(dot(position, Clip[0]), dot(position, Clip[1]), dot(position, Clip[2]), dot(position, Clip[3]));
    float4 view = float4(dot(position, View[0]), dot(position, View[1]), dot(position, View[2]), 1);
    float3 world = float3(dot(position, World[0]), dot(position, World[1]), dot(position, World[2]));
    float3 toEye = Eye.xyz - world;

    o.surfaceAndShore = float4(dot(view, Surface[0]), dot(view, Surface[1]), dot(view, Shore[0]), dot(view, Shore[1]));
    o.reflection = float3(dot(view, Reflection[0]), dot(view, Reflection[1]), dot(view, Reflection[2]));

    float nearFog = min(FogDepth.w - position.z * FogDepth.z, FogHeight.w - view.z * FogHeight.z);
    float fog = saturate(max(nearFog, 1 - view.z * FogDepth.y));
    o.fromEye = float4(-toEye, fog);
    o.world = float4(world, -normalize(toEye).z * Fresnel.x);
    return o;
}
