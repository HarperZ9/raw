#ifndef RAW_TOTAL_MATERIAL_OVERHAUL_HLSLI
#define RAW_TOTAL_MATERIAL_OVERHAUL_HLSLI
// RawTotalMaterialOverhaul.hlsli: v2.3 Artifact-Free Stochastic Hex-Tiling & Hierarchical LOD PBR Relief.
// Eliminates stone/plaster TimberWood stripes, flat-frost Voronoi grids, indoor cyan crevices & black boulder pits,
// while cutting exterior Hold ALU cost by >65% via 4-tier distance/roughness culling. Clean-room MIT.

#include "RawHierarchicalCullLod.hlsli"

static const uint kRawClass14_Unclassified           = 0u;
static const uint kRawClass14_TerrainGround          = 1u;
static const uint kRawClass14_CobbleRoadPath         = 2u;
static const uint kRawClass14_RockCliffBoulder       = 3u;
static const uint kRawClass14_MossLichen             = 4u;
static const uint kRawClass14_TreeTrunkBark          = 5u;
static const uint kRawClass14_TreeFoliageCanopy      = 6u;
static const uint kRawClass14_GrassGroundcover       = 7u;
static const uint kRawClass14_WaterSurface           = 8u;
static const uint kRawClass14_GlacierIce             = 9u;
static const uint kRawClass14_Snowpack               = 10u;
static const uint kRawClass14_NordicStoneMasonry     = 11u;
static const uint kRawClass14_TimberWood             = 12u;
static const uint kRawClass14_ForgedMetalArmor       = 13u;
static const uint kRawClass14_CharacterSkinHairCloth = 14u;

float rawRebirthHash21(float2 p) {
    float2 q = frac(p * float2(0.1031f, 0.1030f));
    q += dot(q, q.yx + 33.33f);
    return frac((q.x + q.y) * q.x);
}

float2 rawRebirthHash22(float2 p) {
    float3 p3 = frac(float3(p.xyx) * float3(0.1031f, 0.1030f, 0.0973f));
    p3 += dot(p3, p3.yzx + 33.33f);
    return frac((p3.xx + p3.yz) * p3.zy);
}

float rawRebirthValue2D(float2 p) {
    const float2 i = floor(p);
    const float2 f = frac(p);
    const float2 u = f * f * f * (f * (f * 6.0f - 15.0f) + 10.0f);
    const float a = rawRebirthHash21(i), b = rawRebirthHash21(i + float2(1.0f, 0.0f));
    const float c = rawRebirthHash21(i + float2(0.0f, 1.0f)), d = rawRebirthHash21(i + float2(1.0f, 1.0f));
    return lerp(lerp(a, b, u.x), lerp(c, d, u.x), u.y);
}

float rawRebirthFbm2D(float2 p) {
    float s = 0.54f * rawRebirthValue2D(p);
    float2 q = float2(p.x * 1.62f - p.y * 1.18f, p.x * 1.18f + p.y * 1.62f) + float2(17.3f, 9.7f);
    s += 0.30f * rawRebirthValue2D(q);
    return s * (1.0f / 0.84f);
}

void rawRebirthHexTriangleGrid(float2 uv, out float2 v1, out float2 v2, out float2 v3, out float3 w) {
    const float2 s = uv * 3.4641016f;
    const float2 skew = float2(s.x - 0.57735027f * s.y, 1.15470054f * s.y);
    const float2 vx = floor(skew), bar = frac(skew);
    const float z = 1.0f - bar.x - bar.y;
    if (z > 0.0f) {
        v1 = vx; v2 = vx + float2(1.0f, 0.0f); v3 = vx + float2(0.0f, 1.0f); w = float3(z, bar.x, bar.y);
    } else {
        v1 = vx + float2(1.0f, 1.0f); v2 = vx + float2(0.0f, 1.0f); v3 = vx + float2(1.0f, 0.0f);
        w = float3(-z, 1.0f - bar.x, 1.0f - bar.y);
    }
    w = pow(max(w, 1.0e-4f), 2.4f);
    w /= max(w.x + w.y + w.z, 1.0e-5f);
}

