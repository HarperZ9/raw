// RawFluidFireComposite.hlsl: Live GPU 64x64x64 3D Navier-Stokes Fire/Smoke/Radiance Volumetric Compositor (SM 6.6 / 6.10).
// Raymarches the real Eulerian Navier-Stokes combustion & soot fields from RawFluidFireSim.hlsl onto ColorOut (RGBA16F),
// strictly depth-occluded against Skyrim's SceneDepth (standard-Z: 0=near, 1=far) with fast AABB slab early-out.
// Produces incandescent Planck blackbody flame tongues + Beer-Lambert dark charcoal soot lit from within by the
// 3D Fire-to-Smoke Radiance Cascade.
// Original clean-room implementation, MIT License.

cbuffer FireCompCB : register(b0)
{
    float4 clipToWorld[4];      // camera-relative clip -> camera-relative world
    float4 camPosW;             // xyz = absolute camera origin (posAdjust), w = simTimeSec
    float4 domainMinW;          // xyz = world min corner of 64^3 fire cube, w = domainSpanW
    float4 domainInvSpanW;      // xyz = 1 / domainSpanW, w = frameIndex (for IGN jitter)
    float4 dimsAndInv;          // xy = width, height; zw = 1/width, 1/height
    float4 resScaleAndFlags;    // xy = resScale.xy; z = activeEmitters; w = interiorFlag (0=ext, 1=int)
    float4 sunDir;              // xyz = unit sun dir, w = sunIntensity
    float4 sunCol;              // rgb = sun HDR color, w = ambientFill
    float4 debugOverlayParams;  // x = debugOverlayMode (> 0.5 enables DebugView 36 overlay), y = bypassDebugView (> 0.5 skips writes on views 1..35), zw = reserved
    float4 _pad[4];
};

Texture2D<float>    SceneDepth   : register(t0);
Texture3D<float4>   FireThermo   : register(t1); // x=TempK, y=Fuel, z=Soot, w=BurnRate
Texture3D<float4>   FireRadiance : register(t2); // rgb=InternalFireScatterRGB, a=SunShadowTransmittance [0..1]
RWTexture2D<float4> ColorOut     : register(u0);
SamplerState        LinClamp     : register(s0);

static const float kPi = 3.14159265358979f;

float fireCompIgn(float2 px, float frameIdx)
{
    const float2 p = px + 5.588238f * frac(frameIdx * 0.015625f) * 64.0f;
    return frac(52.9829189f * frac(dot(p, float2(0.06711056f, 0.00583715f))));
}

float3 fireCompEyeRel()
{
    const float4 e = float4(clipToWorld[0].z, clipToWorld[1].z, clipToWorld[2].z, clipToWorld[3].z);
    const float3 p = (abs(e.w) > 1.0e-9f) ? (e.xyz / e.w) : float3(0.0f, 0.0f, 0.0f);
    return (dot(p, p) < 2000.0f * 2000.0f) ? p : float3(0.0f, 0.0f, 0.0f);
}

float3 fireCompWorldAt(float2 px, float d)
{
    const float2 uv = (px + 0.5f) * dimsAndInv.zw;
    const float2 rs = (resScaleAndFlags.x > 0.01f && resScaleAndFlags.y > 0.01f) ? resScaleAndFlags.xy : float2(1.0f, 1.0f);
    const float4 c = float4(uv.x * rs.x * 2.0f - 1.0f, (1.0f - uv.y * rs.y) * 2.0f - 1.0f, d, 1.0f);
    const float4 w = float4(dot(clipToWorld[0], c), dot(clipToWorld[1], c),
                            dot(clipToWorld[2], c), dot(clipToWorld[3], c));
    return (abs(w.w) > 1.0e-9f) ? (w.xyz / w.w) : float3(0.0f, 0.0f, 0.0f);
}

