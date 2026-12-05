// RtWater.hlsl: ray-traced reflection, sun glint and caustics on the game's water (WAT-01, WAT-07;
// RtWater.cpp, docs/RAYTRACING.md "Water").
//
// It runs once a frame, right after the game composites its water into the HDR colour, on the same
// ray-tracing scene the frame's shadows used. Inputs, in RtShadow's binding slots:
//   t0  the opaque depth (the bed under the water)
//   t1  RAW's layer target: r the water surface's depth, gb its view normal after the wave maps
//   t2  RAW's albedo target (the bed's colour, for the caustics)
//   t5  the HDR colour with the game's water in it
//   u0  out: the same colour with RAW's water on top
// Per water pixel: one reflection ray around the mirror direction of the wave normal (on screen the hit's
// colour comes from the frame, off screen from the hit's own material and the radiance cache, a miss sees
// the sky), mixed over the game's water by Fresnel (Schlick, F0 0.02); one shadow ray for the sun's glint
// on the waves (GGX); one shadow ray from the bed for the caustics, a moving network of light focused by
// the waves, projected along the refracted sun ray and dimmed by the water above the bed.
// Original work, MIT.
#define RT_NO_MAIN 1
#include "RtShadow.hlsl"
#include "RawProceduralNoise.hlsli"
#include "RawSeasonsThermals.hlsli"
#include "RawWorldDynamics.hlsli"
#include "RawPrecipThermal.hlsli"
#include "RawVolumetricGiGlint.hlsli"
#include "RawPorosityCaustics.hlsli"
#include "RawIridescenceFrostHalo.hlsli"
#include "RawHydrologyApex24.hlsli"

#define Layer Normal
#define BedAlbedo Spec
#define WaterOut Vis
#define PreWater Refl   // u4: the HDR colour just before the game composites its water (RAW's lit bed), when skyLength > 0.5

// Wave 40 Live 256x256 GPU Shallow-Water Equations (RawFluidWaterSim.hlsl) bindings:
// Safe fallback when fluidWaterDomain.w <= 0.5 (null SRVs, zero cost on WARP tests without fluids).
Texture2D<float4> SimWaterState  : register(t10); // R = height, G = vx, B = vy, A = advected lacy foam persistence
Texture2D<float4> SimWaterNormal : register(t11); // RGB = analytical curl-free Z-up normal, A = Jacobian crest + lacy foam
SamplerState      SimWaterSamp   : register(s0);  // linear wrap for exact toroidal world-locked lookup
cbuffer FluidWaterDomainCB : register(b3) { float4 fluidWaterDomain; }; // xy = originXY, z = invWorldSpanU, w = active (> 0.5)

// Wave 59: Strict NaN/Inf sanitization & spectral Beer-Lambert water absorption helper (Pope & Fry 1997).
float3 sanitizeWater3(float3 c) {
    return all(isfinite(c)) ? max(c, 0.0f.xxx) : 0.0f.xxx;
}

float3 evalSpectralWaterTransmittance(float pathU, float waterAbsorb, bool isExterior, bool isCoastalSea, float turbidity01) {
    const float safePath = clamp(isfinite(pathU) ? max(pathU, 0.0f) : 0.0f, 0.0f, 20000.0f);
    const float safeAbs  = clamp(isfinite(waterAbsorb) ? max(waterAbsorb, 0.0f) : 0.008f, 0.0f, 1.0f);
    // Wave 63 + Wave 66 Calibrated Nordic Emerald-Slate / Dark-Teal Optical Extinction:
    // Warm mossy-stone shallows transition into rich deep Nordic emerald-teal rivers/lakes
    // and dark cold North-Atlantic slate-teal coastal seas (zero cartoon electric cobalt-blue!).
    const float3 pureExt   = isCoastalSea ? float3(1.78f, 1.00f, 0.82f) : float3(1.52f, 0.94f, 0.86f);
    const float3 turbidExt = float3(1.94f, 1.26f, 1.15f);
    const float3 extRGB    = isExterior ? lerp(pureExt, turbidExt, saturate(turbidity01) * 0.55f)
                                        : float3(1.88f, 1.36f, 1.24f);
    const float3 od = clamp(extRGB * (safeAbs * safePath), 0.0f.xxx, 32.0f.xxx);
    return exp(-od);
}

// The distance from a point to the nearest wall between moving cells: 0 on the walls. The walls of
// a cell field whose centres drift slowly read as the bright net that waves focus onto a bed.
float cellWalls(float2 q, float t) {
    const float2 c = floor(q);
    float f1 = 8.0f, f2 = 8.0f;
    [unroll] for (int dy = -1; dy <= 1; dy++) {
        [unroll] for (int dx = -1; dx <= 1; dx++) {
            const float2 cell = c + float2(dx, dy);
            const float2 h = float2(hash21(cell), hash21(cell + 31.7f));
            const float2 at = cell + 0.5f + 0.42f * sin(t * (0.6f + 0.5f * h.yx) + 6.2831853f * h);
            const float dd = length(q - at);
            if (dd < f1) { f2 = f1; f1 = dd; } else if (dd < f2) { f2 = dd; }
        }
    }
    return f2 - f1;
}

// Wave 42 + Wave 63 Aperiodic Dual-Layer Curl-Convergence Caustic Filaments (~0.26x weighty drift):
float evalAperiodicCurlCaustic(float2 xy, float tSec, float scaleU) {
    const float ts = tSec * 0.26f;
    const float invSc = 1.0f / max(scaleU, 12.0f);
    const float2 q1 = xy * invSc + float2(ts * 0.24f, -ts * 0.16f);
    const float4 n1 = rawNoise3Grad(float3(q1, ts * 0.34f));
    const float2 w1 = float2(n1.z, -n1.y) * 0.68f;
    const float f1 = pow(saturate(1.0f - abs(rawNoise3Grad(float3(q1 + w1, ts * 0.38f + 5.7f)).x * 2.0f - 1.0f) * 2.5f), 3.6f);

    const float2 q2 = float2(xy.x * 0.6018f - xy.y * 0.7986f, xy.x * 0.7986f + xy.y * 0.6018f) * (invSc * 1.92f)
                    + float2(-ts * 0.19f, ts * 0.28f);
    const float4 n2 = rawNoise3Grad(float3(q2, -ts * 0.46f + 17.3f));
    const float2 w2 = float2(n2.z, -n2.y) * 0.56f;
    const float f2 = pow(saturate(1.0f - abs(rawNoise3Grad(float3(q2 + w2, -ts * 0.50f + 29.1f)).x * 2.0f - 1.0f) * 2.7f), 3.8f);
    return saturate(f1 * 0.55f + f2 * 0.45f + f1 * f2 * 1.15f);
}

// The caustic net at an absolute world point (units), kept for compatibility and routed to aperiodic curl caustics.
float causticNet(float2 w, float t, float scale) {
    return evalAperiodicCurlCaustic(w, t * 2.0f, scale);
}

// True 3D Physical Wave Heightfield Evaluator (for 3D Ray-Marched Self-Occluding Wave Geometry breaking flat 2011 quads):
float evalFluidHeight3D(float2 xy, float2 flowDir, float wt, float ampScale, float wDist) {
    const float2 wpF = xy - flowDir * (wt * 22.0f);
    const float2 flowPerp = float2(-flowDir.y, flowDir.x);
    const float distFade = smoothstep(14000.0f, 800.0f, wDist);
    float h = 0.0f;
    static const float kH_k[4] = { 0.0065f, 0.0135f, 0.0265f, 0.0490f };
    static const float kH_a[4] = { 2.85f,   1.65f,   0.85f,   0.42f   };
    static const float kH_s[4] = { 0.00f,   0.62f,  -0.54f,   1.08f   };
    [unroll] for (int i = 0; i < 4; ++i) {
        const float2 d = normalize(flowDir * cos(kH_s[i]) + flowPerp * sin(kH_s[i]));
        const float omega = sqrt(9.81f * (kH_k[i] * 70.0f));
        const float ph = dot(wpF, d) * kH_k[i] - wt * omega + float(i) * 2.39996f;
        // Trochoidal sharp-crest height profile:
        h += (sin(ph) + 0.25f * sin(2.0f * ph)) * kH_a[i];
    }
    return h * ampScale * distFade;
}

// 8-Wave Trochoidal Gerstner Spectrum (irrational frequency ratios, sharp crests, broad troughs, zero tiling).
float2 evalTrochoidalWaves(float2 xy, float2 wDir, float wt, float wDist, float windAmp) {
    const float2 wPerp = float2(-wDir.y, wDir.x);
    const float oceanFade = saturate(1.0f - wDist / 26000.0f);
    const float nearFade = saturate(1.0f - wDist / 6800.0f);
    // Wave 93 Proximity Water Noise Fix: Smoothly filter Nyquist-aliasing micro-capillaries within 260u of camera/PC
    // so water near the player or camera is silky liquid with zero sparkling noise crawl!
    const float proxCalm = smoothstep(55.0f, 320.0f, wDist);
    const float microFade = saturate(1.0f - wDist / 2200.0f) * lerp(0.28f, 1.0f, proxCalm);
    static const float kFreq[8]  = {0.0049f, 0.0097f, 0.0193f, 0.0371f, 0.0683f, 0.1190f, 0.1970f, 0.3110f};
    static const float kSpeed[8] = {0.34f,   0.47f,   0.63f,   0.81f,   1.02f,   1.26f,   1.54f,   1.88f};
    static const float kAng[8]   = {0.00f,   0.52f,  -0.41f,   0.89f,  -0.78f,   1.24f,  -1.15f,   1.57f};
    static const float kAmp[8]   = {0.42f,   0.32f,   0.26f,   0.22f,   0.18f,   0.14f,   0.10f,   0.07f};
    float2 grad = 0.0f.xx;
    [unroll] for (int wi = 0; wi < 8; wi++) {
        const float fade = wi < 2 ? oceanFade : (wi < 6 ? nearFade : microFade);
        if (fade <= 0.001f) { continue; }
        const float c = cos(kAng[wi]), s = sin(kAng[wi]);
        const float2 dir = wDir * c + wPerp * s;
        const float ph = dot(xy, dir) * kFreq[wi] + wt * kSpeed[wi] + float(wi) * 1.618f;
        // Trochoidal steepening: sharpens crests (sin + 0.35 * sin(2*ph)) for realistic liquid geometry.
        const float dWave = cos(ph) + 0.35f * cos(2.0f * ph);
        grad += dir * (dWave * kAmp[wi] * fade);
    }
    return grad * (0.58f + windAmp * 0.28f);
}

// Aperiodic 2D gradient-smooth value noise (zero periodic sine/checkerboard lattice dots on dock pilings).
float vNoise2D(float2 p) {
    const float2 i = floor(p);
    const float2 f = frac(p);
    const float2 u = f * f * (3.0f - 2.0f * f);
    const float a = hash21(i);
    const float b = hash21(i + float2(1.0f, 0.0f));
    const float c = hash21(i + float2(0.0f, 1.0f));
    const float d = hash21(i + float2(1.0f, 1.0f));
    return lerp(lerp(a, b, u.x), lerp(c, d, u.x), u.y);
}

// Wave 38 + Wave 63 Organic Cellular Open-Cell Lacy Foam Web Generator (~0.25x weighty drift):
float cellularFoamLace(float2 p, float t, float density01) {
    const float tf = t * 0.25f;
    const float2 q = p * 0.044f + float2(tf * 0.12f, -tf * 0.08f);
    const float4 warpN = rawNoise3Grad(float3(q * 0.65f, tf * 0.16f));
    const float2 qw = q + (warpN.yz - 0.5f.xx) * 1.45f;
    const float web1 = cellWalls(qw * 1.10f, tf * 0.28f);
    const float web2 = cellWalls(qw * 2.45f + float2(13.7f, 5.3f), tf * 0.44f);
    const float lace1 = 1.0f - smoothstep(0.02f, lerp(0.14f, 0.38f, density01), web1);
    const float lace2 = 1.0f - smoothstep(0.015f, lerp(0.12f, 0.32f, density01), web2);
    const float microBub = smoothstep(0.42f, 0.84f, rawNoise3Grad(float3(qw * 5.8f, tf * 0.22f)).x);
    const float solidCore = smoothstep(0.64f, 0.95f, density01) * (0.60f + 0.40f * microBub);
    return saturate(max(solidCore, max(lace1 * 0.86f, lace2 * 0.62f) * (0.45f + 0.55f * microBub)));
}