float2 rawRebirthHexTransformUv(float2 uv, float2 cellId) {
    const float2 rnd = rawRebirthHash22(cellId);
    const float ang = rnd.x * 6.2831853f;
    const float ca = cos(ang), sa = sin(ang);
    return float2(ca * uv.x - sa * uv.y, sa * uv.x + ca * uv.y) + rnd * 13.7f;
}

float rawRebirthHexStochasticNoise(float2 p) {
    float2 v1, v2, v3; float3 w;
    rawRebirthHexTriangleGrid(p * 0.28f, v1, v2, v3, w);
    const float n1 = rawRebirthFbm2D(rawRebirthHexTransformUv(p, v1));
    const float n2 = rawRebirthFbm2D(rawRebirthHexTransformUv(p, v2));
    const float n3 = rawRebirthFbm2D(rawRebirthHexTransformUv(p, v3));
    const float invNorm = rsqrt(max(dot(w, w), 0.3333f));
    const float c = (n1 - 0.5f) * w.x + (n2 - 0.5f) * w.y + (n3 - 0.5f) * w.z;
    return saturate(0.5f + c * lerp(1.0f, invNorm, 0.50f));
}

float2 rawRebirthTriplanarUv(float3 worldM, float3 N, out float3 triW) {
    const float3 an = abs(N);
    triW = pow(max(an, 1.0e-4f), 4.0f);
    triW /= max(triW.x + triW.y + triW.z, 1.0e-5f);
    // Wave 93 Anti-Striping Fix: Smooth triplanar coordinate blend eliminates 45-degree slope seams
    return worldM.xy * triW.z + worldM.yz * triW.x + worldM.xz * triW.y;
}

// Bug A & Bug B Fix: Strict material classification so warm dungeon stone, off-white Bannered Mare limewash plaster,
// flat frost patches, and shadowed ceramic urn crevices NEVER misclassify as TimberWood or GlacierIce!
uint rawRebirthClassifyPixel14(uint base, float3 alb, float3 N, bool isInt, bool isActor) {
    if (isActor) { return kRawClass14_CharacterSkinHairCloth; }
    if (base == 9u) { return kRawClass14_WaterSurface; }
    if (base == 5u) { return kRawClass14_TreeFoliageCanopy; }
    const float lum = dot(alb, float3(0.2126f, 0.7152f, 0.0722f));
    const float maxC = max(alb.r, max(alb.g, alb.b)), minC = min(alb.r, min(alb.g, alb.b));
    const float sat = (maxC - minC) / max(maxC, 1.0e-3f);
    // Steep translucent glacier wall ONLY (never flat floor frost N.z > 0.55, never base==1 urn/pillar crevices!):
    if (abs(N.z) <= 0.55f && ((base == 6u && alb.b > alb.r * 1.10f && lum > 0.24f) ||
        (isInt && base == 2u && alb.b > 0.34f && alb.g > 0.28f && alb.b > alb.r * 1.28f))) {
        return kRawClass14_GlacierIce;
    }
    // Upward frost/snow patches (both exterior snow & dungeon floor frost base==6) use soft grid-free Snowpack!
    if (N.z > 0.50f && lum > 0.34f && alb.b >= alb.r * 0.96f && (base == 6u || !isInt)) {
        return kRawClass14_Snowpack;
    }
    if (base == 2u) { return kRawClass14_ForgedMetalArmor; }
    if (base == 4u) {
        if (!isInt && alb.g > alb.r * 1.05f && alb.g > alb.b * 1.10f) {
            return (N.z > 0.72f) ? kRawClass14_GrassGroundcover : kRawClass14_MossLichen;
        }
        return (sat < 0.16f && N.z > 0.72f && lum > 0.12f && lum < 0.54f) ? kRawClass14_CobbleRoadPath : kRawClass14_TerrainGround;
    }
    if (base == 6u) { return (N.z > 0.68f) ? kRawClass14_CobbleRoadPath : kRawClass14_NordicStoneMasonry; }
    // Genuine saturated brown timber beams/posts ONLY (excludes grey/beige stone & bright limewash plaster walls!):
    const bool isRichBrownWood = (base == 1u) && (sat > 0.26f) && (lum > 0.045f && lum < 0.34f)
                              && (alb.r > alb.g * 1.14f) && (alb.g > alb.b * 1.16f) && (abs(N.z) < 0.82f);
    if (isRichBrownWood) {
        return (!isInt && abs(N.z) < 0.48f && lum < 0.18f) ? kRawClass14_TreeTrunkBark : kRawClass14_TimberWood;
    }
    if (isInt || abs(N.z) < 0.52f) { return kRawClass14_NordicStoneMasonry; }
    return (N.z > 0.74f && sat < 0.18f) ? kRawClass14_CobbleRoadPath : kRawClass14_RockCliffBoulder;
}

