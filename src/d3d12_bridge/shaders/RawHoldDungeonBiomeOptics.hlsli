#ifndef RAW_HOLD_DUNGEON_BIOME_OPTICS_HLSLI
#define RAW_HOLD_DUNGEON_BIOME_OPTICS_HLSLI
// RawHoldDungeonBiomeOptics.hlsli: v5.0 9-Realm Subterranean Dungeon, Hold & DLC Optical Overhaul.
// Covers Nordic Barrows, Dwemer Ruins, Glacial Ice Caverns, Blackreach Bioluminescence, Fort Dawnguard,
// Soul Cairn Necrotic Violet, Forgotten Vale Auroral Limestone, Solstheim Volcanic Ash & Apocrypha Emerald.
// Clean-room MIT. Zero UTF-8 em/en dashes.

#include "RawTotalMaterialOverhaul.hlsli"

static const uint kRawRegion_Whiterun      = 0u;
static const uint kRawRegion_Markarth      = 1u;
static const uint kRawRegion_Solitude      = 2u;
static const uint kRawRegion_Windhelm      = 3u;
static const uint kRawRegion_Riften        = 4u;
static const uint kRawRegion_Dawnstar      = 5u;
static const uint kRawRegion_Falkreath     = 6u;
static const uint kRawRegion_Morthal       = 7u;
static const uint kRawRegion_IceCavern     = 10u;
static const uint kRawRegion_DwemerRuin    = 11u;
static const uint kRawRegion_NordicBarrow  = 12u;
static const uint kRawRegion_MineCaveHold  = 13u;
static const uint kRawRegion_Blackreach    = 14u;
static const uint kRawRegion_SoulCairn     = 15u;
static const uint kRawRegion_ForgottenVale = 16u;
static const uint kRawRegion_SolstheimAsh  = 17u;
static const uint kRawRegion_Apocrypha     = 18u;

uint rawClassifyHoldOrDungeonV50(float3 worldAbs, bool isInt, float3 alb, float3 ambHint, uint baseClass) {
    const float lum = dot(alb, float3(0.2126f, 0.7152f, 0.0722f));
    if (ambHint.g > ambHint.r * 1.12f && ambHint.g > ambHint.b * 1.08f) {
        return kRawRegion_Apocrypha;
    }
    if (ambHint.b > ambHint.g * 1.24f && ambHint.r > ambHint.g * 1.12f && !isInt) {
        return kRawRegion_SoulCairn;
    }
    if (isInt) {
        if ((baseClass == 6u || baseClass == 2u) && alb.b > alb.r * 1.12f && alb.g >= alb.r * 1.02f && lum > 0.22f) { return kRawRegion_IceCavern; }
        if (ambHint.b > ambHint.r * 1.32f && ambHint.g > ambHint.r * 1.08f) { return kRawRegion_Blackreach; }
        if (ambHint.b > ambHint.g * 1.24f && ambHint.r > ambHint.g * 1.12f) { return kRawRegion_SoulCairn; }
        if ((baseClass == 2u && alb.r > alb.b * 1.26f && alb.g > alb.b * 1.10f) ||
            (alb.r > alb.b * 1.38f && lum > 0.16f && baseClass == 1u)) { return kRawRegion_DwemerRuin; }
        if (lum < 0.28f && abs(alb.r - alb.b) < 0.065f) { return kRawRegion_NordicBarrow; }
        return kRawRegion_MineCaveHold;
    }
    if (worldAbs.x > 145000.0f || (ambHint.r > ambHint.b * 1.24f && lum < 0.22f && worldAbs.x > 65000.0f && worldAbs.y < -20000.0f)) {
        return kRawRegion_SolstheimAsh;
    }
    if (worldAbs.x < -135000.0f && worldAbs.y > 35000.0f) { return kRawRegion_ForgottenVale; }
    if (worldAbs.x < -95000.0f) { return kRawRegion_Markarth; }
    if (worldAbs.x < -35000.0f && worldAbs.y > 65000.0f) { return kRawRegion_Solitude; }
    if (worldAbs.x > 85000.0f && worldAbs.y > 10000.0f) { return kRawRegion_Windhelm; }
    if (worldAbs.x > 85000.0f && worldAbs.y <= 10000.0f) { return kRawRegion_Riften; }
    if (worldAbs.y > 95000.0f) { return kRawRegion_Dawnstar; }
    if (worldAbs.y < -65000.0f) { return kRawRegion_Falkreath; }
    if (worldAbs.x < -20000.0f && worldAbs.y > 25000.0f) { return kRawRegion_Morthal; }
    return kRawRegion_Whiterun;
}

