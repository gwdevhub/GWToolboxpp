sampler2D CloudSheet : register(s0);
sampler2D CloudVariants : register(s1);
sampler2D StarDome : register(s2);
sampler2D Curtains : register(s3);

float4 Screen : register(c0);
float4 Right : register(c1);
float4 Up : register(c2);
float4 Ahead : register(c3);
float4 Light : register(c4);
float4 Phase : register(c5);
float4 HorizonColor : register(c6);
float4 PearlColor : register(c7);
float4 ZenithColor : register(c8);
float4 LocalRim : register(c9);
float4 LampColor : register(c10);
float4 SourceColor : register(c11);
float4 CloudBase : register(c12);
float4 BeltColor : register(c13);
float4 AirDay : register(c14);
float4 AirNight : register(c15);
float4 RegionDusk : register(c16);
float4 RegionRim : register(c17);
float4 CloudDrift : register(c18);
float4 CloudFrame : register(c19);
float4 FamilyA : register(c20);
float4 FamilyB : register(c21);
float4 CloudShape : register(c22);
float4 Options : register(c23);
float4 NightSky : register(c24);
float4 Moon : register(c25);
float4 AuroraState : register(c26);

static const float DiscOuter = 0.000135;
static const float DiscInner = 0.000105;

float hash(float2 v)
{
    float3 p = frac(v.xyx * float3(.1031, .11369, .13787));
    p += dot(p, p.yzx + 19.19);
    return frac((p.x + p.y) * p.z);
}

float noise(float2 p)
{
    float2 a = floor(p);
    float2 t = frac(p);
    t = t * t * (3 - 2 * t);
    return lerp(lerp(hash(a), hash(a + float2(1, 0)), t.x), lerp(hash(a + float2(0, 1)), hash(a + 1), t.x), t.y);
}

#ifdef GWF_CLOUDS
float2 cloudSpace(float2 p)
{
    return float2(dot(p, CloudFrame.xy), dot(p, CloudFrame.zw));
}

float cloudDetail(float2 tile)
{
    float2 q = tile * 160;
    q += float2(noise(q * .37 + 7.3), noise(q * .37 + 1.9)) * 1.7;
    return noise(q) * .5 + noise(q * 2.07 + 3.1) * .3 + noise(q * 4.13 + 5.7) * .2;
}

float cloudMass(float2 uv)
{
    return dot(tex2Dlod(CloudSheet, float4(uv, 0, 0)).rbg, float3(FamilyA.xy, CloudShape.w)) + dot(tex2Dlod(CloudVariants, float4(uv, 0, 0)), FamilyB);
}

