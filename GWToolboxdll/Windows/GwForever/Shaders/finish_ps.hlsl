sampler2D Scene : register(s0);
sampler2D Depth : register(s1);
sampler2D Radiance : register(s2);
sampler2D PointLight : register(s3);
sampler2D LightMask : register(s4);
sampler2D Bloom : register(s5);
sampler2D Gloss : register(s6);

#include "view.hlsli"
float4 Light : register(c4);
float4 Phase : register(c5);
float4 DepthRange : register(c6);
float4 Tone : register(c7);
float4 MistDay : register(c8);
float4 MistNight : register(c9);
float4 Night : register(c10);
float4 Shaft : register(c11);
float4 ShaftStyle : register(c12);
float4 Grade : register(c13);
float4 Detail : register(c14);
float4 Moon : register(c15);
float4 PointLights : register(c16);
float4 PointBounds : register(c17);

float luminance(float3 c)
{
    return dot(c, float3(.2126, .7152, .0722));
}

static const float2 Neighbours[12] = {
    float2(-1, -1), float2(0, -1), float2(1, -1), float2(-1, 0), float2(1, 0), float2(-1, 1),
    float2(0, 1), float2(1, 1), float2(-2, 0), float2(2, 0), float2(0, -2), float2(0, 2),
};

float3 readScene(float2 uv)
{
    return tex2Dlod(Scene, float4(uv, 0, 0)).rgb;
}

float4 pointAt(float2 uv, float2 pixel)
{
    [branch] if (PointLights.x > .5 && all(pixel >= PointBounds.xy) && all(pixel < PointBounds.zw)) return tex2Dlod(PointLight, float4(uv, 0, 0));
    return 0;
}

float3 lightAt(float2 uv, float4 centre, float3 pointLight, float3 flame)
{
    float3 light = centre.rgb;
    // Alpha is the view distance, positive where the shadow sampler's per-pixel rotation leaves speckle.
    float distance = abs(centre.a);
    bool noisy = centre.a > 0;
    [branch] if (centre.a < 0) {
        float4 flags = float4(tex2Dlod(LightMask, float4(uv + float2(Screen.x, 0), 0, 0)).a, tex2Dlod(LightMask, float4(uv - float2(Screen.x, 0), 0, 0)).a,
                              tex2Dlod(LightMask, float4(uv + float2(0, Screen.y), 0, 0)).a, tex2Dlod(LightMask, float4(uv - float2(0, Screen.y), 0, 0)).a);
        noisy = any(flags > 0);
    }
    [branch] if (noisy) {
        float total = 1;
        [unroll] for (int i = 0; i < 12; ++i) {
            float4 other = tex2Dlod(LightMask, float4(uv + Neighbours[i] * Screen.xy, 0, 0));
            float weight = other.a != 0 ? saturate(1 - abs(abs(other.a) - distance) / (distance * .02)) : 0;
            light += other.rgb * weight;
            total += weight;
        }
        light /= total;
    }
    // Strong point light fills in sun and moon shadow, more so at night when the sky light is weak.
    float pointShare = luminance(pointLight) / (luminance(pointLight) + lerp(2, .25, Phase.w) + .0001);
    light = lerp(light, max(light, 1), pointShare) + pointLight;
    [branch] if (Detail.w > .5) {
        light = lerp(light, max(light, 1), saturate(dot(flame, float3(.3, .59, .11)) * 3));
    }
    return light;
}

float skyAt(float2 uv)
{
    return step(SkyDepth, tex2Dlod(Depth, float4(uv, 0, 0)).r);
}

float3 sharpen(float3 c, float2 uv)
{
    float3 n = readScene(uv - float2(0, Screen.y));
    float3 s = readScene(uv + float2(0, Screen.y));
    float3 e = readScene(uv + float2(Screen.x, 0));
    float3 w = readScene(uv - float2(Screen.x, 0));
    float3 low = min(c, min(min(n, s), min(e, w)));
    float3 high = max(c, max(max(n, s), max(e, w)));
    float3 weight = sqrt(saturate(min(low, 1 - high) / max(high, .0001))) * (-.2 * Detail.x);
    return saturate(((n + s + e + w) * weight + c) / (1 + 4 * weight));
}

// Bright warm colour only counts as lamplight where a detected light reaches, so pale cloth and stone still go dark.
float lampLit(float3 c, float3 pointLight, float3 flame)
{
    float nearLight = saturate(luminance(pointLight) * 10 + luminance(flame) * 3);
    return smoothstep(.62, .95, max(c.r, max(c.g, c.b))) * smoothstep(.10, .34, c.r - c.b) * nearLight;
}

