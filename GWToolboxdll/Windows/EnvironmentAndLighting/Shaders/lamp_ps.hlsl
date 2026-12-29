sampler2D Base : register(s0);

static const float LampPropMark = 8.0 / 255;

// Only a lamp's bright, strongly coloured texels give light; its wire, its fittings and snow on it stay as drawn.
float4 main(float2 uv : TEXCOORD0) : COLOR0
{
    float4 texel = tex2D(Base, uv);
    float peak = max(texel.r, max(texel.g, texel.b));
    float saturation = (peak - min(texel.r, min(texel.g, texel.b))) / max(peak, .001);
    float lamp = smoothstep(.5, .75, peak) * smoothstep(.35, .6, saturation);
    // The rest of the prop is marked with a blue too faint to glow; blending scales it by how much of the pixel the prop covers.
    return float4(max(texel.rgb * lamp, float3(0, 0, LampPropMark)), texel.a);
}
