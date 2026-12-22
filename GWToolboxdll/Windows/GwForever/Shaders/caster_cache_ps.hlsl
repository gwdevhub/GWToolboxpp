sampler2D Albedo : register(s0);

float4 Cutout : register(c0);

float4 main(float2 uv : TEXCOORD0) : COLOR0
{
    float alpha = tex2D(Albedo, uv).a;
    clip(Cutout.y > .5 ? alpha - Cutout.x : 1);
    return 0;
}