float3 nightLook(float3 c, float3 ray, float3 normal, float smoothness, float dist, float lamp)
{
    float lum = luminance(c);
    float3 cool = lerp(lum.xxx, c, .285) * float3(.647, .844, 1.127);
    float level = Night.x * (.86 - .12 * Night.y);
    float3 blue = cool * level * (1 - .13 * smoothstep(.41, .99, lum));
    blue += float3(.009, .021, .043) * smoothstep(0, .245, lum) * min(1, level * 3.4);

    normal = lerp(normal, float3(0, 0, 1), smoothstep(.18, .62, normal.z));
    normal = normalize(normal);
    float facing = smoothstep(0, .91, saturate(dot(normal, Light.xyz)));
    float upward = smoothstep(.45, .95, normal.z);
    float diffuse = .09 + smoothness * (.74 * facing + .17 * upward);
    float range = (1 - .78 * smoothstep(2200, 11500, dist)) * smoothstep(20, 120, dist);
    float reflectance = sqrt(saturate(lum)) * smoothstep(.005, .135, lum);
    float gain = Moon.x * diffuse * range * reflectance * (1 - .28 * smoothstep(.63, 1, lum)) * (1 - .75 * lamp);
    float gloss = exp2((saturate(dot(reflect(ray, normal), Light.xyz)) - 1) * 15);
    float3 moonTone = float3(.112, .230, .346) + Night.z * smoothness * (float3(-.032, .008, .076) + gloss * float3(.155, .359, .52));
    float3 lit = blue + moonTone * gain * (1 - saturate(blue));

    float direct = luminance(lit - blue);
    float fill = Moon.w * max(0, .225 * lum + .020 * reflectance - .62 * direct);
    lit += fill * min(1.7, lerp(lum.xxx, c, .45) / max(.001, lum)) * float3(.84, 1.015, 1.13);
    return lerp(lit, c, lamp);
}

float3 paintLight(float3 c, float lum, float warmth, float night)
{
    float middle = 4 * saturate(lum) * (1 - saturate(lum));
    float day = Phase.y;
    float3 painted = c + (c - luminance(c)) * .20 * day;
    float3 edge = lerp(float3(.087, -.016, .134), float3(.32, .107, -.084), smoothstep(.10, .71, lum));
    painted += warmth * (1 - night) * middle * edge * (1 - saturate(c));
    painted += day * (1 - warmth) * middle * (float3(-.024, .045, .02) + float3(.056, .009, -.062) * lum);
    painted += night * middle * float3(-.011, .005, .028);
    return lerp(c, painted, Night.z * (1 - .53 * Night.y));
}

float3 applyHaze(float3 c, float3 ray, float height, float dist, float warmth, float night)
{
    float valley = 1 + .22 * smoothstep(400, -800, height);
    float farAir = 1 - exp2(-max(0, dist - 420) * .00039 * valley);
    float lowAir = 1 - .67 * smoothstep(.03, .52, abs(ray.z));
    float floorMist = 1 - smoothstep(.02, .38, abs(ray.z + .043));
    float lower = smoothstep(530, 3800, dist) * valley * floorMist * .62;
    float towardLight = saturate(dot(ray, Light.xyz));
    float backlight = exp2((towardLight - 1) * 6.5) * Light.w * (1 - .72 * Night.y);
    float3 evening = lerp(float3(.676, .32, .646), float3(1, .617, .348), saturate(towardLight * towardLight * Light.w + .26 * backlight));
    float3 moonMist = MistNight.rgb + saturate(1.82 * Moon.x) * float3(.060, .119, .121) * (.35 + .65 * backlight);
    float3 scattered = lerp(lerp(MistDay.rgb, evening, warmth), moonMist, night);
    float veil = lower * (.34 + .24 * night + .19 * warmth) + farAir * lowAir * MistNight.w;
    float amount = saturate(Night.w * MistDay.w * veil * (.93 + .47 * backlight));
    return lerp(c, scattered, amount * smoothstep(0, .09, luminance(c)));
}

float3 lightShafts(float3 c, float2 uv, float3 ray, float dist, float sky)
{
    float towardLight = dot(ray, Light.xyz);
    [branch] if (towardLight < .6) return c;
    float2 disc = Shaft.w / Screen.zw;
    float open = .2 * (skyAt(Shaft.xy) + skyAt(Shaft.xy + float2(disc.x, 0)) + skyAt(Shaft.xy - float2(disc.x, 0)) + skyAt(Shaft.xy + float2(0, disc.y)) + skyAt(Shaft.xy - float2(0, disc.y)));
    [branch] if (open <= 0) return c;

    float freePath = 0;
    for (int i = 0; i < 10; ++i)
    {
        float t = (i + .5) / 10;
        freePath += skyAt(lerp(Shaft.xy, uv, t * (.44 + .56 * t))) * (1.5 - t);
    }
    freePath *= .1;

    float r2 = max(.00001, 1 - towardLight * towardLight);
    float r = sqrt(r2);
    float silhouettes = saturate(4 * freePath * (1 - freePath));
    float fade = max(sky, smoothstep(140, 3100, dist) * .77);
    float fan = smoothstep(.008, .075, r) * (1 - smoothstep(.18, .625, r));
    float low = saturate(Phase.x + Phase.z);
    float scattering = Shaft.z * sqrt(open) * fade * fan * freePath * (.135 + .11 * low + .62 * silhouettes);
    scattering += Shaft.z * open * fade * (.28 + .30 * ShaftStyle.x + .21 * low) * freePath * exp2(-r2 * 25);
    float3 hue = lerp(lerp(float3(1, .946, .72), float3(1, .645, .292), low), float3(.24, .65, 1), ShaftStyle.x);
    c += (1 - saturate(c)) * hue * saturate(scattering);

    float glow = ShaftStyle.y * saturate(Shaft.z * 1.65) * open * freePath * fade * (.64 * exp2(-r2 * 35) + .36 * exp2(-r2 * 180)) * (.10 + .90 * sky);
    return c + (1 - saturate(c)) * float3(.88, .77, .49) * glow;
}

