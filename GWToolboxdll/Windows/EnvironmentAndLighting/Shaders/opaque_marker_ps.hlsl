sampler2D Base : register(s0);
float4 AlphaReference : register(c0);

// An opaque marker covers every texel it keeps, whatever its texture holds in alpha.
float4 main(float2 uv : TEXCOORD0) : COLOR0
{
    clip(tex2D(Base, uv).a - AlphaReference.x);
    return 1;
}