float3 applyClouds(float3 sky, float3 ray, float3 horizon, float h, float lightAngle, float d, float warmth, float night)
{
    float overcast = Options.x;
    float localMix = Options.y;
    float directional = Options.z;
    float style = ZenithColor.w;
    float twilight = warmth * (1 - night);

    float2 coords = ray.xy * (1.83 * CloudDrift.z / (h + CloudDrift.w)) + CloudDrift.xy;
    float2 tile = cloudSpace(coords) * .125;
    float edgeFade = smoothstep(.003, .128, h);

    float footprint = 2 * Screen.x * Screen.z * 1.83 * CloudDrift.z / ((h + CloudDrift.w) * (h + CloudDrift.w)) * .125 * 160 * 4.13;
    float sharpen = 1 - smoothstep(.35, .9, footprint);
    float detail = sharpen > 0 ? (cloudDetail(tile) - .5) * sharpen : 0;

    float field = cloudMass(tile) + detail * .17;
    float cutoff = CloudShape.x;
    float opacity = saturate(smoothstep(0, 1, (field - cutoff) * CloudShape.y) * FamilyA.z) * edgeFade;

    float scatter = 0;
    float body = 0;
    [branch] if (opacity > 0)
    {
        float2 slope = Light.xy - ray.xy * (Light.z / (h + CloudDrift.w));
        float2 incoming = cloudSpace(slope) * (.011 * directional) * (.52 + .48 * CloudShape.z);
        float near = cloudMass(tile + incoming * .38);
        float middle = cloudMass(tile + incoming * 1.65);
        float far = cloudMass(tile + incoming * 4);
        float relief = (field - near) * 1.95 + (field - middle) * 1.24 + (field - far) * .62;
        body = smoothstep(0, .39, field - cutoff);
        float depth = smoothstep(cutoff, cutoff + .36, .28 * near + .42 * middle + .30 * far);
        float diffuse = .22 + .12 * h + .12 * Phase.y + .17 * (1 - body);
        float key = .24 * (1 - depth) + .38 * relief;
        scatter = saturate(diffuse + key * (.38 + .62 * CloudShape.z) - .11 * overcast + FamilyA.w);
    }

    float4 wisp = tex2Dlod(CloudSheet, float4(tile * .72 - CloudDrift.xy * .042 + .163, 0, 0));
    float thin = smoothstep(.445, .77, wisp.b + detail * .3) * smoothstep(.26, .64, wisp.a + detail * .22) * (.105 + .12 * overcast) * edgeFade;
    thin = saturate(thin * lerp(1, RegionDusk.w, localMix)) * (1 - FamilyA.y);

    float silver = exp2(-d * 6.2) * directional;
    float halo = exp2(-d * 44) * .17 + exp2(-d * 620) * .32;
    float illumination = smoothstep(0, 1, scatter);
    float towardSun = lerp(.12, 1, lightAngle * lightAngle * Light.w);
    float3 duskLight = lerp(float3(.824, .573, .659), float3(1, .702, .434), towardSun);
    duskLight = lerp(duskLight, RegionDusk.rgb, localMix * (.58 - .22 * towardSun));
    float3 sunlit = lerp(float3(1, .989, .96), duskLight, warmth);
    float3 shade = lerp(CloudBase.rgb, sunlit, illumination) * CloudBase.w;
    shade = lerp(shade, lerp(float3(.020, .036, .078), float3(.123, .193, .315), illumination), night);
    float3 backlit = RegionRim.rgb * (.37 + .49 * illumination + .29 * RegionRim.w);
    shade = lerp(shade, backlit, night * localMix * (.37 + .40 * RegionRim.w));

    float rim = 4 * opacity * (1 - opacity) * silver;
    float crest = saturate(1 - body) * illumination * silver;
    float3 edge = lerp(float3(1, .866, .60), float3(.35, .68, 1), night);
    shade += SourceColor.rgb * Light.w * (.12 * rim + .24 * halo + .075 * silver * illumination) * (1 - .61 * night);
    shade += style * (twilight * (1 - illumination) * float3(.08, -.012, .075)
        + night * float3(-.007, .014, .063) * (.35 + .65 * illumination)
        + Light.w * edge * (crest * .22 + rim * .08) * (1 - .62 * night));
    shade = lerp(horizon, shade, .46 + .54 * smoothstep(.01, .32, h));

    sky = lerp(sky, lerp(sunlit, float3(.145, .195, .316), night), thin);
    return lerp(sky, shade, opacity);
}
#endif