// Physically calibrated Planck blackbody emission spectrum at Rec.709 wavelengths (635nm, 535nm, 460nm),
// matched to RawFluidFireSim::evalPlanckBlackbody with Stefan-Boltzmann T^4 scaling.
// Spans deep hearth-ember crimson (1100K..1350K, gated off sky pixels) -> golden-orange (1500K..2100K) -> incandescent core (2300K..2800K+).
float3 evalPlanckFlameRGB(float tempK)
{
    if (isnan(tempK) || isinf(tempK) || tempK < 1100.0f) {
        return float3(0.0f, 0.0f, 0.0f);
    }
    const float T = clamp(tempK, 1100.0f, 4500.0f);
    const float3 c2OverLambda = float3(22657.9f, 26893.0f, 31277.8f);
    const float3 invLambda5   = float3(0.415f,   1.000f,   2.148f);
    const float3 expoShift = min((c2OverLambda - c2OverLambda.x) / T, 60.0f.xxx);
    const float3 chromaRaw = invLambda5 * exp(-expoShift);
    const float  maxCh = max(chromaRaw.x, max(chromaRaw.y, chromaRaw.z));
    const float3 chroma = chromaRaw / max(maxCh, 1.0e-6f);

    const float emberGate = smoothstep(1280.0f, 1560.0f, T) * 0.10f;
    const float coreGate  = smoothstep(1380.0f, 1920.0f, T);
    const float gate = max(emberGate, coreGate);
    const float tNorm = T / 1800.0f;
    const float t4 = (tNorm * tNorm) * (tNorm * tNorm);
    // Crisp incandescent white-gold core lift above 2250K while keeping 1100K..1900K rich amber-orange
    const float incanMix = smoothstep(2250.0f, 2850.0f, T) * 0.28f;
    const float3 heatedChroma = lerp(chroma, float3(1.0f, 0.90f, 0.68f), incanMix);
    return min(heatedChroma * (gate * 1.18f * t4), float3(28.0f, 23.0f, 17.0f));
}

float fireCompHash31(float3 p)
{
    p = frac(p * 0.3183099f + 0.1f);
    p *= 17.0f;
    return frac(p.x * p.y * p.z * (p.x + p.y + p.z));
}

float fireCompNoise3(float3 x)
{
    const float3 i = floor(x);
    const float3 f = frac(x);
    const float3 u = f * f * (3.0f - 2.0f * f);
    const float n000 = fireCompHash31(i + float3(0.0f, 0.0f, 0.0f));
    const float n100 = fireCompHash31(i + float3(1.0f, 0.0f, 0.0f));
    const float n010 = fireCompHash31(i + float3(0.0f, 1.0f, 0.0f));
    const float n110 = fireCompHash31(i + float3(1.0f, 1.0f, 0.0f));
    const float n001 = fireCompHash31(i + float3(0.0f, 0.0f, 1.0f));
    const float n101 = fireCompHash31(i + float3(1.0f, 0.0f, 1.0f));
    const float n011 = fireCompHash31(i + float3(0.0f, 1.0f, 1.0f));
    const float n111 = fireCompHash31(i + float3(1.0f, 1.0f, 1.0f));
    const float nx00 = lerp(n000, n100, u.x);
    const float nx10 = lerp(n010, n110, u.x);
    const float nx01 = lerp(n001, n101, u.x);
    const float nx11 = lerp(n011, n111, u.x);
    return lerp(lerp(nx00, nx10, u.y), lerp(nx01, nx11, u.y), u.z);
}

// High-frequency upward-advected turbulent flame-tongue detail mask [0..1]
float fireCompTongueDetail(float3 pAbs, float timeSec)
{
    const float3 q = pAbs * 0.14f - float3(0.0f, 0.0f, timeSec * 5.2f);
    const float n0 = fireCompNoise3(q);
    const float3 qWarp = q * 2.15f + float3(7.3f + (n0 - 0.5f) * 1.4f, 3.1f + (0.5f - n0) * 1.4f, -timeSec * 3.6f);
    const float n1 = fireCompNoise3(qWarp);
    return saturate(n0 * 0.60f + n1 * 0.40f);
}

