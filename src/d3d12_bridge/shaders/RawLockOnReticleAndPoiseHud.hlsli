#ifndef RAW_LOCKON_RETICLE_AND_POISE_HUD_HLSLI
#define RAW_LOCKON_RETICLE_AND_POISE_HUD_HLSLI
// RawLockOnReticleAndPoiseHud.hlsli (v5.2): World-Projected SDF Lock-On Reticle, Opponent Posture
// Micro-Bar, Coupled Stamina Sub-Bar, AI Tactic State Pip, and Golden Riposte Vulnerability Halo.
// Reads Uniform Slot [15] (sentinel 77.0f, negative .w poise encoding so surface decals ignore slot 15).
// Invisible (2 ALU instructions) when unlocked. Original work, MIT. Zero UTF-8 em/en dashes.

float3 rawCompositeLockOnReticleAndPoiseHud(float3 hdrCol, float2 pxCoord) {
    if (abs(impactDecalMeta[15].x - 77.0f) > 0.25f) return hdrCol;
    const float retAlpha = saturate(impactDecalMeta[15].w);
    if (retAlpha <= 0.01f) return hdrCol;

    const float3 camRelChest = impactDecalPosR[15].xyz - camPosW.xyz;
    const float4 scr = screenOf(camRelChest);
    if (scr.w <= 15.0f || !isfinite(scr.x) || !isfinite(scr.y)) return hdrCol;

    const float2 centerPx = scr.xy;
    const float2 d = pxCoord - centerPx;
    if (abs(d.x) > 36.0f || d.y < -40.0f || d.y > 18.0f) return hdrCol;

    // Decode negative-sentinel poiseFrac, packed tactic + stamina, and riposte/hitstop flags
    const float rawW = impactDecalPosR[15].w;
    const float poiseFrac = (rawW < 0.0f) ? saturate(-rawW - 0.001f) : saturate(rawW);
    const float packedTacStam = max(impactDecalMeta[15].y, 0.0f);
    const uint tacticCode = min(uint(floor(packedTacStam)), 4u);
    const float stamFrac = saturate(frac(packedTacStam) / 0.98f);
    const uint flagsInt = uint(round(max(impactDecalMeta[15].z, 0.0f)));
    const float riposteOpen = (flagsInt >= 2u || tacticCode == 4u) ? 1.0f : 0.0f;
    const float hitstopOn = (flagsInt & 1u) ? 1.0f : 0.0f;

    float3 outHdr = hdrCol;

    // 1. Nordic Hollow Diamond Lock-On Pin (expands & glows molten gold when Riposte Counter is open!)
    const float l1 = abs(d.x) + abs(d.y);
    const float targetRad = 6.5f + riposteOpen * 2.2f - hitstopOn * 1.1f;
    const float ringDist = abs(l1 - targetRad);
    const float ringCov = saturate(1.30f - ringDist) * smoothstep(1.6f, 3.0f, max(abs(d.x), abs(d.y)));
    const float centerDot = saturate((1.45f + riposteOpen * 0.85f) - length(d)) * (0.55f + riposteOpen * 0.40f);
    const float pinMask = saturate(ringCov + centerDot) * retAlpha * 0.84f;
    if (pinMask > 0.004f) {
        const float3 ivoryGold = float3(0.95f, 0.88f, 0.70f);
        const float3 riposteGold = float3(1.65f, 1.05f, 0.22f);
        const float3 pinCol = lerp(ivoryGold, riposteGold, saturate(riposteOpen + (1.0f - poiseFrac) * 0.35f));
        outHdr = lerp(outHdr * 0.70f, pinCol, pinMask);
    }

    // 2. Opponent Posture Bar (y = -26 px) + Coupled Stamina Sub-Bar (y = -21 px) + AI Tactic Pip (x = +28 px)
    const float2 barD = pxCoord - float2(centerPx.x, centerPx.y - 26.0f);
    if (abs(barD.x) <= 24.0f && barD.y >= -2.5f && barD.y <= 7.0f) {
        const float scrim = saturate(24.0f - abs(barD.x)) * retAlpha * 0.52f;
        if (abs(barD.y) <= 1.8f) {
            outHdr *= (1.0f - scrim * 0.74f);
            const float uBar = (barD.x + 23.0f) / 46.0f;
            const float fillCov = saturate((poiseFrac - uBar) * 46.0f) * saturate(1.4f - abs(barD.y));
            const float3 pCol = lerp(float3(1.35f, 0.52f, 0.12f), float3(0.92f, 0.86f, 0.72f), poiseFrac);
            outHdr = lerp(outHdr, pCol, saturate(fillCov * retAlpha * 0.88f));
        } else if (abs(barD.y - 4.4f) <= 1.2f) {
            outHdr *= (1.0f - scrim * 0.65f);
            const float uBar = (barD.x + 23.0f) / 46.0f;
            const float fillCov = saturate((stamFrac - uBar) * 46.0f) * saturate(1.0f - abs(barD.y - 4.4f));
            const float3 sCol = lerp(float3(0.85f, 0.32f, 0.24f), float3(0.32f, 0.86f, 0.58f), stamFrac);
            outHdr = lerp(outHdr, sCol, saturate(fillCov * retAlpha * 0.82f));
        }
    }

    // 3. Subtle AI Tactic Indicator Pip (28 px right of posture bar: cyan=GuardRegen, crimson=Feint, gold=Riposte)
    if (tacticCode >= 1u) {
        const float pipDist = length(pxCoord - float2(centerPx.x + 29.0f, centerPx.y - 24.5f));
        const float pipCov = saturate(2.3f - pipDist) * retAlpha * 0.85f;
        if (pipCov > 0.01f) {
            const float3 tacCol = (tacticCode == 4u) ? float3(1.65f, 1.12f, 0.20f)
                                : (tacticCode == 2u) ? float3(0.35f, 0.82f, 1.15f)
                                : (tacticCode == 1u) ? float3(1.30f, 0.30f, 0.28f)
                                                     : float3(0.75f, 0.78f, 0.82f);
            outHdr = lerp(outHdr, tacCol, pipCov);
        }
    }
    return outHdr;
}

#endif // RAW_LOCKON_RETICLE_AND_POISE_HUD_HLSLI