#ifdef GWF_NIGHT
float3 auroraLight(float3 ray, float h)
{
    float azimuth = atan2(ray.x, ray.y);
    float2 d = ray.xy * rsqrt(max(.001, dot(ray.xy, ray.xy)));
    float u = azimuth * .15915494309;
    float time = 6.2831853 * AuroraState.z;
    float seed = 6.2831853 * AuroraState.y;
    float bend = time * 3;
    float wave = sin(azimuth * 4 + bend * 16 + seed) + .44 * sin(azimuth * 11 - bend * 33);
    float wave2 = sin(azimuth * 7 - bend * 21 + seed) + .47 * sin(azimuth * 3 + bend * 41);
    float drift = .022 * sin(time * 6 + seed) + .19 * (AuroraState.y - .5);
    float2 lowerPath = float2(u + drift + .005 * wave2 + .004 * h * wave, h + .025 * wave);
    float2 upperPath = float2(-u + drift * 1.35 + .142 + .009 * wave, h - .048 * wave2);
    float2 lower = tex2Dlod(Curtains, float4(lowerPath, 0, 0)).rg;
    float2 upper = tex2Dlod(Curtains, float4(upperPath, 0, 0)).ba;

    float2 axis = 6.2831853 * float2(lowerPath.x, upperPath.x) + h * float2(.089, -.118);
    float2 swell = sin(axis * float2(23, 31) + time * float2(173, -211) + seed);
    float2 thread = sin(axis * float2(109, 137) + time * float2(-323, 297) + swell * 1.35);
    float2 strand = sin(axis * float2(249, 217) + time * float2(-583, 531) + thread * 1.48);
    float2 filament = saturate(.34 + .36 * thread + .27 * strand + .19 * swell);
    filament *= filament * (1 - smoothstep(.57, .90, h));
    lower *= float2(.845, .90) + float2(.90, .59) * filament.x;
    upper *= float2(.86, .91) + float2(.83, .56) * filament.y;

    float breathe = .87 + .13 * sin(time * 79 + azimuth * 15 + seed);
    float crossfade = saturate(.38 + .26 * wave2 + .18 * wave + .15 * d.x);
    float3 oxygen = lerp(float3(.114, 1.0, .38), float3(.047, .869, .965), crossfade);
    float3 nitrogen = lerp(float3(.146, .285, .727), float3(.66, .182, .71), crossfade);
    float3 emission = oxygen * lower.x + nitrogen * lower.y * .73;
    emission += float3(.16, .76, .85) * upper.x * .73 + float3(.458, .169, .77) * upper.y * .62;
    float north = smoothstep(-.77, .80, d.y);
    float extinction = smoothstep(.013, .146, h) * (1 - smoothstep(.755, .96, h));
    return emission * AuroraState.x * breathe * extinction * (.19 + .81 * north);
}

float starLayer(float2 q, float cells, float density, float2 brightness, float pixel, float seed, out float weight)
{
    float2 g = q * cells;
    float2 cell = floor(g);
    float2 centre = cell + .3 + .4 * float2(hash(cell + seed + 17.3), hash(cell + seed + 41.7));
    float2 offset = (g - centre) / (pixel * cells);
    float present = step(hash(cell + seed), density);
    weight = 1 - smoothstep(.11, .19, pixel * cells);
    float level = hash(cell + seed + 5.1);
    return present * weight * exp2(-dot(offset, offset) * 1.6) * lerp(brightness.x, brightness.y, level * level * level * level);
}

float3 applyStars(float3 sky, float3 ray, float h, float night, float disc)
{
    float clear = night * night * smoothstep(.005, .145, h) * (1 - smoothstep(.09, .99, Options.x) * .96);
    clear *= lerp(1, Options.w, Options.y);
    // The angle turns only the Milky Way; the stars keep their places and only grow denser where the band passes.
    float2 bandDir = float2(dot(ray.xy, NightSky.zw), dot(ray.xy, float2(-NightSky.w, NightSky.z)));
    float4 dome = tex2Dlod(StarDome, float4(.5 + .5 * bandDir * rsqrt(1 + h), 0, 0));
    float2 q = ray.xy * rsqrt(1 + h);
    float pixel = max(fwidth(q.x), fwidth(q.y));
    float band = saturate(dot(dome.rgb, float3(.3, .5, .2)) * 6);
    float coarse, middle, fine, wide;
    float points = starLayer(q, 150, .10 + .10 * band, float2(.35, 2.4), pixel, 0, coarse);
    float field = starLayer(q, 64, .14 + .08 * band, float2(.35, 2.4), pixel, 113.3, wide);
    points += starLayer(q, 290, .07 + .16 * band, float2(.18, .9), pixel, 31.7, middle);
    points += starLayer(q, 470, .05 + .22 * band, float2(.10, .45), pixel, 73.1, fine);
    float tint = hash(floor(q * 290) + 9.7);
    float3 colour = lerp(float3(.72, .855, 1), float3(1, .944, .82), tint);
    // Where the finer layers' cells are too small to draw, a wider layer stands in for them.
    float3 stars = lerp(field, points, coarse) * colour;
    return sky + clear * (stars * NightSky.x + dome.rgb * NightSky.y) * (1 - .91 * disc * Light.w);
}