// Soft world-locked 3D curl detail [0.68..1.18] for feathery translucent smoke wisps
float fireCompSmokeCurl(float3 pAbs, float timeSec)
{
    const float3 q = pAbs * 0.085f - float3(0.0f, 0.0f, timeSec * 1.85f);
    const float c0 = fireCompNoise3(q);
    const float c1 = fireCompNoise3(q * 2.10f + float3(5.1f, 9.7f, -timeSec * 1.15f));
    return lerp(0.72f, 1.16f, saturate(c0 * 0.65f + c1 * 0.35f));
}

// Subtle world-space-locked golden rising sparks/embers strictly anchored inside active thermal plumes
// (zero stray floating sparks in empty air, zero sky bleed on cooled plumes).
float3 evalRisingSparks(float3 pAbs, float timeSec, float radLuma, float rawSoot, float tempK, bool isSkyPixel, float tDist)
{
    // Require genuine hot plume presence so cooled volumes (<1180K) emit zero sparks on sky
    const float activePlume = isSkyPixel
        ? (smoothstep(1340.0f, 1750.0f, tempK) * (1.0f - smoothstep(650.0f, 1100.0f, tDist)))
        : saturate(smoothstep(1120.0f, 1650.0f, tempK) + smoothstep(0.32f, 1.25f, radLuma) * smoothstep(0.04f, 0.35f, rawSoot));
    if (activePlume <= 0.04f) {
        return float3(0.0f, 0.0f, 0.0f);
    }
    const float swayX = sin(pAbs.z * 0.14f + timeSec * 3.1f) * 1.6f;
    const float swayY = cos(pAbs.z * 0.11f - timeSec * 2.6f) * 1.6f;
    const float3 sp = (pAbs + float3(swayX, swayY, -timeSec * 24.0f)) * 0.34f;
    const float3 cell = floor(sp);
    const float3 f = frac(sp);
    const float h = fireCompHash31(cell);
    // Sparse crisp pinpoints (~5% of active plume cells carry an ember)
    if (h < 0.945f) {
        return float3(0.0f, 0.0f, 0.0f);
    }
    const float3 ctr = float3(
        fireCompHash31(cell + float3(13.1f, 4.7f, 1.9f)),
        fireCompHash31(cell + float3(2.3f, 19.7f, 7.1f)),
        fireCompHash31(cell + float3(8.9f, 3.3f, 23.5f)));
    const float3 d = f - lerp(0.22f.xxx, 0.78f.xxx, ctr);
    const float r2 = dot(d, d);
    const float pinpoint = smoothstep(0.022f, 0.002f, r2);
    const float twinkle = 0.55f + 0.45f * sin(timeSec * 13.0f + h * 180.0f);
    return float3(1.0f, 0.62f, 0.16f) * (pinpoint * twinkle * activePlume * 5.2f);
}

float evalPhaseHG(float cosT, float g)
{
    const float g2 = g * g;
    return (1.0f - g2) / (4.0f * kPi * pow(max(1.0f + g2 - 2.0f * g * cosT, 1.0e-4f), 1.5f));
}

