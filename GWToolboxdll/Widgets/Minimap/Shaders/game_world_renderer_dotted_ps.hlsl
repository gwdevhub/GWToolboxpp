float4 cur_pos : register(c0);
float4 max_dist : register(c1);
float4 fog_starts_at : register(c2);
float4 eye : register(c3);
float4 min_line : register(c4);
float4 use_dotted_effect : register(c5);

float euclidean(float3 p1, float3 p2) {
    float delta1 = (p1.x - p2.x);
    float delta2 = (p1.y - p2.y);
    float delta3 = (p1.z - p2.z);
    return sqrt(delta1 * delta1 + delta2 * delta2 + delta3 * delta3);
}

struct PS_INPUT {
    float4 position : SV_POSITION;
    float4 color : COLOR;
    float4 position_for_dist_check : TEXCOORD0;
};

float4 main(PS_INPUT input) : COLOR {
    float pixel_dist = euclidean(cur_pos.xyz, input.position_for_dist_check.xyz);
    if (pixel_dist >= max_dist.x) {
        discard;
    }

    if (use_dotted_effect.x > 0.5) {
        float pattern = fmod(pixel_dist, 200.0);
        if (pattern > 100.0) {
            discard;
        }
    }

    float4 output = input.color;
    if (pixel_dist > fog_starts_at.x) {
        output.rgba = lerp(output.rgba, float4(0.0, 0.0, 0.0, 0.0), (pixel_dist - fog_starts_at.x) / (max_dist.x - fog_starts_at.x));
    }
    // The 1px centre line fills in only as much as the strip around it is narrower than a pixel.
    if (min_line.x > 0.5) {
        float strip_pixels = min_line.y * min_line.z / max(euclidean(eye.xyz, input.position_for_dist_check.xyz), 1.0);
        output.a *= saturate(1.0 - strip_pixels);
    }

    return output;
}
