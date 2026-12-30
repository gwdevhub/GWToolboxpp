sampler2D Source : register(s0);

float4 Step : register(c0);

static const float Weights[5] = {.227027, .1945946, .1216216, .054054, .016216};

float4 main(float2 uv : TEXCOORD0) : COLOR0
{
    // Four bilinear taps a texel either side of the centre average the 4x4 full-resolution block under each quarter-resolution pixel.
    [branch] if (Step.w > .5) {
        float3 box = tex2Dlod(Source, float4(uv + Step.xy * float2(-1, -1), 0, 0)).rgb + tex2Dlod(Source, float4(uv + Step.xy * float2(1, -1), 0, 0)).rgb + tex2Dlod(Source, float4(uv + Step.xy * float2(-1, 1), 0, 0)).rgb + tex2Dlod(Source, float4(uv + Step.xy, 0, 0)).rgb;
        return float4(box * .25, 1);
    }
    float3 sum = tex2Dlod(Source, float4(uv, 0, 0)).rgb * Weights[0];
    [unroll] for (int i = 1; i < 5; ++i) {
        sum += (tex2Dlod(Source, float4(uv + Step.xy * i, 0, 0)).rgb + tex2Dlod(Source, float4(uv - Step.xy * i, 0, 0)).rgb) * Weights[i];
    }
    return float4(sum * Step.z, 1);
}