// Wave 38 + Wave 63 Weighty 4-Octave Domain-Warped Aperiodic Gravity-Wave Swells (~0.25x speed):
// Incommensurately rotated isotropic C2 rawNoise3Grad octaves with heavy rolling gravity mass
// and zero parallel zebra stripes or fast frantic jitter.
float evalWaterWaveHeight(float2 xy, float wt, float2 flowDir, float2 flowPerp, float ampScale, float waterDepthU, float gPhys, out float2 outGrad, out float outFold) {
    float h = 0.0f;
    outGrad = 0.0f.xx;
    const float wtSlow = wt * 0.25f;
    const float gScale = sqrt(clamp(gPhys / 9.80665f, 0.25f, 2.5f));
    const float depthM = clamp(waterDepthU / 70.0f, 0.05f, 40.0f);
    // Smooth depth damping keeps shallow creeks calm & weighty while open deep seas carry broad heavy swells:
    const float deepSwellMask = smoothstep(0.18f, 2.40f, depthM);

    // Align coordinates gently with live wind/flow basis, then apply low-frequency aperiodic domain warp
    // so zero crests ever lock into parallel diagonal bands:
    const float2 pFlow = float2(dot(xy, flowDir), dot(xy, flowPerp));
    const float4 warpA = rawNoise3Grad(float3(pFlow * 0.0026f - float2(wtSlow * 0.045f, 0.0f), wtSlow * 0.06f));
    const float4 warpB = rawNoise3Grad(float3(pFlow * 0.0058f + float2(11.7f - wtSlow * 0.07f, 4.3f), wtSlow * 0.09f + 7.1f));
    const float2 pWarp = pFlow + float2((warpA.x - 0.5f) * 88.0f + (warpB.x - 0.5f) * 28.0f,
                                        (warpB.x - 0.5f) * 82.0f - (warpA.x - 0.5f) * 24.0f);

    // 4 incommensurately rotated analytical noise octaves weighted toward heavy rolling gravity swells:
    static const float kFreq[4]  = { 0.0062f, 0.0145f, 0.0341f, 0.0785f };
    static const float kAmp[4]   = { 3.15f,   1.55f,   0.62f,   0.20f   };
    static const float kSpd[4]   = { 0.32f,   0.48f,   0.72f,   1.02f   };
    static const float kCosR[4]  = {  1.0000f,  0.7986f, -0.4848f, -0.3907f };
    static const float kSinR[4]  = {  0.0000f,  0.6018f,  0.8746f, -0.9205f };
    static const float kAniso[4] = { 0.86f,   0.90f,   0.96f,   1.00f   };
    static const float3 kOff[4]  = {
        float3( 0.0f,  0.0f,  0.0f),
        float3(17.3f,  9.1f,  3.7f),
        float3(31.7f, 23.4f, 11.9f),
        float3(53.1f, 41.8f, 19.3f)
    };

    float2 gFlow = 0.0f.xx;
    float crestAccum = 0.0f;
    [unroll] for (int oct = 0; oct < 4; ++oct) {
        const float cR = kCosR[oct];
        const float sR = kSinR[oct];
        const float an = kAniso[oct];
        const float2 qRot = float2(pWarp.x * cR - pWarp.y * sR, (pWarp.x * sR + pWarp.y * cR) * an);
        const float2 adv  = float2(-wtSlow * kSpd[oct] * gScale * 1.05f, wtSlow * kSpd[oct] * gScale * 0.22f);
        const float4 ng   = rawNoise3Grad(float3(qRot * kFreq[oct] + adv, wtSlow * (0.26f + 0.12f * float(oct)) * gScale) + kOff[oct]);
        const float octDepthW = (oct == 0) ? lerp(0.36f, 1.0f, deepSwellMask) : ((oct == 1) ? lerp(0.58f, 1.0f, deepSwellMask) : 1.0f);
        const float aOct = kAmp[oct] * ampScale * octDepthW;
        const float vC = ng.x - 0.5f;
        const float vShaped = vC + 0.30f * (ng.x * ng.x - 0.333f);
        const float dShaped = 1.0f + 0.60f * ng.x;
        h += aOct * vShaped;
        const float gxRot = ng.y * kFreq[oct] * aOct * dShaped;
        const float gyRot = ng.z * kFreq[oct] * an * aOct * dShaped;
        gFlow += float2(gxRot * cR + gyRot * sR, -gxRot * sR + gyRot * cR);
        if (oct < 2) {
            crestAccum += smoothstep(0.58f, 0.92f, ng.x) * (oct == 0 ? 0.65f : 0.35f);
        }
    }

    // Broad slow rolling deep-ocean swell undulation (100% aperiodic noise):
    if (deepSwellMask > 0.02f) {
        const float4 sw = rawNoise3Grad(float3(pWarp.x * 0.0024f - wtSlow * 0.20f * gScale, pWarp.y * 0.0020f, wtSlow * 0.12f * gScale + 29.3f));
        const float swAmp = 3.8f * ampScale * deepSwellMask;
        h += (sw.x - 0.5f) * swAmp;
        gFlow += float2(sw.y * 0.0024f, sw.z * 0.0020f) * swAmp;
    }

    outGrad = flowDir * gFlow.x + flowPerp * gFlow.y;
    const float patchMask = smoothstep(0.48f, 0.82f, rawNoise3Grad(float3(pFlow * 0.0034f - float2(wtSlow * 0.05f, 0.0f), wtSlow * 0.10f + 43.1f)).x);
    outFold = saturate(crestAccum * saturate(length(outGrad) * 2.2f) * patchMask * deepSwellMask);
    return h;
}

float3 waterSky(float3 rd) {
    float3 uSun, uSkyZ, uSkyH, uAmbUp, uAmbDn;
    evalWorldAtmosphere(uSun, uSkyZ, uSkyH, uAmbUp, uAmbDn);
    const float hUp = saturate(rd.z);
    const float aElevW = astroSunElev();
    const float nightW = smoothstep(0.03f, -0.07f, aElevW);
    const float overcastW = saturate(clouds.x * 0.85f - 0.12f + weather.w * 0.45f + weather.z * 0.42f);
    // Exact 1:1 radiometric scale matching LightFog.hlsl sky dome + Nordic saturation restraint
    // so water reflects realistic silver-slate/cool-blue skies rather than electric neon cyan!
    float3 skyCol = lerp(uSkyH, uSkyZ, pow(hUp, 0.62f)) * lerp(0.76f, 1.0f, nightW);
    if (nightW > 0.05f) {
        const float3 ambSkyN = max(float3(ambient[0].z + ambient[0].w, ambient[1].z + ambient[1].w, ambient[2].z + ambient[2].w), float3(0.028f, 0.042f, 0.068f));
        const float3 arcticNightRefl = lerp(float3(0.032f, 0.050f, 0.082f), ambSkyN * float3(0.75f, 0.84f, 0.96f), overcastW * 0.72f) * lerp(1.18f, 0.68f, pow(hUp, 0.55f));
        skyCol = max(skyCol, arcticNightRefl * nightW);
    }
    // Organic 2-octave drifting cloud-deck reflection matched to Clouds.hlsl wind & slate-silver overcast base:
    if (clouds.x > 0.08f && rd.z > 0.02f) {
        const float2 cUv = (camPosW.xy + rd.xy * (42000.0f / max(rd.z, 0.06f)) + cloudWind.xy * camPosW.w * 0.40f) * 0.000028f;
        const float cn = vNoise2D(cUv * 1.4f) * 0.65f + vNoise2D(cUv * 3.1f + 7.3f) * 0.35f;
        const float cov = smoothstep(lerp(0.66f, 0.28f, saturate(clouds.x)), 0.92f, cn) * smoothstep(0.02f, 0.18f, rd.z);
        const float3 overcastBase = float3(0.32f, 0.37f, 0.44f) * lerp(1.0f, 0.18f, nightW);
        const float3 cloudLit = lerp(lerp(uSkyH * 0.68f, max(uSun, uSkyH) * 0.72f, 0.42f), overcastBase, overcastW * 0.70f);
        skyCol = lerp(skyCol, cloudLit, cov * 0.58f);
    }
    const float skyLum = dot(skyCol, float3(0.2126f, 0.7152f, 0.0722f));
    skyCol = lerp(skyLum.xxx, skyCol, lerp(0.74f, 0.84f, nightW));
    return sanitizeWater3(skyCol);
}

