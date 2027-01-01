sampler2D Scene : register(s0);
sampler2D Depth : register(s1);
sampler2D Radiance : register(s2);
sampler2D PointLight : register(s3);
sampler2D AppliedShade : register(s4);
sampler2D Bloom : register(s5);
sampler2D Gloss : register(s6);
sampler2D OwnLight : register(s7);
sampler2D ShaftPath : register(s8);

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
float4 PointTexel : register(c18);
float4 ShadeColor : register(c19);
float4 Shelter : register(c20);
float4 GameSkyHorizon : register(c21);
float4 GameSkyMiddle : register(c22);
float4 GameSkyZenith : register(c23);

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

// Half-resolution texel i lit pixel 2i; a tent over the nearby texels tidies the soft shadow's noise, leaving out texels across a depth edge.
float4 pointAt(float2 pixel, float z, out float own)
{
    own = 0;
    [branch] if (!(PointLights.x > .5 && all(pixel >= PointBounds.xy) && all(pixel < PointBounds.zw))) return 0;
    float2 centre = pixel * .5;
    float2 base = floor(centre);
    float4 total = 0;
    float weight = 0;
    [unroll] for (int y = -1; y <= 2; ++y) {
        [unroll] for (int x = -1; x <= 2; ++x) {
            float2 texel = base + float2(x, y);
            float2 tent = saturate(1 - abs(texel - centre) * .5);
            float texelZ = ViewDistance(tex2Dlod(Depth, float4((texel * 2 + .5) * Screen.xy, 0, 0)).r, DepthRange);
            float similar = saturate(1 - abs(texelZ - z) / (.03 * z));
            float w = (tent.x * tent.y + .001) * (similar * similar + .0001);
            float4 at = float4((texel + .5) * PointTexel.xy, 0, 0);
            total += tex2Dlod(PointLight, at) * w;
            own += tex2Dlod(OwnLight, at).r * w;
            weight += w;
        }
    }
    own = saturate(own / weight);
    return total / weight;
}

float shadeOf(float mask)
{
    return mask < 0 ? -1 - mask : mask;
}

float3 lightAt(float2 uv, float centre, float distance, float3 flame)
{
    float shade = shadeOf(centre);
    bool noisy = centre < 0;
    [branch] if (!noisy) {
        float4 flags = float4(tex2Dlod(Scene, float4(uv + float2(Screen.x, 0), 0, 0)).a, tex2Dlod(Scene, float4(uv - float2(Screen.x, 0), 0, 0)).a,
                              tex2Dlod(Scene, float4(uv + float2(0, Screen.y), 0, 0)).a, tex2Dlod(Scene, float4(uv - float2(0, Screen.y), 0, 0)).a);
        flags = flags * 255 - 127.5;
        noisy = any(flags < 0);
    }
    [branch] if (noisy) {
        float total = 1;
        [unroll] for (int i = 0; i < 12; ++i) {
            float2 at = uv + Neighbours[i] * Screen.xy;
            float otherDepth = tex2Dlod(Depth, float4(at, 0, 0)).r;
            float otherDistance = length(ViewRay(at) * min(60000, ViewDistance(otherDepth, DepthRange)));
            float weight = otherDepth < SkyDepth ? saturate(1 - abs(otherDistance - distance) / (distance * .02)) : 0;
            shade += shadeOf(LightMask(tex2Dlod(Scene, float4(at, 0, 0)).a)) * weight;
            total += weight;
        }
        shade /= total;
    }
    float3 light = lerp(1, ShadeColor.rgb, shade);
    [branch] if (Detail.w > .5) {
        light = lerp(light, max(light, 1), saturate(dot(flame, float3(.3, .59, .11)) * 3));
    }
    return light;
}

float3 withPointLight(float3 c, float3 added)
{
    return 1 - (1 - saturate(c)) * exp(-added);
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

float3 applyHaze(float3 c, float3 ray, float height, float dist, float warmth, float night, out float veiled)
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
    veiled = amount;
    return lerp(c, scattered, amount * smoothstep(0, .09, luminance(c)));
}