float3 grade(float3 c)
{
    c *= Grade.x;
    c += Grade.y * (c - .5) * c * (1 - c);
    float lum = luminance(c);
    float spread = max(c.r, max(c.g, c.b)) - min(c.r, min(c.g, c.b));
    c = lerp(lum.xxx, c, 1 + Grade.z * (1 - saturate(spread)));
    c *= 1 + Grade.w * (smoothstep(.35, .9, lum) * float3(.8, .18, -.6) + (1 - smoothstep(.1, .55, lum)) * float3(-.25, 0, .3));
    return c;
}

float4 main(float2 pixel : VPOS) : COLOR0
{
    float2 uv = (pixel + .5) * Screen.xy;
    float3 view = ViewRay(uv);
    float3 ray = normalize(view);

    float depth = tex2Dlod(Depth, float4(uv, 0, 0)).r;
    float z = min(60000, ViewDistance(depth, DepthRange));
    float3 position = view * z;
    float3 normal = FaceNormal(position);
    normal *= rsqrt(max(1e-10, dot(normal, normal)));
    normal *= dot(normal, ray) > 0 ? -1 : 1;
    float discontinuity = max(abs(ddx(z)), abs(ddy(z))) / max(1, z);
    float smoothness = 1 - smoothstep(.018, .081, discontinuity);

    float sky = step(SkyDepth, depth);
    float dist = min(60000, length(position));
    float warmth = saturate(Phase.x + Phase.z);
    float night = Phase.w;

    float3 unlit = readScene(uv);
    float3 c = unlit;
    float4 mask = 1;
    float3 flame = 0;
    float4 pointSample = pointAt(uv, pixel);
    float3 pointLight = pointSample.rgb;
    [branch] if (PointLights.z > .5) mask = tex2Dlod(LightMask, float4(uv, 0, 0));
    [branch] if (Detail.w > .5) flame = tex2Dlod(Radiance, float4(uv, 0, 0)).rgb;
    [branch] if (Detail.x > 0) c = lerp(sharpen(c, uv), c, sky);
    [branch] if (PointLights.z > .5) c = saturate(c * lightAt(uv, mask, pointLight, flame));
    [branch] if (PointLights.y > .5) {
        float3 bloom = tex2Dlod(Bloom, float4(uv, 0, 0)).rgb;
        c = bloom + c * (1 - bloom);
    }

    [branch] if (sky < .5 && Detail.y > .5)
    {
        float3 original = c;
        float3 pointLit = 0;
        [branch] if (PointLights.x > .5) {
            // Point light keeps its own colour at night; pixels lit warm by firelight already escape the night look whole.
            float warmLight = smoothstep(.10, .34, (pointLight.r - pointLight.b) / max(.001, max(pointLight.r, max(pointLight.g, pointLight.b))));
            // The lit scene clips at white, so the part without point light comes from the scene before lighting.
            float3 withoutPoint = unlit * mask.rgb;
            pointLit = max(c - withoutPoint, 0) * (1 - warmLight) * saturate(luminance(pointLight) * 20);
        }
        c -= pointLit;
        float3 lit = c * Tone.rgb * Tone.w;
        lit = lerp(lit, luminance(c) * float3(.90, .958, 1), .29 * Night.y) * (1 - .18 * Night.y);
        [branch] if (night > 0) lit = lerp(lit, nightLook(c, ray, normal, smoothness, dist, lampLit(c, pointLight, flame)), night);
        lit = paintLight(lit, luminance(c), warmth, night) + pointLit * Tone.rgb * Tone.w;
        float3 hazed = applyHaze(lit, ray, position.z, dist, warmth, night);
        float emitted = saturate(luminance(flame) * 3);
        c = lerp(hazed, original, emitted);
    }
    [branch] if (PointLights.w > 0 && sky < .5) {
        float gloss = tex2Dlod(Gloss, float4(uv, 0, 0)).r;
        [branch] if (gloss > 0) {
            float3 tint = pointLight / max(.001, max(pointLight.r, max(pointLight.g, pointLight.b)));
            float sunlit = smoothstep(.55, .95, luminance(mask.rgb));
            float glint = pow(saturate(dot(reflect(ray, normal), Light.xyz)), 16) * sunlit * 1.5;
            float3 skyLight = lerp(float3(1, .95, .85) * Light.w * (1 - night), float3(.55, .72, 1) * saturate(Moon.x * 2), night);
            c += gloss * PointLights.w * (pointSample.a * tint + glint * skyLight);
        }
    }
    [branch] if (Shaft.z > 0) c = lightShafts(c, uv, ray, dist, sky);
    [branch] if (Detail.z > .5) c = grade(c);
    return float4(saturate(c), 1);
}
