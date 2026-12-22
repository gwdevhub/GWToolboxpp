sampler2D Source : register(s0);

float4 Step : register(c0);

static const float Weights[5] = {.227027, .1945946, .1216216, .054054, .016216};

float4 main(float2 uv : TEXCOORD0) : COLOR0
{
    float3 sum = tex2D(Source, uv).rgb * Weights[0];
    [unroll] for (int i = 1; i < 5; ++i) {
        sum += (tex2D(Source, uv + Step.xy * i).rgb + tex2D(Source, uv - Step.xy * i).rgb) * Weights[i];
    }
    return float4(sum * Step.z, 1);
}
