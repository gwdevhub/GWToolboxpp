sampler2D Base : register(s0);

// An additive marker covers the ground only as far as it brightens it; its black texels add nothing.
float4 main(float2 uv : TEXCOORD0, float4 diffuse : COLOR0) : COLOR0
{
    float3 added = tex2D(Base, uv).rgb * diffuse.rgb;
    return saturate(max(added.r, max(added.g, added.b))).xxxx;
}