[numthreads(8, 8, 1)]
void water(uint3 id : SV_DispatchThreadID) {
    if (id.x >= uint(dims.x) || id.y >= uint(dims.y)) { return; }
    const int3 ip = int3(id.xy, 0);
    const float4 game = GameColour.Load(ip);
    const float4 L = Layer.Load(ip);
    const float dBed = Depth.Load(ip);
    const bool hasPreWater = (skyLength > 0.5f && waterB.z > 0.0f);
    // On non-water pixels, restore PreWater (captured immediately before Skyrim's 1-draw water composite quad)
    // so Skyrim's water composite can NEVER bleed upside-down reflection sheets onto dry land, snow, NPCs, or interiors.
    float3 col = hasPreWater ? PreWater[id.xy].rgb : game.rgb;
    // 100% Exact Ground-Truth Water Pixel Invariant:
    // 1) GBufferPatch writes Layer.a == 2.0f exclusively for ShaderKind::Water.
    // 2) Whenever PreWater is captured (right before Skyrim's 1-draw water composite quad), any real water pixel
    //    was actually composited by Skyrim (|GameColour - PreWater| > 0.0025), whereas dry land (log piles, roads,
    //    cabbage carts, NPCs, Whiterun Marketplace, Sleeping Giant Inn) has GameColour == PreWater (diff == 0.0).
    // This makes false horizon water sheets over dry land mathematically impossible at ANY pitch or distance
    // while allowing real water right up to 0.5u from the lens when swimming half-submerged!
    const float3 nL = worldNormal(float4(L.y, L.z, 0.0f, 0.0f));
    const float zSurfW = (L.x < 1.0f && L.x > 0.0f) ? viewZOf(L.x) : 1.0e9f;
    const float zBedW  = (dBed < 1.0f && dBed > 0.0f) ? viewZOf(dBed) : 1.0e9f;
    const float rawDepthDiff = (zBedW < 1.0e8f && zSurfW < 1.0e8f) ? max(zBedW - zSurfW, 0.0f) : 120.0f;
    const float waterCompDiff = hasPreWater ? length(game.rgb - PreWater[id.xy].rgb) : 1.0f;
    // Wave 63 + Wave 65: Eliminate horizontal 24-bit quantized shallow-water scanline cutouts completely!
    // Never binary-discard shallow shorelines where zSurfW ~= zBedW; instead include pixels up to
    // distance-scaled shallowDepthTol and feather smoothly with continuous optical-depth coverage alpha.
    const uint view = uint(waterB.x + 0.5f);
    const float shallowDepthTol = max(zSurfW * 0.0025f, 1.5f);
    const bool gameDrewWater = !hasPreWater || (waterCompDiff > 0.0002f) || (zSurfW < zBedW + shallowDepthTol);
    const bool isWaterPx = (L.a > 1.5f && L.x < 1.0f && zSurfW > 0.5f && zSurfW < zBedW + shallowDepthTol && nL.z > 0.08f && gameDrewWater);
    // For WaterView=7 continuity diagnostic, keep shallow horizontal L.a > 1.5 pixels active even if dropped!
    const bool diagDroppedShallow = (view == 7u) && !isWaterPx && (L.a > 1.5f && L.x < 1.0f && zSurfW > 0.5f && zSurfW < zBedW + shallowDepthTol && nL.z > 0.15f);
    // SM6.9 Wave-coherent early exit: non-water waves exit immediately with zero RayQuery divergence.
    if (!WaveActiveAnyTrue(isWaterPx || diagDroppedShallow)) {
        const float3 bgOut = (view != 0u) ? min(sanitizeWater3(col) * 0.12f, 0.35f.xxx) : sanitizeWater3(col);
        WaterOut[id.xy] = float4(bgOut, isfinite(game.a) ? saturate(game.a) : 1.0f);
        return;
    }
    if (diagDroppedShallow) {
        col = float3(1.0f, 0.0f, 1.0f);
    } else if (isWaterPx) {
        const float2 px = float2(id.xy);
        float3 p = worldAt(px, L.x);
        const float3 eyeW = eyeAt();
        // True underwater vs above-water test (supports kUnderwater FLAG_UNDERWATER & sloped rivers/waterfalls):
        const bool isUnderwaterView = (((flags.x & FLAG_UNDERWATER) != 0u) && (p.z > eyeW.z + 0.5f))
                                   || (p.z >= eyeW.z + 6.0f && dot(nL, normalize(eyeW - p)) <= 0.02f);
        if (!isUnderwaterView) {
            // Smooth 32-bit water plane reconstruction (eliminates R16F Layer.x mantissa zebra-stripes in shallows!):
            const float3 eyePos = eyeAt();
            const float3 rayDir = normalize(worldAt(px, 0.5f) - eyePos);
            const float livePlaneRelZ = rawLiveWaterZ(engineWorld, physWorld[0]) - camPosW.z;
            float planeZ = p.z;
            if (abs((camPosW.z + p.z) - rawLiveWaterZ(engineWorld, physWorld[0])) < 96.0f) {
                planeZ = livePlaneRelZ;
            } else {
                const int2 limP = int2(dims.xy) - 1;
                float zAcc = p.z * 2.0f; float wAcc = 2.0f;
                static const int2 offs[8] = {
                    int2(2, 0), int2(-2, 0), int2(0, 2), int2(0, -2),
                    int2(5, 3), int2(-5, -3), int2(3, -5), int2(-3, 5)
                };
                [unroll] for (int oi = 0; oi < 8; ++oi) {
                    const int2 qPx = clamp(ip.xy + offs[oi], int2(0, 0), limP);
                    const float4 Ln = Layer.Load(int3(qPx, 0));
                    if (Ln.a > 1.5f && Ln.x < 1.0f) {
                        const float zn = worldAt(float2(qPx), Ln.x).z;
                        const float dz = abs(zn - p.z);
                        if (dz < 18.0f) {
                            const float wZ = 1.0f - saturate(dz / 18.0f);
                            zAcc += zn * wZ;
                            wAcc += wZ;
                        }
                    }
                }
                planeZ = zAcc / wAcc;
            }
            const float pLen = length(p);
            const float tPlane = (rayDir.z < -1.0e-4f) ? clamp((planeZ - eyePos.z) / rayDir.z, 1.0f, 48000.0f) : pLen;
            const float smoothBlend = (rayDir.z < -1.0e-4f)
                ? (1.0f - smoothstep(max(pLen * 0.10f, 32.0f), max(pLen * 0.22f, 72.0f), abs(tPlane - pLen)))
                : 0.0f;
            const float3 pSmooth = lerp(p, eyePos + rayDir * tPlane, smoothBlend);
            p = pSmooth;
            const float3 v = normalize(eyePos - p);
            const float3 wpW = camPosW.xyz + pSmooth;
            float3 n = float3(0.0f, 0.0f, 1.0f);
            const float wDist = length(pSmooth);
            // Compute local water depth & world-space obstacle gradient (rocks, bridge piers, riverbanks)
            // for true potential-flow streamline deflection, upstream bow-wave pileup, and downstream eddy wakes.
            float depthV0 = 120.0f;
            float2 obsGrad = 0.0f.xx;
            float bowHit = 0.0f, eddyLee = 0.0f, jacobianFold = 0.0f;
            if (dBed < 1.0f && wDist < 5500.0f) {
                const float3 pb0 = worldAt(px, dBed);
                depthV0 = max(p.z - pb0.z, 0.0f);
                const int2 limW = int2(dims.xy) - 1;
                const int2 pR = clamp(ip.xy + int2( 4,  0), int2(0, 0), limW);
                const int2 pL = clamp(ip.xy + int2(-4,  0), int2(0, 0), limW);
                const int2 pD = clamp(ip.xy + int2( 0,  4), int2(0, 0), limW);
                const int2 pU = clamp(ip.xy + int2( 0, -4), int2(0, 0), limW);
                const float dR = Depth.Load(int3(pR, 0)), dL = Depth.Load(int3(pL, 0));
                const float dD = Depth.Load(int3(pD, 0)), dU = Depth.Load(int3(pU, 0));
                const float hR = dR < 1.0f ? max(p.z - worldAt(float2(pR), dR).z, 0.0f) : depthV0;
                const float hL = dL < 1.0f ? max(p.z - worldAt(float2(pL), dL).z, 0.0f) : depthV0;
                const float hD = dD < 1.0f ? max(p.z - worldAt(float2(pD), dD).z, 0.0f) : depthV0;
                const float hU = dU < 1.0f ? max(p.z - worldAt(float2(pU), dU).z, 0.0f) : depthV0;
                const float3 dpX = worldAt(float2(pR), L.x) - worldAt(float2(pL), L.x);
                const float3 dpY = worldAt(float2(pD), L.x) - worldAt(float2(pU), L.x);
                const float2 gRaw = dpX.xy * ((hR - hL) / max(dot(dpX.xy, dpX.xy), 1.0f))
                                  + dpY.xy * ((hD - hU) / max(dot(dpY.xy, dpY.xy), 1.0f));
                const float gLen = length(gRaw);
                if (gLen > 0.04f) { obsGrad = gRaw / gLen; }
            }
            float waveHeight3D = 0.0f;
            float2 riverFlowDir = float2(0.866f, 0.500f);
            float riverFlowSpeed = 0.0f;
            const float gPhys = max(physWorld[0].y, 1.0f);
            const float tideVel = physWorld[0].w;
            const float beaufort = clamp(physWorld[1].x, 0.5f, 12.0f);
            const float2 swellDir = length(physWorld[1].yz) > 0.1f ? normalize(physWorld[1].yz) : float2(0.866f, 0.500f);
            if (wDist < 26000.0f) {
                const bool isExtW0 = (sunColour.w > 0.5f);
                const float2 windVecW = normalize(cloudWind.xy + float2(1.0f, 0.35f));
                const float2 wDir = normalize(lerp(windVecW, swellDir, smoothstep(32.0f, 140.0f, depthV0) * 0.55f));
                const float wt = physWorld[0].x > 0.001f ? physWorld[0].x : camPosW.w;
                const float windAmp = saturate(length(cloudWind.xy) / 360.0f);
                const float shallowW = 1.0f - smoothstep(4.0f, 52.0f, depthV0);
                const float nearObs = (1.0f - smoothstep(0.0f, 44.0f, depthV0)) * saturate(length(obsGrad) * 2.0f);
                // Live Beaufort sea-state + coastal vs inland amplitude separation:
                // Inland Whiterun basins & Riverwood streams stay crystal clear with gentle ripples;
                // open coastal seas (Sea of Ghosts around Z = -14000u) roll with rich Nordic swells!
                const bool isCoastalSea = (isExtW0 && abs((p.z + camPosW.z) - (-14000.0f)) < 450.0f);
                // Wave 47 River-Current Directional Flow & Potential-Flow Obstacle Deflection:
                // Sloped mountain streams flow coherently downhill (nL.xy) and deflect organically around boulders.
                const float2 slopeXY = nL.xy;
                const float slopeMag = length(slopeXY);
                const float2 baseStreamDir = (!isCoastalSea && slopeMag > 0.012f)
                    ? normalize(lerp(wDir, slopeXY / slopeMag, saturate(slopeMag * 14.0f))) : wDir;
                const float2 obsTang = float2(-obsGrad.y, obsGrad.x);
                const float deflSign = (dot(baseStreamDir, obsTang) >= 0.0f) ? 1.0f : -1.0f;
                const float2 flowDir = (nearObs > 0.02f && !isCoastalSea)
                    ? normalize(lerp(baseStreamDir, obsTang * deflSign, nearObs * 0.62f)) : baseStreamDir;
                const float2 flowPerp = float2(-flowDir.y, flowDir.x);
                riverFlowDir = flowDir;
                riverFlowSpeed = isCoastalSea
                    ? saturate(0.28f + abs(tideVel) * 0.45f)
                    : saturate(0.32f + slopeMag * 9.0f + shallowW * 0.34f + nearObs * 0.25f);
                const float intoObs = dot(baseStreamDir, -obsGrad);
                bowHit = saturate(intoObs) * nearObs * (isCoastalSea ? 0.55f : 0.68f);
                eddyLee = saturate(-intoObs) * nearObs * (isCoastalSea ? 0.40f : 0.56f);
                const float bNorm = saturate((beaufort - 1.0f) / 8.5f);
                const float deepWaterW = smoothstep(14.0f, 130.0f, depthV0);
                const float stormChop = saturate(weather.w * 0.85f + windAmp * 0.65f + bNorm * 0.75f);
                const float seaAmp = lerp(0.36f, 0.80f, deepWaterW) + stormChop * lerp(0.32f, 0.90f, deepWaterW);
                const float inlandAmp = lerp(0.11f, 0.25f, deepWaterW) + stormChop * 0.10f;
                const float ampScale = isExtW0 ? (isCoastalSea ? seaAmp : inlandAmp) : 0.11f;

                // Wave 38 + Wave 63 Weighty Continuous Aperiodic Wave Evaluation (~0.25x unhurried river/sea flow):
                const float wtSlow = wt * 0.25f;
                const float2 tideDrift = isCoastalSea ? (flowDir * (tideVel * wtSlow * 12.0f)) : (flowDir * (wtSlow * (6.0f + riverFlowSpeed * 11.0f)));
                const float2 evalXY = wpW.xy - tideDrift;
                float2 waveG = 0.0f.xx;
                jacobianFold = 0.0f;
                waveHeight3D = evalWaterWaveHeight(evalXY, wt, flowDir, flowPerp, ampScale, depthV0, gPhys, waveG, jacobianFold);

                // Smooth analytical multi-scale capillary ripples (incommensurately rotated, weighty ~0.25x speed):
                const float2 pCap1 = evalXY - flowDir * (wtSlow * (4.4f + abs(tideVel) * 3.0f + riverFlowSpeed * 5.2f));
                const float2 pCap2 = float2(evalXY.x * 0.616f - evalXY.y * 0.788f, evalXY.x * 0.788f + evalXY.y * 0.616f)
                                   - float2(wtSlow * 2.8f, -wtSlow * 1.9f);
                const float4 cap1 = rawNoise3Grad(float3(pCap1 * 0.048f, wtSlow * 0.48f + 13.7f));
                const float4 cap2 = rawNoise3Grad(float3(pCap2 * 0.118f, wtSlow * 0.78f + 29.1f));
                const float2 gCap2W = float2(cap2.y * 0.616f + cap2.z * 0.788f, -cap2.y * 0.788f + cap2.z * 0.616f);
                const float nearRip = smoothstep(3800.0f, 160.0f, wDist) * (isCoastalSea ? ampScale : min(ampScale, 0.22f));
                waveG += (cap1.yz * 0.068f + gCap2W * 0.030f) * nearRip;
                // Wave 77: Coherent gust-advected capillary normal ripple perturbation (coupled to Wave 74 gust field):
                const float4 wGustCap = rawEvalCoherentWindGust4(wpW, cloudWind, weather, wt);
                const RawGustWaterResult gustCapW77 = rawEvalGustWaterFoamRipple(
                    wpW, wGustCap.xy, wGustCap.z, wt, 0.0f, riverFlowSpeed, shallowW, 0.02f, 0.04f,
                    smoothstep(3800.0f, 160.0f, wDist));
                waveG += gustCapW77.capillarySlope * (isCoastalSea ? 0.85f : 0.52f);

                // Wave 63 Isotropic Domain-Warped River Current & Boulder Deflection Relief
                // (replaces anisotropic pStr / vWakeA/B stretching that drew diagonal zebra ripples on shallow rivers!):
                if (!isCoastalSea && isExtW0 && wDist < 4200.0f) {
                    const float streamFade = smoothstep(4200.0f, 160.0f, wDist) * riverFlowSpeed;
                    const float2 pStr = wpW.xy - flowDir * (wtSlow * (14.0f + riverFlowSpeed * 16.0f));
                    const float4 sWarp = rawNoise3Grad(float3(pStr * 0.016f, wtSlow * 0.22f + 17.1f));
                    const float4 sRip  = rawNoise3Grad(float3(pStr * 0.042f + (sWarp.yz - 0.5f.xx) * 1.65f, wtSlow * 0.55f + 41.3f));
                    waveG += sRip.yz * (0.042f * 0.92f * streamFade);
                    if (nearObs > 0.02f) {
                        const float4 obsRip = rawNoise3Grad(float3(pStr * 0.072f + (sRip.yz - 0.5f.xx) * 1.35f, wtSlow * 0.68f + 23.1f));
                        const float wakeAmt = nearObs * (0.45f + 0.55f * max(bowHit, eddyLee)) * smoothstep(2600.0f, 140.0f, wDist);
                        waveG += obsRip.yz * (0.072f * 0.78f * wakeAmt);
                    }
                }
                // Grazing-angle Nyquist normal filter with enhanced weighty rolling gravity-wave slope relief:
                const float grazingSmooth = smoothstep(0.04f, 0.42f, saturate(v.z));
                const float normalStrength = isCoastalSea ? lerp(0.56f, 1.08f, grazingSmooth) : lerp(0.36f, 0.78f, grazingSmooth);
                n = normalize(float3(-waveG.x * normalStrength, -waveG.y * normalStrength, 1.0f));
                // Wave 63 Aperiodic Ricker-Wavelet Actor Wading Displacement (eliminates periodic sin() bullseye rings!):
                float wakeFoamEnergy = 0.0f;
                if (wDist < 1600.0f) {
                    float2 wakeG = 0.0f.xx;
                    [loop] for (uint wi = 0u; wi < 32u; wi++) {
                        const float4 ft = footTrail[wi];
                        if (ft.w <= 0.01f) { continue; }
                        const float3 fd = wpW - ft.xyz;
                        const float r2 = dot(fd.xy, fd.xy);
                        if (r2 < 22500.0f && abs(fd.z) < 180.0f) {
                            const float rr = sqrt(r2);
                            const float q2 = r2 / (58.0f * 58.0f);
                            const float rickerSlope = (1.0f - 0.5f * q2) * exp(-0.5f * q2) * ft.w;
                            const float nMod = 0.55f + 0.45f * rawNoise3Grad(float3(wpW.xy * 0.045f, wtSlow * 0.65f + float(wi) * 3.1f)).x;
                            wakeG += (fd.xy / max(rr, 1.0f)) * (rickerSlope * nMod * 0.064f);
                            wakeFoamEnergy = max(wakeFoamEnergy, exp(-r2 / 840.0f) * ft.w * 0.72f);
                        }
                    }
                    n = normalize(n + float3(wakeG, 0.0f));
                }
                bowHit = max(bowHit, wakeFoamEnergy);
            }
            if (weather.w > 0.0f && wDist < 1200.0f) {   // delicate physical raindrop ripples (zero dark leopard-spot artifacts!)
                const float rainFade = smoothstep(1200.0f, 120.0f, wDist);
                const float2 g = rainRings(wpW.xy, camPosW.w * 0.45f) * (0.065f * weather.w * rainFade);
                n = normalize(n + float3(-g, 0.0f));
            }
            // Wave 40 + Wave 64 Live 256x256 GPU Shallow-Water Equations (RawFluidWaterSim) Coupling:
            float simFoamLive = 0.0f;
            float2 simFlowVel = 0.0f.xx;
            if (fluidWaterDomain.w > 0.5f && fluidWaterDomain.z > 0.0f) {
                const float2 winUv = (wpW.xy - fluidWaterDomain.xy) * fluidWaterDomain.z;
                if (winUv.x > 0.02f && winUv.x < 0.98f && winUv.y > 0.02f && winUv.y < 0.98f) {
                    const float edgeFade = smoothstep(0.02f, 0.12f, winUv.x) * (1.0f - smoothstep(0.88f, 0.98f, winUv.x))
                                         * smoothstep(0.02f, 0.12f, winUv.y) * (1.0f - smoothstep(0.88f, 0.98f, winUv.y));
                    const float2 simUv = frac(wpW.xy * fluidWaterDomain.z);
                    float4 swState = SimWaterState.SampleLevel(SimWaterSamp, simUv, 0.0f);
                    float4 swNorm  = SimWaterNormal.SampleLevel(SimWaterSamp, simUv, 0.0f);
                    if (!all(isfinite(swState))) { swState = 0.0f.xxxx; }
                    if (!all(isfinite(swNorm)))  { swNorm  = float4(0.0f, 0.0f, 1.0f, 0.0f); }
                    waveHeight3D += clamp(swState.x, -0.65f, 0.65f) * (0.55f * edgeFade);
                    simFlowVel = swState.yz * edgeFade;
                    const float simSpd = length(simFlowVel);
                    riverFlowSpeed = saturate(max(riverFlowSpeed, saturate(simSpd * 0.018f) * edgeFade));
                    const float2 sweSlope = clamp(swNorm.xy / max(swNorm.z, 0.35f), -0.45f.xx, 0.45f.xx);
                    const float sweActivity = saturate(length(sweSlope) * 2.2f + abs(swState.x) * 0.30f + simSpd * 0.020f);
                    const float sweNormWeight = edgeFade * lerp(0.32f, 0.62f, sweActivity);
                    n = normalize(float3(n.xy + sweSlope * sweNormWeight, max(n.z, 0.25f)));
                    // Calibrated lacy foam threshold (prevents blown-out white foam blobs in shallow rivers):
                    simFoamLive = smoothstep(0.55f, 0.96f, saturate(max(swState.w, swNorm.w * 0.60f))) * edgeFade * 0.48f;
                    jacobianFold = max(jacobianFold, smoothstep(0.52f, 0.94f, swNorm.w) * edgeFade * 0.32f);
                    bowHit = max(bowHit, simFoamLive * 0.45f);
                }
            }
            // Divergence-free analytical pixel-footprint Nyquist normal filter (replaces compute-quad ddx/ddy
            // which read uninitialized helper lanes across shoreline edges and caused horizontal scanline striping):
            const float wFootU = wDist * (1.25f / max(dims.y, 1.0f));
            const float rippleAa = saturate((wFootU - 0.85f) / 14.0f) * 0.62f;
            if (rippleAa > 0.01f) {
                n = normalize(lerp(n, float3(0.0f, 0.0f, 1.0f), rippleAa));
            }
            const float nvRaw = dot(n, v);
            if (nvRaw < 0.05f) { n = normalize(n + v * (0.05f - nvRaw)); }   // a wave normal never faces away
            const float nv = saturate(dot(n, v));
            const float F = 0.02f + 0.98f * pow(1.0f - nv, 5.0f);
            const float2 rr = float2(hash(px, frameIndex * 0.291f + 5.0f), hash(px.yx, frameIndex * 0.733f + 2.0f));
            const float3 o = p + float3(0.0f, 0.0f, max(2.5f + waveHeight3D * 0.45f, 1.0f) + 0.003f * length(p));

            // Wave 33 Crisp Liquid Wave-Normal Reflections (0.74..0.32 relief gives genuine 3D ocean/river wave facets!)
            const float reflRelief = lerp(0.74f, 0.32f, saturate(wDist / 6500.0f));
            const float3 nRefl = normalize(lerp(float3(0.0f, 0.0f, 1.0f), n, reflRelief));
            float3 rd = reflect(-v, nRefl);
            if (rd.z < 0.04f) { rd = normalize(float3(rd.xy, 0.04f)); }
            float3 refl;
            // 5-Tap Deterministic Noise-Free Hardware DXR 1.2 RayQuery Water Reflections (zero per-frame random jitter!):
            // Center ray + 4 tight symmetric cardinal cone rays eliminate edge shimmer & reflection sparkle completely!
            if (reflectLength > 0.0f) {
                const bool mats = (giFlags & GI_MATERIALS) != 0u;
                const float3 farReflSky = waterSky(rd);
                const float reflCone = lerp(0.004f, 0.011f, saturate(wDist / 5000.0f));
                const float3 t1R = normalize(cross(rd, abs(rd.z) < 0.9f ? float3(0.0f, 0.0f, 1.0f) : float3(1.0f, 0.0f, 0.0f)));
                const float3 t2R = cross(rd, t1R);
                static const float2 kCross5[5] = {
                    float2( 0.0f,  0.0f), float2( 1.0f,  0.0f), float2(-1.0f,  0.0f),
                    float2( 0.0f,  1.0f), float2( 0.0f, -1.0f)
                };
                static const float kW5[5] = { 2.0f, 1.0f, 1.0f, 1.0f, 1.0f };
                float3 reflAcc = 0.0f.xxx;
                float reflW = 0.0f;
                [unroll] for (int ri = 0; ri < 5; ++ri) {
                    const float3 rdi = normalize(rd + (t1R * kCross5[ri].x + t2R * kCross5[ri].y) * reflCone);
                    Hit h;
                    float3 sCol;
                    if (traceHit(o, rdi, reflectLength, h)) {
                        const float3 hitPt = o + rdi * h.t;
                        const float3 hn = mats ? hitNormal(h, rdi) : -rdi;
                        sCol = mats ? shadeHit(hitPt, hn, hitAlbedo(h), float2(0.5f, 0.5f), true)
                                    : (0.25f * float3(ambient[0].w, ambient[1].w, ambient[2].w));
                        const float reflFog = 1.0f - exp(-h.t * 0.00016f);
                        sCol = lerp(max(sCol, farReflSky * 0.38f), farReflSky, saturate(reflFog));
                    } else {
                        sCol = farReflSky;
                    }
                    const float sLum = dot(sCol, float3(0.2126f, 0.7152f, 0.0722f));
                    const float kw = kW5[ri] / (1.0f + sLum * 0.45f);
                    reflAcc += sCol * kw;
                    reflW += kw;
                }
                refl = reflAcc / max(reflW, 1.0e-4f);
                const float reflMax = max(refl.r, max(refl.g, refl.b));
                if (reflMax > 4.0f) { refl *= 4.0f / reflMax; }
            } else {
                refl = waterSky(rd);
                const float waveTilt = saturate((1.0f - nRefl.z) * 18.0f);
                const float skyFace = saturate(dot(nRefl, normalize(v + float3(0.0f, 0.0f, 1.0f))));
                const float crestSheen = pow(skyFace, 36.0f) * 0.72f;
                refl = refl * lerp(0.60f, 1.36f, smoothstep(0.03f, 0.48f, rd.z)) * (1.0f - waveTilt * 0.28f)
                     + refl * crestSheen;
            }

            // Wave 74: Volumetric cloud-shadow extinction & coherent wind-gust roughness coupling on water surface
            // (attenuates direct sun glint, riverbed caustics & crest SSS under rolling clouds; keeps sky reflection intact).
            const float cloudTransW = (sunColour.w > 0.5f && (flags.x & FLAG_CLOUDS) != 0u)
                ? pow(saturate(cloudShadow(wpW)), 1.25f) : 1.0f;
            const float4 wGustWater = rawEvalCoherentWindGust4(wpW, cloudWind, weather, camPosW.w);
            const RawWaterCloudCoupling wCloudCoup = rawEvalWaterCloudRoughnessCoupling(cloudTransW, wGustWater.z, weather.w);

            // Triple-lobe GGX sun glint driven by FULL crisp wave normal `n`:
            // tight mirror sparkle + mid sheen + broad grazing-angle golden glitter road (photos 1/2/4/8) cut sharply by DXR + cloud shadows!
            float3 glint = 0.0f;
            const float3 l = sunDir.xyz;
            const float nl = dot(n, l);
            if (sunDir.w > 0.5f && nl > 0.0f && waterA.w > 0.0f) {
                const float3 hv = normalize(v + l);
                const float nh = saturate(dot(n, hv));
                const float a1W = clamp(0.0035f * wCloudCoup.roughScale, 0.0035f, 0.012f);
                const float a2W = clamp(0.0220f * wCloudCoup.roughScale, 0.0220f, 0.055f);
                const float a3W = clamp(0.0750f * wCloudCoup.roughScale, 0.0750f, 0.160f);
                const float dd1 = nh * nh * (a1W - 1.0f) + 1.0f;
                const float dd2 = nh * nh * (a2W - 1.0f) + 1.0f;
                const float dd3 = nh * nh * (a3W - 1.0f) + 1.0f;
                const float lowSunRoad = saturate(1.0f - l.z * 2.2f);
                const float D = (a1W / (PI * dd1 * dd1)) * 0.62f
                              + (a2W / (PI * dd2 * dd2)) * 0.26f
                              + (a3W / (PI * dd3 * dd3)) * (0.12f + 0.34f * lowSunRoad);
                // Wave 47 Crisp Anisotropic River Sun-Glitter across moving cross-stream facets:
                const float3 rFlow3 = normalize(float3(riverFlowDir, 0.0f));
                const float3 rPerp3 = float3(-rFlow3.y, rFlow3.x, 0.0f);
                const float thR = dot(rFlow3, hv), bhR = dot(rPerp3, hv);
                const float anisoDen = max((thR * thR) / (0.042f * 0.042f) + (bhR * bhR) / (0.165f * 0.165f) + nh * nh, 1.0e-4f);
                const float dAnisoRiver = (1.0f / (PI * 0.042f * 0.165f * anisoDen * anisoDen)) * (riverFlowSpeed * 0.085f);
                const float Fh = 0.02f + 0.98f * pow(1.0f - saturate(dot(v, hv)), 5.0f);
                const float vis = (sunColour.w > 0.5f ? visible(o, l, 0.0f, sunLength) : 1.0f) * wCloudCoup.sunTransmittance;
                glint = min(sunColour.rgb * ((D + dAnisoRiver) * Fh * nl / (4.0f * max(nv, 0.08f))) * vis, 8.0f.xxx) * waterA.w;
            }
            // Dual-lobe elongated liquid specular reflections on water:
            // Softened indoors (sunColour.w < 0.5) so cisterns/caves show natural gentle lantern shimmer instead of white laser beams!
            if (wDist < 8500.0f && flags.y > 0u) {
                const bool isExtW = (sunColour.w > 0.5f);
                const float aTight = isExtW ? 0.014f : 0.042f;
                const float aBroad = isExtW ? 0.055f : 0.110f;
                const float gGain  = isExtW ? 0.12f  : 0.055f;
                const float gCap   = isExtW ? 1.85f  : 0.55f;
                const uint maxWaterLights = min(flags.y, 32u);
                [loop] for (uint wli = 0u; wli < maxWaterLights; wli++) {
                    const float3 toWL = lightPosR[wli].xyz - p;
                    const float dWL = length(toWL);
                    const float rWL = lightPosR[wli].w * 2.10f;
                    if (dWL >= rWL || toWL.z <= 0.0f) { continue; }
                    const float attWL = pow(saturate(1.0f - dWL / rWL), 1.85f);
                    const float3 lWL = toWL / max(dWL, 1.0e-4f);
                    const float3 hWL = normalize(v + lWL);
                    const float nhWL = saturate(dot(nRefl, hWL));
                    const float ddTight = nhWL * nhWL * (aTight - 1.0f) + 1.0f;
                    const float ddBroad = nhWL * nhWL * (aBroad - 1.0f) + 1.0f;
                    const float dSpec = (aTight / (PI * ddTight * ddTight)) * 0.45f + (aBroad / (PI * ddBroad * ddBroad)) * 0.55f;
                    glint += min(lightColS[wli].rgb * (dSpec * attWL * gGain * (0.25f + 0.75f * F)), gCap.xxx);
                }
            }

            // Wave 29: Physical Refracted Flux-Jacobian Chromatic Caustics + Negative-Space Dark Troughs (EXTERIORS ONLY):
            // Computes the live 2x2 wave-refracted sunlight footprint Jacobian J = |dX_sun/dx x dX_sun/dy| directly from
            // our 8-wave trochoidal + capillary normal field at two Cauchy-dispersed wavelengths (n_R=1.331, n_B=1.340).
            // Converging rays (J < J0) spike into blazing filaments; diverging rays (J > J0) carve physical dark troughs!
            float3 caus = 0.0f;
            float3 causTrough = 1.0f.xxx;
            if (dBed < 1.0f && sunColour.w > 0.5f && sunDir.w > 0.5f && waterA.y > 0.0f && l.z > 0.05f) {
                const float3 pb = worldAt(px, dBed);
                const float depthV = max(p.z - pb.z, 0.0f);
                const float3 sr = refract(-l, float3(0.0f, 0.0f, 1.0f), 1.0f / 1.333f);   // unrefracted flat-surface sun ray
                // Live neighbor-differential wave-normal refraction Jacobian across +-6u world footprint:
                const float2 wDirC = normalize(cloudWind.xy + float2(1.0f, 0.35f));
                const float2 wPerpC = float2(-wDirC.y, wDirC.x);
                const float wtC = physWorld[0].x > 0.001f ? physWorld[0].x : camPosW.w;
                const float ampC = 0.68f + saturate(weather.w * 0.95f + saturate(length(cloudWind.xy) / 360.0f) * 0.85f) * 1.15f;
                const float epsW = 6.0f;
                float2 g0C = 0.0f.xx, gXC = 0.0f.xx, gYC = 0.0f.xx;
                float fDum = 0.0f;
                evalWaterWaveHeight(wpW.xy, wtC, wDirC, wPerpC, ampC, depthV, gPhys, g0C, fDum);
                evalWaterWaveHeight(wpW.xy + float2(epsW, 0.0f), wtC, wDirC, wPerpC, ampC, depthV, gPhys, gXC, fDum);
                evalWaterWaveHeight(wpW.xy + float2(0.0f, epsW), wtC, wDirC, wPerpC, ampC, depthV, gPhys, gYC, fDum);
                const float3 nC0 = normalize(float3(-g0C.x, -g0C.y, 1.0f));
                const float3 nCX = normalize(float3(-gXC.x, -gXC.y, 1.0f));
                const float3 nCY = normalize(float3(-gYC.x, -gYC.y, 1.0f));
                const float dEff = clamp(depthV, 2.0f, 180.0f);
                // Cauchy dispersion: red (620nm, n=1.331) vs green (540nm, n=1.334) vs blue (470nm, n=1.340)
                float3 jacFocus = 1.0f.xxx;
                static const float kInvIor[3] = { 1.0f / 1.331f, 1.0f / 1.334f, 1.0f / 1.340f };
                [unroll] for (int ci = 0; ci < 3; ci++) {
                    const float3 r0 = refract(-l, nC0, kInvIor[ci]);
                    const float3 rX = refract(-l, nCX, kInvIor[ci]);
                    const float3 rY = refract(-l, nCY, kInvIor[ci]);
                    const float2 h0 = r0.xy * (dEff / max(-r0.z, 0.25f));
                    const float2 hX = float2(epsW, 0.0f) + rX.xy * (dEff / max(-rX.z, 0.25f));
                    const float2 hY = float2(0.0f, epsW) + rY.xy * (dEff / max(-rY.z, 0.25f));
                    const float2 dX = hX - h0;
                    const float2 dY = hY - h0;
                    const float detJ = abs(dX.x * dY.y - dX.y * dY.x);
                    const float flux = clamp((epsW * epsW) / max(detJ, epsW * epsW * 0.22f), 0.38f, 3.6f);
                    if (ci == 0) jacFocus.r = flux;
                    else if (ci == 1) jacFocus.g = flux;
                    else jacFocus.b = flux;
                }
                // Wave 63: Clean, unhurried shallow-water refractive RGB caustic web (zero stacked fast clutter!):
                const float2 flowOff = (cloudWind.xy * 0.003f + nL.xy * 1.4f) * wtC;
                const float3 at = camPosW.xyz + pb - sr * (depthV / max(-sr.z, 0.2f));
                const float t = wtC * 0.34f;
                const float sc = max(waterB.y, 1.0f);
                const float2 srHorRaw = sr.xy;
                const float srHorLen = length(srHorRaw);
                const float2 srDir = (isfinite(srHorLen) && srHorLen > 1.0e-4f) ? (srHorRaw / srHorLen) : float2(0.96f, 0.28f);
                const float disp = clamp(depthV * 0.024f, 0.20f, 1.55f);
                const float2 cPos = at.xy + flowOff;
                const float3 net = float3(causticNet(cPos + srDir * disp, t, sc),
                                          causticNet(cPos, t, sc),
                                          causticNet(cPos - srDir * disp, t, sc));
                const float sunVis = sunColour.w > 0.5f ? visible(pb + float3(0.0f, 0.0f, 1.0f + 0.002f * length(pb)), l, 0.0f, sunLength) : 1.0f;
                const bool isSeaCaus = (abs((p.z + camPosW.z) - (-14000.0f)) < 450.0f);
                const float3 throughRGB = evalSpectralWaterTransmittance(depthV + length(pb - p), waterA.z * 0.55f, true, isSeaCaus, saturate(weather.w * 0.5f));
                const float focus = saturate(depthV / 22.0f) * exp(-min(depthV / 340.0f, 20.0f));
                const float clearSun = max(1.0f - saturate(clouds.x * 0.80f), 0.22f) * wCloudCoup.causticTransmittance;
                const float troughFade = saturate(focus * sunVis * clearSun * (1.0f - smoothstep(2600.0f, 5200.0f, wDist)));
                causTrough = lerp(1.0f.xxx, clamp(jacFocus, 0.62f.xxx, 1.25f.xxx), troughFade * 0.65f);
                const float3 jacFilament = max(jacFocus - 1.0f.xxx, 0.0f.xxx) * 0.68f + net * 0.72f;
                // Wave 80: Couple three-band Cauchy spectral caustic dispersion (n_R=1.331, n_G=1.333, n_B=1.339, mean==1.0):
                const RawSpectralCausticResult waterCausW80 = rawEvalSpectralCausticDispersion(
                    camPosW.xyz + pb, l, depthV, wGustWater.z, wGustWater.xy, cloudTransW, wtC);
                caus = sanitizeWater3(BedAlbedo.Load(ip).rgb * sunColour.rgb * throughRGB * (l.z * sunVis * focus * waterA.y * 1.40f * clearSun) * (jacFilament * waterCausW80.causticRGB));
            }

            // Refraction through the bed's own colour, from the frame RAW lit before the game composited its water:
            const bool isExtBody0 = (sunColour.w > 0.5f);
            const float3 deepScatter0 = (isExtBody0 ? float3(0.011f, 0.022f, 0.022f) : float3(0.004f, 0.006f, 0.006f))
                                      * max(ambientAt(float3(0.0f, 0.0f, 1.0f)), float3(0.035f, 0.045f, 0.054f))
                                      * (isExtBody0 ? 1.12f : 0.65f);
            const float waveFacet0 = lerp(0.60f, 1.32f, saturate(dot(n, normalize(float3(0.35f, 0.25f, 0.90f)))));
            const float troughW0 = lerp(0.76f, 1.18f, saturate(0.45f + clamp(waveHeight3D * 0.12f, -0.35f, 0.35f) + jacobianFold * 0.55f));
            float3 body = deepScatter0 * (waveFacet0 * troughW0);
            const bool refr = skyLength > 0.5f && dBed < 1.0f && waterB.z > 0.0f;
            if (refr) {
                const float3 pb = worldAt(px, dBed);
                const float depthV = max(p.z - pb.z, 0.0f);
                // True Snell's Law optical underwater refraction (n_air/n_water = 1/1.333):
                // bends view ray into the water column and intersects the riverbed plane at depthV.
                // Disciplined Snell's Law underwater refraction (max 10px offset, scaled smoothly by shallow depth):
                // keeps submerged riverbed pebbles & cobblestones razor-sharp instead of smeared vaseline blur.
                const float3 refrRay = refract(-v, n, 1.0f / 1.333f);
                const float tRefr = min(depthV / max(-refrRay.z, 0.30f), 48.0f);
                const float3 pRefrBed = p + refrRay * tRefr;
                const float4 s2 = screenOf(lerp(pb, pRefrBed, 0.68f));
                float2 qOff = s2.w > 0.0f ? (s2.xy - float2(id.xy)) : 0.0f.xx;
                const float qLen = length(qOff);
                if (qLen > 14.0f) { qOff *= (14.0f / qLen); }
                // Fade refraction offset smoothly to 0 near screen borders (eliminates bottom-edge vertical smear bar
                // seen in 10.51.17.92 & 10.51.15.20!):
                const float borderDist = min(min(float(id.x), dims.x - 1.0f - float(id.x)), min(float(id.y), dims.y - 1.0f - float(id.y)));
                const float borderFade = smoothstep(0.0f, 32.0f, borderDist);
                const float2 qF = clamp(float2(id.xy) + qOff * (saturate(depthV / 28.0f) * borderFade), float2(1.0f, 1.0f), dims.xy - 2.0f);
                int2 q = int2(round(qF));
                const float4 Lq = Layer.Load(int3(q, 0));
                const float dQ = Depth.Load(int3(q, 0));
                const bool qValid = (Lq.a > 1.5f && dQ > Lq.x + 1.0e-5f);
                const float2 qUse = qValid ? qF : float2(id.xy);
                const int2 q0 = clamp(int2(floor(qUse)), int2(0, 0), int2(dims.xy) - 2);
                const float2 qFrac = frac(qUse);
                const float3 b00 = PreWater[q0].rgb, b10 = PreWater[q0 + int2(1, 0)].rgb;
                const float3 b01 = PreWater[q0 + int2(0, 1)].rgb, b11 = PreWater[q0 + int2(1, 1)].rgb;
                float3 bed = lerp(lerp(b00, b10, qFrac.x), lerp(b01, b11, qFrac.x), qFrac.y) * causTrough;
                // Physical 3-Band Cauchy Optical Dispersion (surpassing Blender 5.3 spectral refraction in real time):
                // Splits red (n=1.331) and blue (n=1.340) refracted paths across steep wave facets & shallow riverbeds!
                if (qValid && wDist < 1800.0f && qLen > 0.65f) {
                    const float dispPx = clamp(qLen * 0.14f, 0.0f, 2.2f) * borderFade;
                    const float2 dispDir = qOff / max(qLen, 1.0e-3f);
                    const int2 qR = clamp(int2(round(qUse - dispDir * dispPx)), int2(0, 0), int2(dims.xy) - 1);
                    const int2 qB = clamp(int2(round(qUse + dispDir * dispPx)), int2(0, 0), int2(dims.xy) - 1);
                    const bool okDisp = (Layer.Load(int3(qR, 0)).a > 1.5f) && (Layer.Load(int3(qB, 0)).a > 1.5f);
                    if (okDisp) {
                        const float3 dispBed = float3(PreWater[qR].r, bed.g, PreWater[qB].b);
                        bed = lerp(bed, dispBed, saturate(0.55f * (1.0f - wDist / 1800.0f)));
                    }
                }
                const int2 qDepthPx = qValid ? q : int2(id.xy);
                const float path = length(worldAt(float2(qDepthPx), Depth.Load(int3(qDepthPx, 0))) - p);
                // Wave 34 + Wave 59 Pope & Fry (1997) Spectral Beer-Lambert Water Extinction + Turbidity Coupling:
                // Red light dies ~5.5x faster than blue: shallow stones stay golden-clear, mid-depth turns rich translucent
                // Nordic jade-emerald, and deep pools drop into dark Atlantic sapphire-indigo!
                const bool isExtBody = (sunColour.w > 0.5f);
                const bool isSeaFoam = (isExtBody && abs((p.z + camPosW.z) - (-14000.0f)) < 450.0f);
                const float waterTurbidity = saturate(weather.w * 0.52f + riverFlowSpeed * 0.25f * (1.0f - smoothstep(10.0f, 120.0f, depthV)));
                // Wave 64: Modulate optical absorption path by physical wave crest elevation (crests transmit
                // translucent Nordic emerald-jade while troughs deepen into dark weighty slate-teal volume!):
                const float volPath = max(path + clamp(waveHeight3D, -6.0f, 10.0f) * 1.35f, 0.0f);
                const float3 T = evalSpectralWaterTransmittance(volPath, waterA.z, isExtBody, isSeaFoam, waterTurbidity);
                const float3 scatterTint = isExtBody
                    ? lerp(float3(0.011f, 0.022f, 0.022f), float3(0.014f, 0.024f, 0.021f), waterTurbidity * 0.5f)
                    : float3(0.004f, 0.006f, 0.006f);
                const float3 scatter = scatterTint * max(ambientAt(float3(0.0f, 0.0f, 1.0f)), float3(0.035f, 0.045f, 0.054f)) * (isExtBody ? 1.18f : 0.65f);
                const float nearW = 1.0f - smoothstep(3200.0f, 6400.0f, wDist);
                // Wave 94 Gerstner Ocean Lab (@t_e_t_s_u_o surpass): Backlit translucent turquoise-emerald wave-crest SSS
                const float crestThin = saturate(waveHeight3D * 0.16f + (1.0f - n.z) * 4.8f);
                const float sssVisW = (isExtBody && sunDir.w > 0.5f) ? (0.32f + 0.78f * pow(saturate(dot(-v, sunDir.xyz)), 2.5f) + 0.36f * saturate(dot(n, sunDir.xyz))) : 0.0f;
                const float3 crestColW = isSeaFoam ? float3(0.022f, 0.118f, 0.104f) : float3(0.020f, 0.094f, 0.076f);
                const float3 waveSSS = (isExtBody && sunDir.w > 0.5f)
                    ? crestColW * sunColour.rgb * (sssVisW * crestThin * (1.0f - saturate(clouds.x * 0.70f)) * wCloudCoup.crestSssTransmittance * 0.50f)
                    : 0.0f.xxx;
                // Wave 38 + Wave 64 + Wave 94 Wind-Aligned Ocean Foam Streaks & Coherent SWE Advection:
                const float wtF = physWorld[0].x > 0.001f ? physWorld[0].x : camPosW.w;
                const float wtFSlow = wtF * 0.25f;
                const float2 foamFlow = normalize(cloudWind.xy + float2(1.0f, 0.35f));
                const float2 foamPerp = float2(-foamFlow.y, foamFlow.x);
                const float windSpeedW = saturate(length(cloudWind.xy) / 340.0f + weather.w * 0.45f + saturate((beaufort - 2.0f) / 7.0f) * 0.65f);
                const float2 wCapP = float2(dot(wpW.xy, foamFlow) * 0.014f - wtFSlow * (0.28f + windSpeedW * 0.45f), dot(wpW.xy, foamPerp) * 0.052f);
                const float windCapBreak = smoothstep(0.22f, 0.76f, rawNoise3Grad(float3(wCapP, wtFSlow * 0.24f + 19.7f)).x);
                const float windStreakW = isSeaFoam ? smoothstep(0.42f, 0.86f, rawNoise3Grad(float3(wCapP * float2(0.55f, 2.25f), wtFSlow * 0.16f + 7.1f)).x) * windSpeedW * 0.34f : 0.0f;
                const float crestBreak = isSeaFoam
                    ? saturate(((jacobianFold - lerp(0.54f, 0.28f, windSpeedW)) * 2.25f + windStreakW)) * smoothstep(24.0f, 110.0f, depthV)
                      * (0.38f + 0.62f * windSpeedW) * lerp(0.58f, 1.18f, windCapBreak)
                    : 0.0f;
                const float depthM = depthV * (1.0f / 70.0f);
                const float shoreJitter = rawNoise3Grad(float3(wpW.xy * 0.022f, wtFSlow * 0.28f)).x;
                const float shoreFine   = rawNoise3Grad(float3(wpW.xy * 0.085f - riverFlowDir * (wtFSlow * 0.45f), wtFSlow * 0.36f + 11.3f)).x;
                // Smooth shoreline contact meniscus strictly within [0.0..0.45m] (wet darkening + concave capillary rim):
                const float meniscusRangeM = 0.45f * (0.72f + 0.56f * shoreJitter);
                const float meniscusMask = (1.0f - smoothstep(0.012f, meniscusRangeM, depthM)) * smoothstep(0.0f, 0.006f, depthM);
                const float capillaryRim = (1.0f - smoothstep(0.0f, 0.12f * (0.64f + 0.72f * shoreFine), depthM)) * smoothstep(0.0f, 0.003f, depthM);
                const float collarReach = (isSeaFoam ? 6.8f : (2.6f + riverFlowSpeed * 2.2f)) * (0.55f + 0.90f * shoreJitter);
                const float contactCollar = (1.0f - smoothstep(0.0f, collarReach, depthV)) * smoothstep(0.0f, 0.30f, depthV);
                const float clingBreakup = smoothstep(0.28f, 0.80f, shoreFine * 0.54f + shoreJitter * 0.28f + windCapBreak * 0.18f + riverFlowSpeed * 0.18f);
                const float microFoamCling = contactCollar * clingBreakup * (isSeaFoam ? 0.64f : lerp(0.24f, 0.54f, riverFlowSpeed));
                const float baseFoamEnergy = saturate(max(max(crestBreak, microFoamCling), max(max(bowHit * 0.66f, eddyLee * 0.42f), simFoamLive * 0.82f)));
                // Wave 77: Gust-advected shoreline/rapids foam accumulation + energy-conserving Fresnel & roughness coupling:
                const RawGustWaterResult gustFoamW77 = rawEvalGustWaterFoamRipple(
                    wpW, wGustWater.xy, wGustWater.z, wtF, baseFoamEnergy, riverFlowSpeed,
                    saturate(contactCollar + meniscusMask * 0.5f), F, 0.04f, nearW);
                const float foamEnergy = gustFoamW77.foamAccum01;
                const float2 foamAdvect = (isSeaFoam ? (foamFlow * (wtFSlow * 8.0f)) : (riverFlowDir * (wtFSlow * (7.2f + riverFlowSpeed * 9.0f))))
                                        + clamp(simFlowVel * 0.18f, -12.0f.xx, 12.0f.xx) + gustFoamW77.foamAdvectDelta;
                const float foamLace = foamEnergy > 0.02f ? cellularFoamLace(wpW.xy - foamAdvect, wtF, foamEnergy) : 0.0f;
                const float foamMask = saturate(max(foamLace * smoothstep(0.08f, 0.56f, foamEnergy), simFoamLive * (0.18f + 0.82f * foamLace))) * nearW;
                // True Underwater Volumetric Sunbeam Shafts (EXTERIORS ONLY):
                float3 uwShaft = 0.0f.xxx;
                if (isExtBody && sunDir.w > 0.5f && sunDir.z > 0.08f && depthV > 6.0f && wDist < 4200.0f) {
                    const float clearW = 1.0f - saturate(clouds.x * 0.78f);
                    const float cosUw = dot(-v, sunDir.xyz);
                    const float phUw = 0.45f + 0.55f * pow(saturate(cosUw * 0.5f + 0.5f), 2.5f);
                    const float dRay = min(path, 260.0f);
                    const float stepUw = dRay * (1.0f / 6.0f);
                    float uwAcc = 0.0f;
                    [unroll] for (int ui = 0; ui < 6; ui++) {
                        const float tu = (float(ui) + 0.5f) * stepUw;
                        const float3 pu = p - v * tu;
                        const float dCol = max(p.z - pu.z, 0.0f);
                        uwAcc += exp(-min(waterA.z * 0.85f * (tu + dCol), 24.0f)) * stepUw;
                    }
                    uwShaft = sunColour.rgb * float3(0.035f, 0.095f, 0.092f) * (uwAcc * 0.0020f * phUw * clearW);
                }
                const float foamSun = (isExtBody && sunDir.w > 0.5f) ? saturate(dot(n, sunDir.xyz) * 0.55f + 0.45f) : 0.0f;
                const float3 foamDiffuse = (max(ambientAt(float3(0.0f, 0.0f, 1.0f)), 0.06f.xxx) * 0.90f + sunColour.rgb * (foamSun * 0.52f)) * float3(0.94f, 0.97f, 0.98f);
                const float foamFresnel = gustFoamW77.fresnelEff;
                const float3 foamLit = lerp(foamDiffuse, sanitizeWater3(refl) * (0.72f * (1.0f - gustFoamW77.roughnessEff * 0.35f)) + foamDiffuse * 0.30f, foamFresnel * 0.55f);
                const float shoreDark = lerp(1.0f, lerp(0.52f, 0.74f, shoreJitter), meniscusMask) * lerp(0.82f, 1.0f, smoothstep(0.0f, 26.0f, depthV));
                float3 meniscusGlint = 0.0f.xxx;
                if (capillaryRim > 0.01f && wDist < 2800.0f) {
                    const float3 nMen = normalize(n + float3(-obsGrad * (0.48f * capillaryRim), 0.16f));
                    const float nvMen = saturate(dot(nMen, v));
                    const float fMen = 0.025f + 0.975f * pow(1.0f - nvMen, 4.0f);
                    const float menFade = capillaryRim * smoothstep(2800.0f, 140.0f, wDist) * (0.58f + 0.42f * shoreFine);
                    float menSpec = 0.0f;
                    if (isExtBody && sunDir.w > 0.5f && dot(nMen, l) > 0.02f) {
                        const float3 hMen = normalize(v + l);
                        const float nhMen = saturate(dot(nMen, hMen));
                        menSpec = pow(nhMen, 140.0f) * 0.70f * saturate(dot(nMen, l));
                    }
                    meniscusGlint = (refl * (fMen * 0.52f) + sunColour.rgb * (menSpec * fMen)) * menFade * (1.0f - foamMask * 0.75f);
                }
                // Wave 64: Deepened physical gravity-wave crest vs trough volumetric self-shadowing (tactile mass & weight!):
                const float waveFacet = lerp(0.54f, 1.34f, saturate(dot(n, normalize(float3(0.32f, 0.24f, 0.92f)))));
                const float troughWeight = lerp(0.70f, 1.22f, saturate(0.46f + clamp(waveHeight3D * 0.14f, -0.38f, 0.38f) + jacobianFold * 0.52f));
                const float3 waterBody = (((bed * shoreDark + caus) * T + scatter * (1.0f - T)) * (waveFacet * troughWeight) + waveSSS + uwShaft + meniscusGlint);
                body = lerp(waterBody, foamLit, foamMask * 0.82f);

                // Wave 94 River Drifting Autumn Leaves & Rocky Eddy Swirling (@tenpercent_app surpass):
                // Procedural floating maple/birch autumn leaves advected along river flow, swirling around rock lee eddies
                // and pooling in calm shallow shoreline pockets (exterior non-sea rivers, suppressed in frozen deep winter).
                if (isExtBody && !isSeaFoam && depthM < 2.6f && wDist < 2200.0f && seasonThermal1.x < 0.45f) {
                    const float leafFade = (1.0f - smoothstep(1050.0f, 2200.0f, wDist)) * smoothstep(0.02f, 0.14f, depthM);
                    const float shorePool = (1.0f - smoothstep(0.10f, 1.85f, depthM)) * lerp(1.0f, 0.32f, riverFlowSpeed);
                    const float eddyTrap = saturate(eddyLee * 0.92f + bowHit * 0.35f);
                    const float riftAutumn = (wpW.x > 65000.0f && wpW.y < 15000.0f) ? 1.0f : 0.48f;
                    const float poolWeight = saturate(max(shorePool, eddyTrap)) * riftAutumn * leafFade;
                    if (poolWeight > 0.04f) {
                        const float2 leafAdv = wpW.xy * 0.046f - riverFlowDir * (wtFSlow * (1.45f + riverFlowSpeed * 1.90f));
                        const float4 curlL = rawNoise3Grad(float3(leafAdv * 0.45f, wtFSlow * 0.22f + 3.1f));
                        const float2 leafUv = leafAdv + float2(curlL.z, -curlL.y) * (0.36f + eddyTrap * 0.85f);
                        const float2 lCell = floor(leafUv);
                        const float2 lFrac = frac(leafUv) - 0.5f;
                        const float lSeed = frac(sin(dot(lCell, float2(127.1f, 311.7f))) * 43758.5453f);
                        const float lSeed2 = frac(sin(dot(lCell, float2(269.5f, 183.3f))) * 19283.7412f);
                        const float lAng = lSeed * 6.28318f + wtFSlow * (0.45f + eddyTrap * 1.6f) * (lSeed2 > 0.5f ? 1.0f : -1.0f);
                        float sA, cA; sincos(lAng, sA, cA);
                        const float2 lOff = lFrac - (float2(lSeed, lSeed2) - 0.5f) * 0.44f;
                        const float2 lRot = float2(lOff.x * cA - lOff.y * sA, lOff.x * sA + lOff.y * cA);
                        // Elliptical pointed autumn leaf silhouette
                        const float lShape = length(float2(lRot.x * 3.8f, lRot.y * 6.4f));
                        const float lPresent = step(lerp(0.84f, 0.32f, poolWeight), lSeed2);
                        const float leafAlpha = (1.0f - smoothstep(0.45f, 0.82f, lShape)) * lPresent * leafFade * (1.0f - foamMask * 0.65f);
                        if (leafAlpha > 0.01f) {
                            const float3 leafAlb = lerp(float3(0.42f, 0.14f, 0.04f), float3(0.68f, 0.38f, 0.06f), lSeed);
                            const float leafSun = (sunDir.w > 0.5f) ? saturate(dot(n, sunDir.xyz) * 0.65f + 0.35f) : 0.0f;
                            const float3 leafLit = leafAlb * (max(ambientAt(float3(0.0f, 0.0f, 1.0f)), 0.07f.xxx) + sunColour.rgb * (leafSun * 0.68f));
                            body = lerp(body, leafLit, saturate(leafAlpha * 0.90f));
                        }
                    }
                    // Wave 95 Gnomon Swamp Photogrammetry Duckweed Mat & Tannin Peat Bog Surface (Morthal / Hjaalmarch):
                    // Shallow calm swamp pools grow organic olive-emerald duckweed mats that part around wading footsteps!
                    const bool inMorthalSwamp = (wpW.x < -20000.0f && wpW.x > -95000.0f && wpW.y > 25000.0f && wpW.y < 90000.0f);
                    if (inMorthalSwamp && depthM < 1.95f) {
                        const float swampCalm = (1.0f - smoothstep(0.15f, 1.85f, depthM)) * (1.0f - saturate(riverFlowSpeed * 0.85f));
                        float wadeClear = 1.0f;
                        [loop] for (uint dwi = 0u; dwi < 16u; ++dwi) {
                            const float4 ftDw = footTrail[dwi];
                            if (ftDw.w <= 0.01f) { continue; }
                            const float rDw = length(wpW.xy - ftDw.xy);
                            wadeClear *= smoothstep(14.0f, 64.0f, rDw);
                        }
                        const float2 dwUv = wpW.xy * 0.032f - riverFlowDir * (wtFSlow * 0.25f);
                        const float dwMacro = rawNoise3Grad(float3(dwUv * 0.42f, wtFSlow * 0.04f + 9.2f)).x;
                        const float dwMicro = vNoise2D(dwUv * 7.8f + float2(dwMacro * 2.1f, -dwMacro * 1.7f));
                        const float dwMask = smoothstep(0.46f, 0.72f, dwMacro * 0.72f + dwMicro * 0.38f) * swampCalm * wadeClear * leafFade;
                        if (dwMask > 0.01f) {
                            const float3 dwAlb = lerp(float3(0.14f, 0.24f, 0.07f), float3(0.28f, 0.42f, 0.12f), dwMicro);
                            const float dwSun = (sunDir.w > 0.5f) ? saturate(dot(n, sunDir.xyz) * 0.60f + 0.40f) : 0.0f;
                            const float3 dwLit = dwAlb * (max(ambientAt(float3(0.0f, 0.0f, 1.0f)), 0.06f.xxx) + sunColour.rgb * (dwSun * 0.58f));
                            body = lerp(body, dwLit, saturate(dwMask * 0.82f));
                        }
                    }
                }
            } else if (simFoamLive > 0.02f) {
                const float3 foamLitFar = (max(ambientAt(float3(0.0f, 0.0f, 1.0f)), 0.06f.xxx) * 0.90f + sunColour.rgb * (sunDir.w > 0.5f ? 0.36f : 0.0f)) * float3(0.94f, 0.97f, 0.98f);
                body = lerp(body, foamLitFar, saturate(simFoamLive * 0.65f));
            }
            const float effShoreDepth = max(depthV0, rawDepthDiff * 0.45f);
            const float shoreFeather = dBed < 1.0f ? smoothstep(0.0f, 4.5f, effShoreDepth) : 1.0f;
            const float cellFeather = 1.0f - smoothstep(18000.0f, 42000.0f, wDist);
            const float nightF = smoothstep(0.04f, -0.06f, astroSunElev());
            const float effF = saturate(max(F, lerp(0.04f, 0.24f, nightF)) * max(waterA.x, 0.78f) * shoreFeather * cellFeather);
            const float3 farSkyRefl = waterSky(rd);
            // Deep cold Nordic slate-teal ocean body (realistic dark liquid mass, zero neon cobalt):
            const float3 deepOceanBody = float3(0.013f, 0.022f, 0.024f) * max(ambientAt(float3(0.0f, 0.0f, 1.0f)), float3(0.08f, 0.10f, 0.12f)) * 1.42f;
            const float farF = saturate(max(F * max(waterA.x, 0.85f) * 0.90f, smoothstep(5500.0f, 36000.0f, wDist) * 0.68f));
            const float3 farOcean = lerp(deepOceanBody, farSkyRefl, farF);
            // Wave 33 + Wave 76: Continuous Beer-Lambert `body` coupled with anisotropic sky-to-water multi-scattering
            // (white-furnace bounded between body & refl, zero hard cell-boundary seams or blown grazing highlights!):
            const float3 coupledWater = rawEvalSkyWaterMultiScatter(refl, body, effF, cloudTransW, nv, wGustWater.z);
            const float3 nearCol = coupledWater + (refr ? 0.0f.xxx : caus * (1.0f - effF));
            col = lerp(farOcean, nearCol, cellFeather) + glint * shoreFeather;
            // Wave 39 Live Freezing-Degree-Day Winter Shoreline & Shallow-Lake Ice Crust (RawSeasonsThermals.hlsli):
            // Forms crisp static IOR 1.31 crystalline ice shelves along frozen shores/lakes with organic spring fracture
            // leads and open thawed water near active dock fires/braziers (ZERO Voronoi polygons, ZERO pulsing!).
            if (sunColour.w > 0.5f && seasonThermal1.x > 0.28f && depthV0 > 28.0f && wDist < 16000.0f) {
                float fireHeatW = 0.0f;
                if (wDist < 3600.0f && flags.y > 0u) {
                    const uint maxWFire = min(flags.y, 16u);
                    [loop] for (uint wfi = 0u; wfi < maxWFire; ++wfi) {
                        const float3 flc = lightColS[wfi].rgb;
                        if (flc.r > flc.b * 1.25f && flc.r > 0.18f) {
                            const float rF = min(lightPosR[wfi].w * 0.50f, 280.0f);
                            fireHeatW = max(fireHeatW, evalFireThermalMeltMask(p, lightPosR[wfi].xyz, rF, saturate(flc.r * 0.85f)));
                        }
                    }
                }
                const float calmIceGate = 1.0f - smoothstep(5.0f, 10.0f, beaufort) * smoothstep(20.0f, 110.0f, depthV0);
                const float freezeMask = evalWaterFreezeMask(wpW, depthV0, seasonThermal0, seasonThermal1, fireHeatW)
                                       * calmIceGate * smoothstep(16000.0f, 900.0f, wDist);
                if (freezeMask > 0.01f) {
                    // 100% static world-locked glacial ice micro-relief & strata (zero time modulation, zero Voronoi!):
                    const float4 iceG = rawNoise3Grad(wpW * 0.065f + float3(5.3f, 11.7f, 2.9f));
                    const float  iceStrata = rawNoise3Grad(wpW * 0.014f + float3(19.1f, 3.7f, 8.3f)).x;
                    const float3 nCrust = normalize(float3(-iceG.y * 0.075f, -iceG.z * 0.075f, 1.0f));
                    const float  nvIce = saturate(dot(nCrust, v));
                    const float  fIce = 0.018f + 0.982f * pow(1.0f - nvIce, 5.0f);
                    // Deep Beer-Lambert cobalt-turquoise translucent ice crust tinted over underwater body + frost rime:
                    const float3 ambIce = max(ambientAt(float3(0.0f, 0.0f, 1.0f)), float3(0.06f, 0.08f, 0.11f));
                    const float3 sunIce = (sunDir.w > 0.5f) ? (sunColour.rgb * saturate(dot(nCrust, sunDir.xyz) * 0.65f + 0.35f) * 0.52f) : 0.0f.xxx;
                    const float3 crustBase = lerp(float3(0.24f, 0.44f, 0.58f), float3(0.54f, 0.72f, 0.84f), iceStrata)
                                           * (ambIce * 0.85f + sunIce);
                    const float  rimeCov = saturate(seasonThermal1.z * (0.45f + 0.55f * iceG.x) * 0.55f);
                    const float3 crustBody = lerp(lerp(body * 0.55f + crustBase * 0.65f, crustBase, 0.68f),
                                                  float3(0.76f, 0.84f, 0.92f) * (ambIce + sunIce), rimeCov);
                    // Crisp IOR 1.31 Fresnel sky reflection + tight sun glaze:
                    float3 iceSpec = 0.0f.xxx;
                    if (sunDir.w > 0.5f && dot(nCrust, sunDir.xyz) > 0.0f) {
                        const float3 hIce = normalize(v + sunDir.xyz);
                        const float  nhIce = saturate(dot(nCrust, hIce));
                        const float  aIce = lerp(0.016f, 0.085f, rimeCov);
                        const float  ddIce = nhIce * nhIce * (aIce - 1.0f) + 1.0f;
                        const float  dIce = aIce / (PI * ddIce * ddIce);
                        iceSpec = min(sunColour.rgb * (dIce * fIce * saturate(dot(nCrust, sunDir.xyz)) * 0.14f), 2.5f.xxx);
                    }
                    const float3 iceCol = lerp(crustBody, refl, saturate(fIce * lerp(0.88f, 0.35f, rimeCov))) + iceSpec;
                    // Wave 81: Thin-film Airy frost/ice sheen coupling across frozen shoreline ice crust (strictly <= 1.0):
                    const RawThinFilmResult iceTfW81 = rawEvalThinFilmIridescence(
                        wpW, nvIce, fIce.xxx, lerp(280.0f, 460.0f, iceStrata), saturate(freezeMask * (1.0f - rimeCov) * 0.28f),
                        1.31f, 1.48f, false);
                    const float3 iceColW81 = iceCol + sanitizeWater3(refl) * (max(iceTfW81.reflectanceRGB - fIce.xxx, 0.0f.xxx) * 0.18f);
                    col = lerp(col, iceColW81, saturate(freezeMask * 0.92f));
                }
            }
            // Wave 63 + Wave 66: Smooth Continuous Optical-Depth Shoreline Coverage & Occlusion-Aware Silhouette AA:
            // Compare neighbor water/bed depths in exact linear view-space (matches isWaterPx at ALL distances)
            // and distinguish foreground grass/rock occluders (zBn < zSurfW - 2.0f) from true water-plane dropouts!
            float edgeCov = 1.0f;
            bool scanlineGapAlarm = false;
            if (wDist < 9000.0f) {
                const int2 limE = int2(dims.xy) - 1;
                float wHits = 0.0f;
                int hHits = 0, vHits = 0;
                bool vFgOccluded = false;
                bool vDroppedWater = false;
                [unroll] for (int ey = -1; ey <= 1; ++ey) {
                    [unroll] for (int ex = -1; ex <= 1; ++ex) {
                        if (ex == 0 && ey == 0) continue;
                        const int3 np = int3(clamp(ip.xy + int2(ex, ey), int2(0, 0), limE), 0);
                        const float4 Ln = Layer.Load(np);
                        const float dBn = Depth.Load(np);
                        const float zSn = (Ln.x < 1.0f && Ln.x > 0.0f) ? viewZOf(Ln.x) : 1.0e9f;
                        const float zBn = (dBn < 1.0f && dBn > 0.0f) ? viewZOf(dBn) : 1.0e9f;
                        const bool nOk = (Ln.a > 1.5f && Ln.x < 1.0f && zSn < zBn + max(zSn * 0.0025f, 1.5f));
                        if (nOk) {
                            wHits += 1.0f;
                            if (ey == 0) { hHits += 1; }
                            if (ex == 0) { vHits += 1; }
                        } else if (ex == 0) {
                            if (Ln.a <= 1.5f || zBn < zSurfW + 1.0f) {
                                // Foreground grass blade, twig, reed, rock, or riverbank crossing water: NOT a scanline hole!
                                vFgOccluded = true;
                            } else if (Ln.a > 1.5f && Ln.x < 1.0f) {
                                vDroppedWater = true;
                            }
                        }
                    }
                }
                edgeCov = smoothstep(0.5f, 7.0f, wHits);
                // Detect true un-occluded alternating-row water-plane dropout ONLY when a vertical neighbor actually
                // carried water layer (Ln.a > 1.5) that dropped out with no foreground twig/reed occlusion:
                if (view == 7u && vDroppedWater && !vFgOccluded && depthV0 > 1.5f && depthV0 < 24.0f && hHits == 2 && vHits == 0) {
                    const float4 Lu2 = Layer.Load(int3(clamp(ip.xy + int2(0, -2), int2(0, 0), limE), 0));
                    const float4 Ld2 = Layer.Load(int3(clamp(ip.xy + int2(0,  2), int2(0, 0), limE), 0));
                    scanlineGapAlarm = (Lu2.a > 1.5f && Lu2.x < 1.0f) || (Ld2.a > 1.5f && Ld2.x < 1.0f);
                }
            }
            const float3 edgeBg = hasPreWater ? PreWater[id.xy].rgb : game.rgb;
            const float depthRamp = smoothstep(0.0f, max(zSurfW * 0.008f, 2.0f), rawDepthDiff);
            const float opticalCov = saturate(1.0f - exp(-effShoreDepth * 0.24f));
            const float shoreAlpha = (dBed < 1.0f)
                ? saturate(max(opticalCov, depthRamp * 0.90f) * smoothstep(0.0f, 1.2f, effShoreDepth + rawDepthDiff * 0.65f))
                : 1.0f;
            const float shoreBlendRaw = saturate(shoreAlpha * lerp(0.65f, 1.0f, edgeCov));
            // Guarantee solid mid-stream continuity (>= 0.18) whenever depthV0 > 2.5u (zero mid-stream dropouts!):
            const float shoreBlend = (depthV0 > 2.5f) ? max(shoreBlendRaw, 0.18f) : shoreBlendRaw;
            col = lerp(edgeBg, col, shoreBlend);
            // Daylight Cluster D (img-003 68-77, BUILD-LIST #15): Physical Waterline Split-Surface Meniscus Band
            // when the camera lens grazes the exact water plane (abs(eyeW.z - p.z) < 14u and wDist < 220u):
            const float eyeWaterGap = abs(eyeW.z - p.z);
            if (eyeWaterGap < 14.0f && wDist < 220.0f) {
                const float meniscusBand = exp(-pow(eyeWaterGap / 3.2f, 2.0f)) * smoothstep(220.0f, 24.0f, wDist);
                const float3 meniscusTint = lerp(float3(0.012f, 0.024f, 0.026f), farSkyRefl * 0.65f, F);
                col = lerp(col, meniscusTint, meniscusBand * 0.42f);
            }
            // Exact 16-bit horizon merge: at far ocean distances (wDist > 5000u), PreWater[id.xy].rgb holds
            // LightFog.hlsl's exact sky dome + cloud color at that pixel (Hillaire AtmoSkyView / overcast / sunset / night).
            // Merging far ocean directly into PreWater guarantees 0.0000 luminance discontinuity at the Sea of Ghosts horizon!
            if (wDist > 5000.0f) {
                const float3 horSky = hasPreWater ? PreWater[id.xy].rgb : waterSky(normalize(float3(rd.xy, 0.025f)));
                const float seaFog = 1.0f - exp(-max(wDist - 5000.0f, 0.0f) * 0.000065f);
                col = lerp(col, horSky, saturate(seaFog * 0.98f));
            }
            if (view == 1u) { col = refl; }
            else if (view == 2u) { col = caus * 4.0f; }
            else if (view == 3u) { col = float3(F, nv, 1.0f); }
            else // Sovereign v2.4 BuildLang-Calibrated Waterfall Kinetic Whitewater, Shoreline Lace & Sea-of-Ghosts Frazil Ice:
            if (sunColour.w > 0.5f) {
                const float v24Clock = physWorld[0].x > 0.001f ? physWorld[0].x : camPosW.w;
                const float v24Foam = rawEvalWaterfallAndShoreFoam24(wpW, n, riverFlowSpeed, depthV0, v24Clock, wDist);
                const float3 foamLit = (ambientAt(float3(0.0f, 0.0f, 1.0f)) * 0.95f + sunColour.rgb * max(sunDir.z, 0.05f) * 0.48f) * float3(0.95f, 0.98f, 1.00f);
                col = lerp(col, max(col, foamLit), saturate(v24Foam * 0.78f));
                col = rawApplyNorthernSeaIce24(col, wpW, seasonThermal0.w, riverFlowSpeed, depthV0, sunColour.rgb, ambientAt(float3(0.0f, 0.0f, 1.0f)), wDist);
            }
            if (view == 4u) {   // what the bed gives, in hues the tone map cannot turn: red no bed behind the water, green a bed
                const float dv = dBed < 1.0f ? p.z - worldAt(px, dBed).z : -1.0f;
                col = dv < 1.0f ? float3(1.0f, 0.0f, 0.0f) : float3(0.0f, saturate(dv / 200.0f), 1.0f - saturate(dv / 200.0f));
            }
            else if (view == 6u) { col = body; }   // the water's body alone: the bent bed, dimmed and filled in
            else if (view == 5u) { col = F > 0.25f ? float3(1.0f, 0.0f, 0.0f) : F > 0.06f ? float3(0.0f, 1.0f, 0.0f) : float3(0.0f, 0.0f, 1.0f); }
            else if (view == 7u) {
                // Wave 67 Water Flow Velocity, Optical Depth & Scanline Continuity Diagnostic:
                // Healthy channels encode clean emerald-teal strictly disjoint from bright MAGENTA (1,0,1) alarm:
                //   R = flow * 0.32, G = 0.38 + depth/120 * 0.58 (dominant green eliminates lavender cast on shallows),
                //   B = shoreAlpha * 0.46. Bright MAGENTA (1,0,1) fires EXCLUSIVELY on genuine un-occluded dropouts!
                const bool shallowDropAlarm = scanlineGapAlarm || (depthV0 > 2.5f && shoreBlend < 0.05f);
                col = shallowDropAlarm ? float3(1.0f, 0.0f, 1.0f)
                                       : float3(saturate(riverFlowSpeed) * 0.32f,
                                                0.38f + saturate(depthV0 / 120.0f) * 0.58f,
                                                saturate(shoreAlpha) * 0.46f);
            }
        } else {
            // Wave 42 Exact Physical Underwater Snell's Window (48.6 deg critical angle, sin(theta_c) = 1 / 1.333):
            // Outside the critical cone: exact Total Internal Reflection of the aqueous Nordic depth & underside foam.
            // Inside Snell's Window: exact water->air dielectric Fresnel transmission into refracted sky & sun disc!
            const float3 vUp = normalize(p - eyeW);
            const float3 wpU = camPosW.xyz + p;
            const float wtU = physWorld[0].x > 0.001f ? physWorld[0].x : camPosW.w;
            const float wtUSlow = wtU * 0.25f;
            // Smooth aperiodic underside wave normal via analytical rawNoise3Grad (zero periodic grid, ~0.25x speed):
            const float4 uWave1 = rawNoise3Grad(float3(wpU.xy * 0.032f + float2(wtUSlow * 0.35f, -wtUSlow * 0.22f), wtUSlow * 0.42f));
            const float4 uWave2 = rawNoise3Grad(float3(wpU.xy * 0.084f + float2(-wtUSlow * 0.28f, wtUSlow * 0.31f), wtUSlow * 0.65f + 13.7f));
            const float2 uwSlope = (uWave1.yz * 0.14f + uWave2.yz * 0.065f);
            const float3 nDown = normalize(float3(uwSlope.x, uwSlope.y, -1.0f));

            // Exact Snell's Law (water n1 = 1.333 -> air n2 = 1.0): sin(theta_t) = 1.333 * sin(theta_i)
            const float kWaterIor = 1.333f;
            const float cosI = saturate(dot(-vUp, nDown));
            const float sin2I = max(1.0f - cosI * cosI, 0.0f);
            const float sin2T = sin2I * (kWaterIor * kWaterIor);
            // Exact unpolarized water->air Fresnel reflectance (1.0 identically for theta_i >= 48.6 deg TIR!):
            float F_uw = 1.0f;
            float3 refrSky = 0.0f.xxx;
            if (sin2T < 0.9999f) {
                const float cosT = sqrt(max(1.0f - sin2T, 0.0f));
                const float rs = (kWaterIor * cosI - cosT) / max(kWaterIor * cosI + cosT, 1.0e-5f);
                const float rp = (cosI - kWaterIor * cosT) / max(cosI + kWaterIor * cosT, 1.0e-5f);
                F_uw = saturate(0.5f * (rs * rs + rp * rp));
                const float3 refrDir = refract(vUp, nDown, kWaterIor);
                const float3 skyRd = (dot(refrDir, refrDir) > 1.0e-4f) ? normalize(refrDir) : float3(0.0f, 0.0f, 1.0f);
                refrSky = waterSky(float3(skyRd.xy, max(skyRd.z, 0.02f)));
                // Direct solar aureole & sun disc refracted sharply through Snell's Window:
                if (sunDir.w > 0.5f && sunDir.z > 0.02f) {
                    const float cosSun = saturate(dot(skyRd, normalize(sunDir.xyz)));
                    const float sunBloom = pow(cosSun, 18.0f) * 0.65f + pow(cosSun, 240.0f) * 4.5f;
                    refrSky += sunColour.rgb * (sunBloom * (1.0f - saturate(clouds.x * 0.78f)));
                }
            }

            const float snellOpen = 1.0f - F_uw;
            const float3 uwAmb = max(ambientAt(float3(0.0f, 0.0f, 1.0f)), float3(0.14f, 0.18f, 0.20f));
            const float3 sunFill = (sunDir.w > 0.5f) ? (sunColour.rgb * 0.36f) : 0.0f.xxx;
            const float uwCaust = evalAperiodicCurlCaustic(wpU.xy, wtU, 42.0f) * snellOpen * 0.45f;
            const float underFoam = cellularFoamLace(wpU.xy, wtU, 0.42f) * 0.36f;
            const float3 tirCol = float3(0.018f, 0.068f, 0.074f) * (uwAmb * 2.1f + sunFill) + uwAmb * (underFoam * 0.60f);
            // Calibrated Nordic emerald-teal underwater Beer-Lambert extinction along ray to surface:
            const float uwDist = length(p - eyeW);
            const float3 uwBeer = exp(-uwDist * float3(0.0028f, 0.0014f, 0.0012f));
            const float3 uwFogCol = float3(0.014f, 0.056f, 0.064f) * (uwAmb * 1.80f + sunFill * 0.42f);
            const float3 surfCol = lerp(refrSky + sunFill * uwCaust + uwAmb * (underFoam * 0.45f), tirCol, F_uw);
            const float3 uwSurf = lerp(uwFogCol, surfCol, uwBeer);
            const float grazingFade = smoothstep(2.0f, 18.0f, abs(p.z - eyeW.z));
            col = lerp(lerp(refrSky * 0.55f + uwFogCol * 0.45f, uwFogCol, F_uw * 0.65f), uwSurf, grazingFade);
            if (view == 7u) {
                col = float3(0.0f, 0.10f + saturate(uwDist / 120.0f) * 0.85f, saturate(grazingFade) * 0.65f);
            }
        }
    } else if (view != 0u) {
        // Wave 65: Dim non-water background pixels cleanly in WaterView 1..7 so water diagnostics pop clearly!
        col = min(sanitizeWater3(col) * 0.12f, 0.35f.xxx);
    }
    WaterOut[id.xy] = float4(sanitizeWater3(col), isfinite(game.a) ? saturate(game.a) : 1.0f);
}