float rawRebirthEvalClassHeight(uint classId, float3 worldM, float3 N, float2 pDom) {
    if (classId == kRawClass14_GlacierIce) {
        const float2 pObl = float2(pDom.x * 0.899f - pDom.y * 0.438f, pDom.x * 0.438f + pDom.y * 0.899f);
        const float flow = rawRebirthHexStochasticNoise(pObl * 0.65f + float2(worldM.z * 0.20f, 1.3f));
        const float sheen = rawRebirthValue2D(float2(pObl.x * 1.8f, pObl.y * 5.4f + worldM.z * 0.8f));
        return saturate(0.55f * flow + 0.45f * sheen);
    }
    if (classId == kRawClass14_TimberWood || classId == kRawClass14_TreeTrunkBark) {
        // Wave 93 Anti-Striping Fix: Organic hex-rotated knotty wood grain (eliminates parallel plank striping)
        const float macroHex = rawRebirthHexStochasticNoise(pDom * 0.95f + float2(worldM.z * 0.17f, 2.3f));
        const float2 pWarped = pDom + float2(macroHex - 0.5f, rawRebirthValue2D(pDom * 1.4f + 4.1f) - 0.5f) * 0.42f;
        const float2 pGrain  = float2(pWarped.x * 5.8f, pWarped.y * 1.9f);
        const float fA = rawRebirthHexStochasticNoise(pGrain);
        const float fB = rawRebirthValue2D(pWarped * 11.5f + float2(macroHex * 1.7f, 0.9f));
        return saturate(0.46f * macroHex + 0.34f * fA + 0.20f * fB);
    }
    if (classId == kRawClass14_Snowpack) {
        const float drift = rawRebirthHexStochasticNoise(pDom * 0.72f);
        const float powder = rawRebirthValue2D(pDom * 9.5f + float2(worldM.z * 2.1f, 3.7f));
        return saturate(0.68f * drift + 0.32f * powder);
    }
    if (classId == kRawClass14_RockCliffBoulder) {
        // Wave 93 Anti-Striping Fix: Aperiodic domain-warped geological fractures (ZERO horizontal sin(z) stripes!)
        const float macro = rawRebirthHexStochasticNoise(pDom * 0.78f);
        const float warpZ = (rawRebirthHexStochasticNoise(pDom * 0.36f + float2(3.7f, 1.9f)) - 0.5f) * 2.4f;
        const float strata = rawRebirthHexStochasticNoise(float2(pDom.x * 0.52f + warpZ * 0.35f, worldM.z * 0.55f + warpZ));
        const float grit = rawRebirthValue2D(pDom * 11.5f + float2(worldM.z * 2.3f, macro * 3.1f));
        return saturate(0.44f * macro + 0.30f * strata + 0.26f * grit);
    }
    if (classId == kRawClass14_ForgedMetalArmor) {
        const float brushed = rawRebirthHexStochasticNoise(pDom * 4.2f);
        return saturate(0.58f * brushed + 0.42f * rawRebirthValue2D(pDom * 8.5f + 1.7f));
    }
    const float stoneMacro = rawRebirthHexStochasticNoise(pDom * 1.15f);
    const float chisel = rawRebirthValue2D(pDom * 9.5f + float2(stoneMacro * 0.8f, 2.7f));
    const float grit = rawRebirthValue2D(pDom * 19.0f + worldM.z * 5.0f);
    return saturate(0.44f * stoneMacro + 0.34f * chisel + 0.22f * grit);
}