float moonSurface(float3 ray)
{
    float3 across = normalize(float3(-Light.y, Light.x, 0));
    float2 q = float2(dot(ray, across), dot(ray, cross(Light.xyz, across))) * 64;
    float maria = noise(q * 2.7 + 12) * .69 + noise(q * 7.1 + 3) * .31;
    return lerp(.86, .61 + .18 * sqrt(saturate(1 - dot(q, q))) + .20 * maria, Moon.z);
}
#endif

float4 main(float2 pixel : VPOS) : COLOR0
{
    float2 plane = ((pixel + .5) * Screen.xy * float2(2, -2) + float2(-1, 1)) * Screen.zw;
    float3 ray = normalize(Ahead.xyz + plane.x * Right.xyz + plane.y * Up.xyz);
    float coverage = smoothstep(-.21, -.02, ray.z);
    clip(coverage - .001);

    float h = saturate(ray.z);
    float warmth = saturate(Phase.x + Phase.z);
#ifdef GWF_NIGHT
    float night = Phase.w;
#else
    float night = 0;
#endif
    float twilight = warmth * (1 - night);
    float localMix = Options.y;
    float towardLight = saturate(dot(ray, Light.xyz));

    float facing = saturate(.5 + .5 * dot(ray, Light.xyz) * Options.z);
    float3 duskAir = lerp(float3(.79, .48, .62), float3(1, .705, .45), facing);
    float3 horizon = lerp(HorizonColor.rgb, lerp(lerp(AirDay.rgb, duskAir, warmth * .88), AirNight.rgb, night), HorizonColor.w);
    horizon = lerp(horizon, PearlColor.rgb, PearlColor.w);
    horizon = lerp(horizon, LocalRim.rgb, LocalRim.w);

    float gradient = lerp(smoothstep(.015, .84, h), smoothstep(0, .54, h), night);
    float style = ZenithColor.w;
    float belt = 4 * gradient * (1 - gradient);
    float3 sky = lerp(horizon, ZenithColor.rgb, gradient);
    float3 apricot = lerp(float3(.65, .255, .536), float3(1, .476, .32), towardLight * towardLight * Light.w);
    sky = lerp(sky, apricot, style * twilight * belt * .54);
    sky += style * belt * BeltColor.rgb;
    sky += style * gradient * twilight * float3(.061, -.045, .077);
    sky += LampColor.rgb * (localMix * RegionRim.w * exp2(-h * 7.5) * LampColor.w) * (1 - saturate(sky));

    float d = 1 - towardLight;
    float disc = (1 - smoothstep(DiscInner, DiscOuter, d)) * smoothstep(-.0095, -.0065, ray.z);
    float halo = exp2(-d * 44) * .17 + exp2(-d * 620) * .32;
    float surface = .86;
#ifdef GWF_NIGHT
    [branch] if (Moon.z > 0 && d < DiscOuter) surface = moonSurface(ray);
    sky += float3(.56, .74, 1) * Moon.x * (.10 * exp2(-d * 115) + .14 * exp2(-d * 1300));
#endif
    float beam = SourceColor.w;
    sky += SourceColor.rgb * (halo * (1 - .5 * night) * (.37 + .63 * beam) + disc * surface * (.24 + .76 * beam)) * Light.w;

#ifdef GWF_NIGHT
    sky = applyStars(sky, ray, h, night, disc);
    [branch] if (AuroraState.x > 0 && h > .013 && h < .97) sky += auroraLight(ray, h) * (1 - saturate(sky)) * (1 - .89 * disc * Light.w);
#endif
#ifdef GWF_CLOUDS
    [branch] if (h > .003) sky = applyClouds(sky, ray, horizon, h, towardLight, d, warmth, night);
#endif

    float dither = (hash(pixel) - .5) * (1.0 / 255.0);
    return float4(saturate(sky) + dither, coverage);
}