float3 lightShafts(float3 c, float2 uv, float3 ray, float dist, float sky)
{
    float towardLight = dot(ray, Light.xyz);
    [branch] if (towardLight < ShaftReach) return c;
    float2 disc = Shaft.w / Screen.zw;
    float open = .2 * (skyAt(Shaft.xy) + skyAt(Shaft.xy + float2(disc.x, 0)) + skyAt(Shaft.xy - float2(disc.x, 0)) + skyAt(Shaft.xy + float2(0, disc.y)) + skyAt(Shaft.xy - float2(0, disc.y)));
    [branch] if (open <= 0) return c;
    float freePath = tex2Dlod(ShaftPath, float4(uv, 0, 0)).r;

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
    float overcast = Night.y;

    float3 unlit = readScene(uv);
    float3 c = unlit;
    float mask = 0;
    float3 flame = 0;
    float marker = 0;
    float own;
    float4 pointSample = pointAt(pixel, ViewDistance(depth, DepthRange), own);
    float3 pointLight = pointSample.rgb;
    bool applied = PointLights.z > 1.5;
    bool shadowing = PointLights.z > .5 && !applied;
    [branch] if (shadowing) mask = LightMask(tex2Dlod(Scene, float4(uv, 0, 0)).a);
    [branch] if (applied) mask = tex2Dlod(AppliedShade, float4(uv, 0, 0)).r;
    [branch] if (Detail.w > .5) {
        float4 radiance = tex2Dlod(Radiance, float4(uv, 0, 0));
        flame = radiance.rgb;
        marker = radiance.a;
        // A lamp prop marks itself with faint pure blue, as much as it covers the pixel, so its own lights leave it dark.
        float lampProp = flame.r + flame.g == 0 && flame.b < 8.5 / 255 ? saturate(flame.b * 255 / 8) : 0;
        pointSample *= 1 - lampProp;
        pointLight = pointSample.rgb;
    }
    [branch] if (Detail.x > 0) c = lerp(sharpen(c, uv), c, sky);
    [branch] if (shadowing) c = saturate(c * lightAt(uv, mask, dist, flame));
    // Point light falls on the surface's own colour, so a shadow applied earlier is divided back out.
    float3 pointAdded = unlit * pointLight / max(.05, lerp(1, ShadeColor.rgb, applied ? shadeOf(mask) : 0));
    [branch] if (PointLights.y > .5) {
        float3 bloom = tex2Dlod(Bloom, float4(uv, 0, 0)).rgb;
        c = bloom + c * (1 - bloom);
    }

    [branch] if (sky < .5 && Detail.y > .5)
    {
        float3 original = c;
        float3 tone = Tone.rgb * Tone.w;
        float3 lit = c * tone;
        lit = lerp(lit, luminance(c) * float3(.90, .958, 1), .29 * overcast) * (1 - .18 * overcast);
        float3 added = pointAdded * tone;
        [branch] if (night > 0) {
            float3 dark = nightLook(c, ray, normal, smoothness, dist, lampLit(c, pointLight, flame));
            // Night's grey-blue is the eye losing colour in the dark; where a light is strong enough, colour comes back.
            float3 litColour = c * pointLight / max(.001, max(pointLight.r, max(pointLight.g, pointLight.b)));
            float3 coloured = litColour * (luminance(dark) / max(.001, luminance(litColour)));
            lit = lerp(lit, lerp(dark, coloured, smoothstep(0, .25, luminance(added))), night);
        }
        float veiled;
        float3 hazed = applyHaze(paintLight(lit, luminance(c), warmth, night), ray, position.z, dist, warmth, night, veiled);
        // Point light falls in its own colour after the mist, which only dims it, rolling off towards white instead of clipping.
        hazed = withPointLight(hazed, added * (1 - veiled));
        float emitted = saturate(luminance(flame) * 3);
        c = lerp(hazed, original, emitted);
    }
    else {
        [branch] if (sky > .5 && GameSkyHorizon.w > .5) {
            float height = saturate(ray.z);
            float3 tint = lerp(lerp(GameSkyHorizon.rgb, GameSkyMiddle.rgb, smoothstep(0, .35, height)), GameSkyZenith.rgb, smoothstep(.35, .8, height));
            // Glows drawn over the sky keep their own brightness.
            c *= lerp(tint, 1, saturate(luminance(flame) * 3));
        }
        c = withPointLight(c, pointAdded);
    }
    [branch] if (PointLights.w > 0 && sky < .5) {
        float gloss = tex2Dlod(Gloss, float4(uv, 0, 0)).r;
        [branch] if (gloss > 0) {
            float3 tint = pointLight / max(.001, max(pointLight.r, max(pointLight.g, pointLight.b)));
            float sunlit = smoothstep(.55, .95, luminance(lerp(1, ShadeColor.rgb, shadeOf(mask))));
            float glint = pow(saturate(dot(reflect(ray, normal), Light.xyz)), 16) * sunlit * 1.5;
            float3 skyLight = lerp(float3(1, .95, .85) * Light.w * (1 - night), float3(.55, .72, 1) * saturate(Moon.x * 2), night);
            c += gloss * PointLights.w * (pointSample.a * tint + glint * skyLight);
        }
    }
    // A light brightens its own mesh only as far as the game drew it.
    c = lerp(c, min(c, unlit), own);
    [branch] if (Shaft.z > 0) c = lightShafts(c, uv, ray, dist, sky);
    c = saturate(c);
    // An eye used to the dark lifts a sheltered view a little, rolling off towards white instead of clipping.
    c = c * Shelter.x / (1 + (Shelter.x - 1) * c);
    [branch] if (Detail.z > .5) c = grade(c);
    // Markers such as the click-to-move arrow keep the game's colour, untouched by exposure and grading too.
    return float4(saturate(lerp(c, unlit, marker)), 1);
}