uint rawClassifyHoldOrDungeon(float3 worldAbs, bool isInt, float3 alb, uint baseClass) {
    return rawClassifyHoldOrDungeonV50(worldAbs, isInt, alb, 0.05f.xxx, baseClass);
}

float3 rawEvalDungeonDlcBounceFloor(float3 alb, float3 worldN, float3 viewDirW, uint regionId, bool isInt, float viewZ) {
    const float distGate = 1.0f - smoothstep(1400.0f, 3400.0f, viewZ);
    if (distGate <= 0.001f) { return 0.0f.xxx; }
    const float upWrap = 0.55f + 0.45f * saturate(worldN.z * 0.5f + 0.5f);
    const float rim = pow(1.0f - saturate(dot(worldN, viewDirW)), 2.5f);
    float3 bounceTint = 0.0f.xxx;
    if (regionId == kRawRegion_Apocrypha) {
        bounceTint = float3(0.011f, 0.024f, 0.014f) + float3(0.006f, 0.014f, 0.008f) * rim;
    } else if (regionId == kRawRegion_Blackreach) {
        bounceTint = float3(0.009f, 0.020f, 0.028f) + float3(0.006f, 0.015f, 0.020f) * rim;
    } else if (regionId == kRawRegion_SoulCairn) {
        bounceTint = float3(0.016f, 0.011f, 0.026f) + float3(0.010f, 0.006f, 0.016f) * rim;
    } else if (isInt && regionId == kRawRegion_DwemerRuin) {
        bounceTint = float3(0.009f, 0.007f, 0.004f) + float3(0.005f, 0.003f, 0.002f) * rim;
    } else if (isInt && (regionId == kRawRegion_NordicBarrow || regionId == kRawRegion_MineCaveHold)) {
        bounceTint = float3(0.005f, 0.005f, 0.006f) + float3(0.003f, 0.003f, 0.003f) * rim;
    } else if (isInt && regionId == kRawRegion_IceCavern) {
        bounceTint = float3(0.004f, 0.009f, 0.013f);
    }
    return max(alb, 0.08f.xxx) * bounceTint * upWrap * distGate;
}

