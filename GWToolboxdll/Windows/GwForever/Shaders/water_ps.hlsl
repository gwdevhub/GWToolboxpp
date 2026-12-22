sampler2D SurfaceMap : register(s0);
sampler2D ReflectionMap : register(s1);
sampler2D FresnelMap : register(s2);
sampler2D ShoreMap : register(s3);
sampler2D CloudSheet : register(s4);

float4 ShoreTint : register(c0);
float4 ReflectionTint : register(c1);
float4 Haze : register(c2);
float4 ReflectionBump : register(c4);
float4 ShoreBump : register(c5);
float4 Drift : register(c6);
float4 Control : register(c7);
float4 Light : register(c8);
float4 GlintColor : register(c9);
float4 Incident : register(c10);
float4 Sky : register(c11);
float4 CloudColor : register(c12);
float4 CloudDrift : register(c13);
float4 CloudFrame : register(c14);
float4 CloudShape : register(c15);
float4 Bank : register(c16);
float4 Glow : register(c17);
float4 Steps[2] : register(c18);

float2 bend(float4 m, float2 p)
{
    return p.x * m.xy + p.y * m.zw;
}

float2 footstep(float3 world, float4 foot)
{
    float3 delta = (world - foot.xyz) / 64;
    float distance = length(delta.xy);
    float envelope = saturate(1 - foot.w) * saturate(foot.w * 8) * saturate(1 - abs(delta.z));
    float ridge = saturate(1 - abs(distance - (foot.w + .125)) * 8);
    return float2(ridge, saturate(1 - distance)) * envelope;
}

float3 reflectedSky(float3 ray)
{
    float up = max(.02, ray.z);
    float2 coords = ray.xy * (1.83 * CloudDrift.z / (up + CloudDrift.w)) + CloudDrift.xy;
    float2 tile = float2(dot(coords, CloudFrame.xy), dot(coords, CloudFrame.zw)) * .125;
    float mass = tex2Dlod(CloudSheet, float4(tile, 0, 0)).r;
    float cloud = smoothstep(0, 1, (mass - CloudShape.x) * CloudShape.y) * CloudShape.z * smoothstep(.02, .16, ray.z);
    return lerp(Sky.rgb, CloudColor.rgb, cloud);
}

float4 main(float4 surfaceAndShore : TEXCOORD0, float3 reflection : TEXCOORD1, float4 fromEye : TEXCOORD2, float4 world : TEXCOORD3) : COLOR0
{
    float2 surfaceUv = surfaceAndShore.xy;
    float2 shoreUv = surfaceAndShore.zw;
    float fog = fromEye.w;
    float nearby = saturate(2 - reflection.z / 1370);

    float2 nativeSlope = tex2D(SurfaceMap, surfaceUv).rg;
    float2 crossing = tex2D(SurfaceMap, float2(-surfaceUv.y, surfaceUv.x) * 1.83 + Drift.xy).rg;
    float2 fine = tex2D(SurfaceMap, surfaceUv * 3.17 + Drift.zw).rg;
    float2 detail = float2(crossing.y, -crossing.x) * .43 + fine * .24;
    float2 slope = nativeSlope + Control.x * Control.y * (detail + nativeSlope * .14);

    float2 wake = (footstep(world.xyz, Steps[0]) + footstep(world.xyz, Steps[1])) * nearby;
    float ring = wake.x * Glow.y;
    float2 reflectedSlope = slope + float2(.43, -.68) * ring * Control.x;

    float4 mirrored = tex2D(ReflectionMap, reflection.xy / reflection.z + bend(ReflectionBump, reflectedSlope)) * ReflectionTint;
    float coverage = saturate(tex2D(FresnelMap, world.ww).a * ReflectionTint.a);
    float nativeShore = tex2D(ShoreMap, shoreUv + bend(ShoreBump, nativeSlope)).a;
    float shore = saturate(nativeShore * ShoreTint.a);
    float3 bed = tex2D(ShoreMap, shoreUv + bend(ShoreBump, slope)).rgb * ShoreTint.rgb;
    float3 c = lerp(mirrored.rgb * coverage, bed, shore);
    float alpha = 1 - (1 - shore) * (1 - coverage) * fog;

    float lum = saturate(dot(c, float3(.25, .65, .1)));
    float facet = saturate(dot(slope, float2(.69, -.72)) * 1.6 + .06);
    facet *= facet;
    facet *= facet;

    float scatter = saturate(lum * 3.1) * (1 - lum) * alpha;
    float3 added = (c * float3(-.38, .085, .16) + scatter * float3(0, .15, .25)) * Control.w;
    added += Control.z * facet * (.06 + .6 * lum) * alpha * float3(.86, .95, 1);

    float3 ray = normalize(fromEye.xyz * float3(1, 1, -1));
    float3 normal = normalize(float3(slope * Light.w, 1));
    float3 bounced = reflect(ray, normal);
    float3 smoothBounce = reflect(ray, normalize(float3(slope * .12, 1)));

    float aligned = saturate(dot(bounced, Light.xyz));
    float glint = exp2((aligned - 1) * 900) + .16 * exp2((aligned - 1) * 70);
    added += GlintColor.rgb * (glint * Control.z * alpha);

    float fold = saturate(1 - abs(dot(slope, float2(.69, -.72)) + detail.y + Incident.w) * 8);
    added += Incident.rgb * (Control.z * alpha * (.06 + fold * fold * (.18 + .82 * facet) + .24 * facet));

    float openWater = saturate(mirrored.g * 2) * (1 - .72 * shore);
    float skyAmount = Sky.a * coverage * openWater;
    float3 light = (reflectedSky(smoothBounce) - c) * skyAmount;

    float left = tex2D(ShoreMap, shoreUv - float2(Bank.x, -Bank.y)).a;
    float right = tex2D(ShoreMap, shoreUv + Bank.xy).a;
    float edge = max(abs(nativeShore - left), abs(nativeShore - right));
    float shallows = saturate(edge + (1 - shore) * .38) * nearby;
    float foam = Bank.z * edge * saturate(.6 + dot(slope, float2(.43, .68)));
    light += shallows * Bank.w * .5 * (float3(.06, .68, .72) - c);
    light += (ring + foam * nearby) * float3(.72, .93, 1);
    light += Glow.x * (wake.x + wake.y + facet * .18 * nearby) * float3(.06, .82, 1);

    c += (added + light * alpha) * Control.x;
    float4 result = float4(lerp(Haze.rgb, c, fog), alpha);
    return result * (1 - Control.x * Glow.z * shallows * fog);
}