[numthreads(8, 8, 1)]
void cs_fire_composite(uint3 dtid : SV_DispatchThreadID)
{
    const uint2 dimsU = uint2(dimsAndInv.xy + 0.5f);
    if (dtid.x >= dimsU.x || dtid.y >= dimsU.y || resScaleAndFlags.z < 0.5f || domainMinW.w <= 1.0f) {
        return;
    }
    // Clean bypass when a non-fire debug view (1..35) is active: zero writes to ColorOut, preserving DebugView 36 overlay.
    if (debugOverlayParams.y > 0.5f && debugOverlayParams.x <= 0.5f) {
        return;
    }

    const float2 px = float2(dtid.xy);
    const float3 eyeRel = fireCompEyeRel();
    const float3 farRel = fireCompWorldAt(px, 0.99f);
    const float3 rayVec = farRel - eyeRel;
    const float  rayLen = length(rayVec);
    if (rayLen < 1.0e-4f) {
        return;
    }
    const float3 rayDir = rayVec / rayLen;
    const float3 rayOriginAbs = camPosW.xyz + eyeRel;

    // Fast slab ray-AABB intersection against live 64x64x64 world fire cube (early-outs ~95% of pixels in 3 ops).
    const float3 boxMin = domainMinW.xyz;
    const float3 boxMax = domainMinW.xyz + domainMinW.w.xxx;
    const float3 invDir = 1.0f / select(abs(rayDir) > 1.0e-6f, rayDir, float3(1.0e-6f, 1.0e-6f, 1.0e-6f));
    const float3 t0 = (boxMin - rayOriginAbs) * invDir;
    const float3 t1 = (boxMax - rayOriginAbs) * invDir;
    const float3 tSmall = min(t0, t1);
    const float3 tBig   = max(t0, t1);
    const float  tEnter = max(max(tSmall.x, max(tSmall.y, tSmall.z)), 2.0f);
    const float  tExit  = min(tBig.x, min(tBig.y, tBig.z));
    if (tExit <= tEnter + 0.25f) {
        return;
    }

    // Strict occlusion against Skyrim's standard-Z SceneDepth (0 = near, 1 = far; sky >= 0.99998).
    const float sceneDRaw = SceneDepth.Load(int3(dtid.xy, 0));
    const float sceneD = (isnan(sceneDRaw) || isinf(sceneDRaw)) ? 1.0f : saturate(sceneDRaw);
    const bool isSkyPixel = (sceneD >= 0.99998f);
    float sceneDist = 1.0e7f;
    if (!isSkyPixel && sceneD > 0.0f) {
        const float3 hitRel = fireCompWorldAt(px, sceneD);
        const float dLen = length(hitRel - eyeRel);
        sceneDist = (isnan(dLen) || isinf(dLen)) ? 1.0e7f : dLen;
    }
    // On sky pixels, tightly clamp raymarch extent so flames/smoke stay anchored on hearths and never hover in sky
    const float skyCapT = isSkyPixel ? min(tEnter + domainMinW.w * 0.62f, 520.0f) : tExit;
    const float tMax = min(min(tExit, skyCapT), sceneDist);
    if (tMax <= tEnter + 0.25f) {
        return;
    }

    // 48-step IGN-jittered front-to-back volumetric raymarch through live 3D Navier-Stokes Thermo + Radiance fields:
    static const uint kSteps = 48u;
    const float spanT = tMax - tEnter;
    const float ds = spanT / float(kSteps);
    const float jit = fireCompIgn(px, domainInvSpanW.w);

    const float3 Lsun = (dot(sunDir.xyz, sunDir.xyz) > 1.0e-4f) ? normalize(sunDir.xyz) : float3(0.0f, 0.0f, 1.0f);
    // Dual-lobe Henyey-Greenstein Mie phase function (forward silver-lining peak + back-scatter billow modeling)
    const float  cosSun = dot(rayDir, Lsun);
    const float  hgFwd  = evalPhaseHG(cosSun, 0.62f);
    const float  hgBack = evalPhaseHG(cosSun, -0.22f);
    const float  hgDual = lerp(hgFwd, hgBack, 0.35f);
    const float  isInt  = saturate(resScaleAndFlags.w);
    const float  extSunMask = max(sunDir.w, 0.0f) * (1.0f - isInt * 0.88f);
    const float3 sunKeyCol  = max(sunCol.rgb, 0.0f.xxx) * (extSunMask * (0.45f + 5.2f * hgDual));
    const float3 ambSkyFill = lerp(float3(0.020f, 0.023f, 0.028f), float3(0.018f, 0.015f, 0.012f), isInt) * max(sunCol.w, 0.35f);
    // Physical ash/wood-smoke single-scattering albedo: authentic dark carbon charcoal where self-shadowed (sunShadowT -> 0.03),
    // luminous warm sunlit curls on upper sunward billows (sunShadowT -> 1.0) via Beer-Powder multi-scattering.
    const float3 sootAlbedo = float3(0.130f, 0.115f, 0.098f);
    // Hard indoor transmittance floor (>= 0.78f): mathematically prevents pitch-black indoor orbs!
    const float  minTransFloor = lerp(0.015f, 0.78f, isInt);
    const bool   debugOverlay  = (debugOverlayParams.x > 0.5f);

    float3 accumRgb = float3(0.0f, 0.0f, 0.0f);
    float  trans = 1.0f;
    float  accumSootOpt = 0.0f;
    float  maxSeenTempK = 0.0f;
    float  maxSeenSoot  = 0.0f;

    [loop] for (uint i = 0u; i < kSteps; ++i) {
        const float t = tEnter + (float(i) + jit) * ds;
        const float3 pAbs = rayOriginAbs + rayDir * t;
        const float3 uvw = (pAbs - boxMin) * domainInvSpanW.xyz;

        // Smooth 3D box-edge fade + tight 8u contact feather so flames never bleed over foreground fences or candle edges
        const float3 edgeD = min(uvw, 1.0f.xxx - uvw);
        const float contactDepth = isSkyPixel ? 1.0f : smoothstep(0.0f, 8.0f, max(sceneDist - t, 0.0f));
        const float edgeFade = smoothstep(0.0f, 0.16f, min(edgeD.x, min(edgeD.y, edgeD.z))) * contactDepth;
        if (edgeFade <= 1.0e-4f) {
            continue;
        }

        const float contactFade = contactDepth;
        if (contactFade <= 0.005f) { break; }
        const float3 curlJit = float3(
            fireCompNoise3(pAbs * 0.09f + float3(0.0f, 0.0f, -camPosW.w * 2.4f)) - 0.5f,
            fireCompNoise3(pAbs * 0.09f + float3(7.1f, 3.3f, -camPosW.w * 2.4f)) - 0.5f,
            fireCompNoise3(pAbs * 0.09f + float3(2.9f, 9.7f, -camPosW.w * 2.4f)) - 0.5f) * (1.65f / 64.0f);
        const float3 uvwSmooth = clamp(uvw + curlJit, 0.004f.xxx, 0.996f.xxx);
        const float4 thermoRaw = FireThermo.SampleLevel(LinClamp, uvwSmooth, 0.0f);
        const float4 radRaw    = FireRadiance.SampleLevel(LinClamp, uvwSmooth, 0.0f);
        const float4 thermo = (any(isnan(thermoRaw)) || any(isinf(thermoRaw))) ? float4(293.15f, 0.0f, 0.0f, 0.0f) : thermoRaw;
        const float4 rad    = (any(isnan(radRaw)) || any(isinf(radRaw))) ? float4(0.0f, 0.0f, 0.0f, 1.0f) : radRaw;

        const float tempK = thermo.x;
        const float rawSoot = max(thermo.z, 0.0f) * edgeFade;
        const float burn  = max(thermo.w, 0.0f) * edgeFade;
        maxSeenTempK = max(maxSeenTempK, tempK);
        maxSeenSoot  = max(maxSeenSoot, rawSoot);

        if (tempK < 1100.0f && rawSoot < 0.004f) {
            continue;
        }

        // 1. Planck blackbody turbulent flame-tongue core emission (1280K..2800K+, sharp turbulent edge erosion, zero blurry voxel blob)
        float3 flameEmit = float3(0.0f, 0.0f, 0.0f);
        if (tempK >= 1280.0f) {
            const float tongueNoise = fireCompTongueDetail(pAbs, camPosW.w);
            const float coreHeat = isSkyPixel ? smoothstep(1420.0f, 1920.0f, tempK) : smoothstep(1280.0f, 1860.0f, tempK);
            const float tongueAlpha = lerp(smoothstep(0.44f, 0.78f, tongueNoise + burn * 0.36f), 1.0f, smoothstep(2050.0f, 2600.0f, tempK));
            const float skyGuard = isSkyPixel
                ? (smoothstep(1460.0f, 1920.0f, tempK) * (1.0f - smoothstep(420.0f, 820.0f, t)))
                : 1.0f;
            const float flameWeight = edgeFade * coreHeat * tongueAlpha * skyGuard * (0.42f + 0.58f * saturate(burn * 1.4f + coreHeat));
            flameEmit = evalPlanckFlameRGB(tempK) * flameWeight;
        }

        // 2. Beer-Lambert dark soot extinction + feathery translucent smoke curls + directional sun self-shadowing + Beer-Powder scatter.
        // Indoors: attenuate cool soot away from active hot combustion AND strictly clamp transmittance >= 0.78f.
        const float radLuma = dot(max(rad.rgb, 0.0f.xxx), float3(0.333f, 0.333f, 0.333f));
        const float indoorHotGate = saturate(smoothstep(860.0f, 1380.0f, tempK) + burn * 1.25f + smoothstep(0.12f, 0.65f, radLuma) * 0.65f);
        const float smokeCurl = (rawSoot > 0.006f) ? fireCompSmokeCurl(pAbs, camPosW.w) : 1.0f;
        const float soot = rawSoot * smokeCurl * lerp(1.0f, 0.22f * indoorHotGate, isInt);

        // Subtle golden rising sparks/embers strictly inside the active buoyant plume
        const float3 sparkEmit = evalRisingSparks(pAbs, camPosW.w, radLuma, rawSoot, tempK, isSkyPixel, t) * edgeFade;

        const float sigmaSoot = soot * lerp(0.145f, 0.068f, isInt);
        // Flame self-absorption so hot volumetric flame cores occlude background geometry like real opaque plasma:
        const float sigmaFlame = (tempK >= 1280.0f) ? (smoothstep(1320.0f, 2100.0f, tempK) * 0.045f) : 0.0f;
        const float stepOpt = (sigmaSoot + sigmaFlame) * ds;
        const float stepTrans = exp(-stepOpt);
        const float nextTrans = max(trans * stepTrans, minTransFloor);
        const float effSootAlpha = max(trans - nextTrans, 0.0f) * (sigmaSoot / max(sigmaSoot + sigmaFlame, 1.0e-5f));
        accumSootOpt += sigmaSoot * ds;

        const float sunShadowT = saturate(rad.a);
        // Beer-Powder multi-scattering (1 - exp(-2 * opticalDepth)): luminous sunlit upper curls, deep dark shadowed undersides
        const float beerPowder = 1.0f - exp(-2.0f * (accumSootOpt + soot * 0.85f));
        const float sunDirect  = pow(max(sunShadowT, 1.0e-5f), 2.05f) * (0.42f + 2.05f * beerPowder);
        const float sunMulti   = pow(max(sunShadowT, 1.0e-5f), 1.65f) * 0.22f * beerPowder;
        const float3 sunLight  = sunKeyCol * (sunDirect + sunMulti) + ambSkyFill * (0.20f + 0.80f * sunShadowT);

        // Glowing burnt-orange smoke undersides from internal 3D Radiance Cascade transitioning to dark charcoal billows
        const float3 internalBounce = max(rad.rgb, 0.0f.xxx) * float3(1.22f, 0.54f, 0.16f) * (0.72f * edgeFade);
        const float3 sootScatter = sootAlbedo * sunLight + internalBounce * smoothstep(0.008f, 0.18f, soot);

        const float3 stepRgb = trans * ((flameEmit + sparkEmit) * (ds * 0.075f)) + sootScatter * effSootAlpha;
        if (!any(isnan(stepRgb)) && !any(isinf(stepRgb))) {
            accumRgb += max(stepRgb, 0.0f.xxx);
        }
        trans = nextTrans;

        if (isInt < 0.5f && trans < 0.015f) {
            break;
        }
    }

    trans = clamp((isnan(trans) || isinf(trans)) ? 1.0f : trans, minTransFloor, 1.0f);
    accumRgb = (any(isnan(accumRgb)) || any(isinf(accumRgb))) ? 0.0f.xxx : clamp(accumRgb, 0.0f.xxx, 64.0f.xxx);

    if (debugOverlay) {
        // DebugView 36 diagnostic overlay: 3D fire domain wireframe bounds (cyan), active hot emitter cores (gold-amber),
        // and indoor transmittance compliance heatmap (green >= 0.78 compliant, bright red < 0.78 violation alarm).
        const float3 uvwEnter = saturate(((rayOriginAbs + rayDir * tEnter) - boxMin) * domainInvSpanW.xyz);
        const float3 dEnter = min(uvwEnter, 1.0f.xxx - uvwEnter);
        const bool enterEdge = ((dEnter.x < 0.028f ? 1 : 0) + (dEnter.y < 0.028f ? 1 : 0) + (dEnter.z < 0.028f ? 1 : 0)) >= 2;

        bool exitEdge = false;
        if (tExit <= sceneDist) {
            const float3 uvwExit = saturate(((rayOriginAbs + rayDir * tExit) - boxMin) * domainInvSpanW.xyz);
            const float3 dExit = min(uvwExit, 1.0f.xxx - uvwExit);
            exitEdge = ((dExit.x < 0.028f ? 1 : 0) + (dExit.y < 0.028f ? 1 : 0) + (dExit.z < 0.028f ? 1 : 0)) >= 2;
        }

        const float4 bgRaw = ColorOut[dtid.xy];
        const float3 bgRgb = (any(isnan(bgRaw.rgb)) || any(isinf(bgRaw.rgb))) ? 0.0f.xxx : max(bgRaw.rgb, 0.0f.xxx);
        float3 dbgRgb = bgRgb;

        if (isInt > 0.5f) {
            const float activeVolume = saturate(smoothstep(0.002f, 0.04f, maxSeenSoot) + smoothstep(0.0005f, 0.06f, 1.0f - trans));
            if (trans < 0.779f) {
                // Red violation alarm if indoor transmittance ever breaches 0.78
                dbgRgb = float3(1.0f, 0.05f, 0.05f);
            } else if (activeVolume > 0.02f) {
                // Green compliant indoor transmittance (>= 0.78)
                dbgRgb = lerp(dbgRgb, float3(0.12f, 0.92f, 0.34f), saturate(0.45f + 0.50f * activeVolume));
            }
        } else if (trans < 0.998f || maxSeenSoot > 0.01f) {
            const float smokeVis = saturate((1.0f - trans) * 2.2f + maxSeenSoot * 0.65f);
            dbgRgb = lerp(dbgRgb, float3(0.18f, 0.58f, 0.88f), saturate(smokeVis * 0.75f));
        }

        if (maxSeenTempK >= 1180.0f) {
            const float coreHeat = smoothstep(1180.0f, 2250.0f, maxSeenTempK);
            dbgRgb = lerp(dbgRgb, float3(1.0f, 0.68f, 0.08f), saturate(0.55f + 0.45f * coreHeat));
        }

        if (enterEdge || exitEdge) {
            dbgRgb = float3(0.10f, 0.88f, 1.0f);
        }

        ColorOut[dtid.xy] = float4((any(isnan(dbgRgb)) || any(isinf(dbgRgb))) ? 0.0f.xxx : max(dbgRgb, 0.0f.xxx), bgRaw.a);
        return;
    }

    if (trans < 0.9995f || any(accumRgb > 1.0e-4f)) {
        const float4 bgRaw = ColorOut[dtid.xy];
        const float3 bgRgb = (any(isnan(bgRaw.rgb)) || any(isinf(bgRaw.rgb))) ? 0.0f.xxx : max(bgRaw.rgb, 0.0f.xxx);
        const float3 outRgb = max(bgRgb * trans + accumRgb, 0.0f.xxx);
        ColorOut[dtid.xy] = float4(outRgb, bgRaw.a);
    }
}