float3 rawApplyDungeonHoldTint(
    float3 uplifted, float3 worldM, float3 nRebirth, float3 viewDirW,
    uint regionId, uint class14, bool isInt, float nearFade)
{
    const float fres = pow(1.0f - saturate(dot(nRebirth, viewDirW)), 3.0f);
    if (regionId == kRawRegion_Apocrypha) {
        return uplifted * lerp(1.0f.xxx, float3(0.90f, 1.09f, 0.92f), nearFade * 0.34f)
             + uplifted * float3(0.03f, 0.10f, 0.05f) * fres * nearFade;
    }
    if (regionId == kRawRegion_Blackreach) {
        return uplifted * lerp(1.0f.xxx, float3(0.88f, 1.06f, 1.16f), nearFade * 0.32f)
             + uplifted * float3(0.02f, 0.08f, 0.12f) * fres * nearFade;
    }
    if (regionId == kRawRegion_SoulCairn) {
        return uplifted * lerp(1.0f.xxx, float3(1.02f, 0.90f, 1.15f), nearFade * 0.30f);
    }
    if (isInt) {
        if (regionId == kRawRegion_DwemerRuin) {
            return uplifted * lerp(1.0f.xxx, float3(1.09f, 0.97f, 0.82f), nearFade * 0.28f)
                 + uplifted * float3(0.09f, 0.06f, 0.02f) * fres * nearFade;
        }
        if (regionId == kRawRegion_IceCavern) {
            return uplifted * lerp(1.0f.xxx, float3(0.92f, 1.01f, 1.08f), nearFade * 0.24f);
        }
        if (regionId == kRawRegion_NordicBarrow || regionId == kRawRegion_MineCaveHold) {
            const float spark = rawRebirthValue2D(worldM.xy * 15.0f + float2(worldM.z * 5.3f, 2.9f));
            return uplifted * lerp(1.0f.xxx, float3(0.98f, 1.00f, 1.03f) * lerp(0.95f, 1.06f, spark), nearFade * 0.36f);
        }
        return uplifted;
    }
    float3 holdTint = 1.0f.xxx;
    if (regionId == kRawRegion_SolstheimAsh) { holdTint = float3(1.05f, 0.97f, 0.91f); }
    else if (regionId == kRawRegion_ForgottenVale) { holdTint = float3(0.95f, 1.02f, 1.06f); }
    else if (regionId == kRawRegion_Markarth && class14 == kRawClass14_RockCliffBoulder) { holdTint = float3(0.98f, 1.01f, 0.97f); }
    else if (regionId == kRawRegion_Solitude && class14 == kRawClass14_NordicStoneMasonry) { holdTint = float3(1.02f, 1.01f, 0.98f); }
    else if (regionId == kRawRegion_Windhelm && class14 == kRawClass14_NordicStoneMasonry) { holdTint = float3(0.96f, 0.99f, 1.02f); }
    else if (regionId == kRawRegion_Riften && class14 == kRawClass14_TimberWood) { holdTint = float3(1.03f, 0.99f, 0.95f); }
    return uplifted * lerp(1.0f.xxx, holdTint, nearFade * 0.24f);
}

float3 rawApplyUniversalWorldHoldDungeonUplift(
    float3 litIn, float3 alb, float3 worldN, float3 worldAbs, float viewZ,
    float3 sunDirW, float3 sunColW, float3 viewDirW, float rain01,
    uint baseClass, bool isInt, bool isActorOrBotanic, out float3 outPerturbedN)
{
    outPerturbedN = worldN;
    if (isActorOrBotanic || baseClass == 0u || baseClass == 9u || baseClass >= 10u) { return litIn; }
    const float maxZ = isInt ? 3600.0f : 1960.0f;
    if (viewZ > maxZ) { return litIn; }
    const float distM = viewZ * (1.0f / 70.0f);
    const float3 worldM = worldAbs * (1.0f / 70.0f);
    const uint class14 = rawRebirthClassifyPixel14(baseClass, alb, worldN, isInt, false);
    const float2 albGrad = float2(ddx(alb.g), ddy(alb.g));
    const float albLap = abs(albGrad.x) + abs(albGrad.y);
    const float zEdge = (abs(ddx(viewZ)) + abs(ddy(viewZ))) / max(viewZ, 1.0f);
    const float silSafe = 1.0f - smoothstep(0.025f, 0.085f, zEdge);
    float3 nRebirth = worldN;
    const float3 uplifted = rawRebirthApplyTotalMaterialOverhaul(
        litIn, alb, worldN, worldM, distM, sunDirW, sunColW, viewDirW,
        silSafe, albLap, albGrad, rain01, class14, isInt, nRebirth);
    outPerturbedN = nRebirth;
    const uint regionId = rawClassifyHoldOrDungeonV50(worldAbs, isInt, alb, sunColW, baseClass);
    const float3 bounceFloor = rawEvalDungeonDlcBounceFloor(alb, nRebirth, viewDirW, regionId, isInt, viewZ);
    const float nearFade = (1.0f - smoothstep(isInt ? 20.0f : 12.0f, isInt ? 46.0f : 28.0f, distM)) * silSafe;
    if (nearFade <= 0.01f) { return uplifted + bounceFloor; }
    return rawApplyDungeonHoldTint(uplifted, worldM, nRebirth, viewDirW, regionId, class14, isInt, nearFade) + bounceFloor;
}

#endif // RAW_HOLD_DUNGEON_BIOME_OPTICS_HLSLI
