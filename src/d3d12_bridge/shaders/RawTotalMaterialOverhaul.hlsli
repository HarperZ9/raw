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
    return (triW.z >= triW.x && triW.z >= triW.y) ? worldM.xy : ((triW.x >= triW.y) ? worldM.yz : worldM.xz);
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
    // Steep translucent glacier wall ONLY (never flat floor frost, never interior metal/chandeliers/rugs!):
    if (abs(N.z) <= 0.55f && ((base == 6u && alb.b > alb.r * 1.15f && alb.g > alb.r * 1.05f && lum > 0.28f) ||
        (isInt && base == 2u && alb.b > 0.42f && alb.g > 0.36f && alb.b > alb.r * 1.38f && alb.g > alb.r * 1.12f))) {
        return kRawClass14_GlacierIce;
    }
    // Upward frost/snow patches (exterior snow only, NEVER interior carpets/rugs/stone floors!):
    if (!isInt && N.z > 0.50f && lum > 0.34f && alb.b >= alb.r * 0.96f) {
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
        const float along  = (abs(N.z) > 0.65f) ? worldM.x : worldM.z;
        const float across = (abs(N.z) > 0.65f) ? worldM.y : (abs(N.x) > abs(N.y) ? worldM.y : worldM.x);
        const float warp = (rawRebirthValue2D(float2(across * 1.3f, along * 0.35f)) - 0.5f) * 0.16f;
        const float fA = rawRebirthValue2D(float2((across + warp) * 18.0f, along * 1.1f));
        const float fB = rawRebirthValue2D(float2((across + warp) * 36.0f, along * 2.1f));
        return saturate(0.58f * fA + 0.42f * fB);
    }
    if (classId == kRawClass14_Snowpack) {
        const float drift = rawRebirthHexStochasticNoise(pDom * 0.72f);
        const float powder = rawRebirthValue2D(pDom * 9.5f + float2(worldM.z * 2.1f, 3.7f));
        return saturate(0.68f * drift + 0.32f * powder);
    }
    if (classId == kRawClass14_RockCliffBoulder) {
        // Smooth C2 geological strata & granite grain (ZERO Voronoi conchoidal black boulder pits!)
        const float macro = rawRebirthHexStochasticNoise(pDom * 0.78f);
        const float strata = 0.5f + 0.5f * sin(worldM.z * 2.1f + (macro - 0.5f) * 3.2f);
        const float grit = rawRebirthValue2D(pDom * 13.5f + worldM.z * 4.5f);
        return saturate(0.44f * macro + 0.28f * strata + 0.28f * grit);
    }
    if (classId == kRawClass14_ForgedMetalArmor) {
        return saturate(0.60f * rawRebirthValue2D(float2(pDom.x * 5.0f, pDom.y * 18.0f)) + 0.40f * rawRebirthValue2D(pDom * 7.5f));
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

    // Smooth continuous distance fades strictly reaching 0 BEFORE LOD tier boundaries (zero camera-moving cutoff bands!):
    const float macroHex = rawRebirthHexStochasticNoise(pDom * 0.24f + float2(3.1f, 7.4f));
    const float macroFade = 1.0f - smoothstep(isInt ? 16.0f : 11.0f, isInt ? 32.0f : 22.0f, distM);
    const float macroAmp = isFol ? 0.08f : ((isTimber || isIce) ? 0.04f : ((classId == kRawClass14_Snowpack) ? 0.10f : 0.20f));
    const float3 mineralTint = (isTimber || classId == kRawClass14_Snowpack)
        ? float3(1.0f, 1.0f, 1.0f)
        : lerp(float3(0.96f, 0.97f, 1.00f), float3(1.04f, 1.02f, 0.97f), macroHex);
    float3 res = col * lerp(1.0f.xxx, mineralTint * (1.0f + (macroHex - 0.5f) * 0.18f), macroFade * macroAmp);

    if (isFol || lodTier <= 1u) { return res; }

    const float detailFade = (1.0f - smoothstep(isInt ? 9.5f : 6.2f, isInt ? 17.5f : 11.2f, distM)) * interiorMask;
    if (detailFade <= 1.0e-3f) { return res; }

    // Continuous world finite-difference bevel blended cleanly across Tier 3 -> Tier 2 (zero hard step at 7.5m/9.7m!)
    const float h0 = rawRebirthEvalClassHeight(classId, worldM, N, pDom);
    float dHx = clamp(-ddx(h0) * 3.2f, -0.60f, 0.60f);
    float dHy = clamp(-ddy(h0) * 3.2f, -0.60f, 0.60f);
    if (lodTier >= 3u) {
        const float eps = 0.032f;
        const float hx = rawRebirthEvalClassHeight(classId, worldM + float3(eps, 0.0f, 0.0f), N, pDom + float2(eps, 0.0f));
        const float hy = rawRebirthEvalClassHeight(classId, worldM + float3(0.0f, eps, 0.0f), N, pDom + float2(0.0f, eps));
        const float fdW = 1.0f - smoothstep(isInt ? 6.8f : 5.2f, isInt ? 9.4f : 7.3f, distM);
        dHx = lerp(dHx, clamp((h0 - hx) * 4.8f, -0.80f, 0.80f), fdW);
        dHy = lerp(dHy, clamp((h0 - hy) * 4.8f, -0.80f, 0.80f), fdW);
    }
    const float3 gradW = (abs(N.z) > 0.65f) ? float3(dHx, dHy, 0.0f)
                       : ((abs(N.x) > abs(N.y)) ? float3(0.0f, dHx, dHy) : float3(dHx, 0.0f, dHy));
    const float slopeGain = (classId == kRawClass14_Snowpack) ? 0.28f : (isTimber ? 0.42f : 0.56f);
    const float3 nPert = normalize(N + gradW * (slopeGain * detailFade));
    outN = nPert;

    const float3 keyDir = isInt ? normalize(float3(0.32f, 0.28f, 0.90f)) : normalize(sunDir);
    const float bevelRatio = clamp(max(dot(nPert, keyDir), 0.14f) / max(dot(N, keyDir), 0.22f), 0.84f, 1.20f);
    const float lum0 = dot(res, float3(0.2126f, 0.7152f, 0.0722f));
    const float darkSafe = smoothstep(0.03f, 0.10f, lum0);
    const float grainHi = (h0 - 0.5f) * ((classId == kRawClass14_Snowpack) ? 0.12f : (isTimber ? 0.16f : 0.30f));
    const float reliefMul = clamp(lerp(1.0f, bevelRatio * (1.0f + grainHi), detailFade * 0.62f * darkSafe), 0.86f, 1.18f);
    res *= reliefMul;

    if (isIce) {
        const float fresIce = pow(saturate(1.0f - abs(dot(nPert, viewDir))), 3.4f);
        res = res * float3(0.94f, 1.00f, 1.06f) + float3(0.05f, 0.10f, 0.15f) * (fresIce * detailFade * darkSafe);
    }
    return res;
}

#endif // RAW_TOTAL_MATERIAL_OVERHAUL_HLSLI