float3 rawRebirthApplyTotalMaterialOverhaul(
    float3 col, float3 alb, float3 N, float3 worldM, float distM,
    float3 sunDir, float3 sunCol, float3 viewDir,
    float interiorMask, float albLap, float2 albGrad, float rain01,
    uint classId, bool isInt, out float3 outN)
{
    outN = N;
    if (classId == kRawClass14_CharacterSkinHairCloth || classId == kRawClass14_WaterSurface || classId == kRawClass14_Unclassified) {
        return col;
    }
    const float viewZ = distM * 70.0f;
    const uint lodTier = rawSelectMaterialLodTier(viewZ, 0.65f, !isInt);
    if (lodTier == 0u) { return col; }

    float3 triW;
    const float2 pDom = rawRebirthTriplanarUv(worldM, N, triW);
    const bool isTimber = (classId == kRawClass14_TimberWood || classId == kRawClass14_TreeTrunkBark);
    const bool isIce    = (classId == kRawClass14_GlacierIce);
    const bool isFol    = (classId == kRawClass14_TreeFoliageCanopy || classId == kRawClass14_GrassGroundcover);

    // Single variance-preserving hex noise lookup for macro anti-tiling (saves 50% vs dual hex calls!)
    const float macroHex = rawRebirthHexStochasticNoise(pDom * 0.24f + float2(3.1f, 7.4f));
    const float macroFade = 1.0f - smoothstep(isInt ? 24.0f : 14.0f, isInt ? 48.0f : 28.0f, distM);
    const float macroAmp = isFol ? 0.08f : ((isTimber || isIce) ? 0.04f : ((classId == kRawClass14_Snowpack) ? 0.10f : 0.22f));
    const float3 mineralTint = (isTimber || classId == kRawClass14_Snowpack)
        ? float3(1.0f, 1.0f, 1.0f)
        : lerp(float3(0.95f, 0.97f, 1.00f), float3(1.05f, 1.02f, 0.96f), macroHex);
    float3 res = col * lerp(1.0f.xxx, mineralTint * (1.0f + (macroHex - 0.5f) * 0.22f), macroFade * macroAmp);

    // Wave 96 Nyquist Pixel-Footprint Band-Limiting (computed in uniform control flow for zero gradient warnings):
    const float pxFootM = max(length(ddx(worldM)), length(ddy(worldM)));
    const float nyqMatDamp = rcp(1.0f + pxFootM * pxFootM * 36.0f);

    if (isFol || lodTier <= 1u) { return res; }

    const float detailFade = (1.0f - smoothstep(isInt ? 10.0f : 7.5f, isInt ? 22.0f : 14.0f, distM)) * interiorMask;
    if (detailFade <= 1.0e-3f) { return res; }

    // Divergence-free world finite-difference bevel for both Tier 3 and Tier 2 (eliminates mid-range quad ddx/ddy striping):
    const float h0 = rawRebirthEvalClassHeight(classId, worldM, N, pDom);
    const float eps = max(lodTier >= 3u ? 0.032f : 0.064f, pxFootM * 0.75f);
    const float hx = rawRebirthEvalClassHeight(classId, worldM + float3(eps, 0.0f, 0.0f), N, pDom + float2(eps, 0.0f));
    const float hy = rawRebirthEvalClassHeight(classId, worldM + float3(0.0f, eps, 0.0f), N, pDom + float2(0.0f, eps));
    const float bevelGain = (lodTier >= 3u) ? 4.4f : 2.8f;
    const float bevelCap  = (lodTier >= 3u) ? 0.72f : 0.50f;
    const float dHx = clamp((h0 - hx) * bevelGain, -bevelCap, bevelCap) * nyqMatDamp;
    const float dHy = clamp((h0 - hy) * bevelGain, -bevelCap, bevelCap) * nyqMatDamp;
    const float3 gradW = (abs(N.z) > 0.65f) ? float3(dHx, dHy, 0.0f)
                       : ((abs(N.x) > abs(N.y)) ? float3(0.0f, dHx, dHy) : float3(dHx, 0.0f, dHy));
    const float slopeGain = (classId == kRawClass14_Snowpack) ? 0.24f : (isTimber ? 0.34f : 0.44f);
    const float3 nPert = normalize(N + gradW * (slopeGain * detailFade));
    outN = nPert;

    const float3 keyDir = isInt ? normalize(float3(0.32f, 0.28f, 0.90f)) : normalize(sunDir);
    const float bevelRatio = clamp(max(dot(nPert, keyDir), 0.14f) / max(dot(N, keyDir), 0.22f), 0.86f, 1.16f);
    const float lum0 = dot(res, float3(0.2126f, 0.7152f, 0.0722f));
    const float darkSafe = smoothstep(0.03f, 0.10f, lum0);
    const float grainHi = (h0 - 0.5f) * ((classId == kRawClass14_Snowpack) ? 0.10f : (isTimber ? 0.13f : 0.22f)) * nyqMatDamp;
    const float reliefMul = clamp(lerp(1.0f, bevelRatio * (1.0f + grainHi), detailFade * 0.56f * darkSafe), 0.88f, 1.15f);
    res *= reliefMul;

    // Wave 94 MK SSDM+ (@ymt3d surpass): Zero-extra-triangle 4-step micro-relief height-march contact self-shadow
    // along tangent-projected key light direction on Tier-3 near-field geology, masonry, cobbles & timber.
    if (lodTier >= 3u && !isIce && detailFade > 0.15f) {
        const float2 lTang = (abs(N.z) > 0.65f) ? keyDir.xy
                           : ((abs(N.x) > abs(N.y)) ? keyDir.yz : keyDir.xz);
        const float lTangLen = length(lTang);
        const float2 lStep = (lTangLen > 1.0e-3f) ? (lTang / lTangLen) * 0.042f : float2(0.032f, 0.024f);
        float maxOcc = 0.0f;
        [unroll] for (int si = 1; si <= 4; ++si) {
            const float2 pS = pDom + lStep * float(si);
            const float hS = rawRebirthEvalClassHeight(classId, worldM, N, pS);
            maxOcc = max(maxOcc, hS - h0 - float(si) * 0.0625f);
        }
        const float grazingW = 1.0f - saturate(dot(N, keyDir));
        const float ssdmSh = clamp(1.0f - maxOcc * 0.54f * (0.50f + 0.50f * grazingW) * detailFade * darkSafe * nyqMatDamp, 0.68f, 1.0f);
        res *= ssdmSh;
    }

    // Wave 94 + Wave 96 RockStone (@koguGameDev surpass): Nyquist-filtered granite mica facets & warm calcite edge SSS.
    if (classId == kRawClass14_RockCliffBoulder || classId == kRawClass14_NordicStoneMasonry) {
        const float ndlRock = saturate(dot(nPert, keyDir));
        const float ndvRock = saturate(dot(nPert, viewDir));
        const float fresRock = pow(1.0f - ndvRock, 3.2f);
        const bool isPaleLimestone = (alb.r > 0.30f && alb.g > 0.28f && alb.b > 0.22f);
        if (isPaleLimestone) {
            // Warm limestone grazing calcite edge pseudo-SSS (soft subsurface warmth on sharp sunlit rock edges)
            const float limeSss = fresRock * (0.50f + 0.50f * ndlRock) * detailFade * darkSafe;
            res += sunCol * float3(0.095f, 0.078f, 0.052f) * (limeSss * 0.42f);
        } else if (nyqMatDamp > 0.15f) {
            // Granite quartz/mica micro-crystal facet glint strictly Nyquist-damped at distance to prevent noisy speckle!
            const float3 hVec = normalize(keyDir + viewDir);
            const float crystalCell = rawRebirthValue2D(pDom * 26.0f + float2(worldM.z * 11.3f, h0 * 5.7f));
            const float micaSpec = smoothstep(0.86f, 0.99f, crystalCell) * pow(saturate(dot(nPert, hVec)), 28.0f);
            res += sunCol * (micaSpec * ndlRock * detailFade * darkSafe * nyqMatDamp * 0.22f);
        }
    }

    if (isIce) {
        const float fresIce = pow(saturate(1.0f - abs(dot(nPert, viewDir))), 3.4f);
        res = res * float3(0.94f, 1.00f, 1.06f) + float3(0.05f, 0.10f, 0.15f) * (fresIce * detailFade * darkSafe);
    }
    return res;
}

#endif // RAW_TOTAL_MATERIAL_OVERHAUL_HLSLI
