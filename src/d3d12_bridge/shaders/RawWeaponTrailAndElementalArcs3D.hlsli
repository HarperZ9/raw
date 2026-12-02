#ifndef RAW_WEAPON_TRAIL_AND_ELEMENTAL_ARCS_3D_HLSLI
#define RAW_WEAPON_TRAIL_AND_ELEMENTAL_ARCS_3D_HLSLI
// RawWeaponTrailAndElementalArcs3D.hlsli: Depth-Occluded 3D Cubic Catmull-Rom Swept Blade Ribbons,
// Wien Blackbody Fire Arcs (3460K -> 1150K + buoyant embers), Warren-Brandt Crystalline Frost Arcs
// (supercooled Mie vapor + Voronoi rime shards), and Dynamic Surface Bounce Illumination.
// Reads Uniform Slots [10..13] (negative .w sentinels isolate from surface decals [0..9]).
// Original work, MIT. Zero UTF-8 em/en dashes.

float3 rawOctDecodeV70(float2 e) {
    float3 v = float3(e.x, e.y, 1.0f - abs(e.x) - abs(e.y));
    if (v.z < 0.0f) {
        const float2 sgn = float2(v.x >= 0.0f ? 1.0f : -1.0f, v.y >= 0.0f ? 1.0f : -1.0f);
        v.xy = (1.0f - abs(v.yx)) * sgn;
    }
    return normalize(v);
}

float3 rawCatmullRom3V70(float3 p0, float3 p1, float3 p2, float3 p3, float t) {
    const float t2 = t * t;
    const float t3 = t2 * t;
    return 0.5f * ((2.0f * p1) + (-p0 + p2) * t
                 + (2.0f * p0 - 5.0f * p1 + 4.0f * p2 - p3) * t2
                 + (-p0 + 3.0f * p1 - 3.0f * p2 + p3) * t3);
}

bool rawWeaponRibbonActiveV70() {
    return (impactDecalPosR[10].w < -24.0f) && (impactDecalMeta[10].w < -0.015f) && (impactDecalPosR[13].w < -24.0f);
}

float3 rawElementalArcChromaV70(uint elemKind, float uAge01, float vRadial01, float turb) {
    if (elemKind == 1u) {
        // Wien Blackbody Fire Arc: 3500K white-gold leading blade plasma -> 2100K orange -> 1150K deep ember tail
        const float tempK = lerp(3520.0f, 1180.0f, saturate(uAge01 * 0.92f + (1.0f - vRadial01) * 0.28f - turb * 0.16f));
        const float t = tempK * 0.001f;
        const float3 rgb = float3(
            saturate(1.38f * smoothstep(0.82f, 1.80f, t)),
            saturate(1.20f * pow(saturate((t - 0.92f) / 2.40f), 1.42f)),
            saturate(1.15f * pow(saturate((t - 1.55f) / 2.00f), 2.20f))
        );
        return rgb * (0.75f + 2.95f * pow(saturate((t - 0.95f) / 2.55f), 1.95f));
    }
    if (elemKind == 2u) {
        // Warren-Brandt Crystalline Frost Arc: brilliant glacier-cyan core + deep cobalt-sapphire rime edge
        const float3 iceCore = float3(0.72f, 1.48f, 2.35f);
        const float3 rimeTail = float3(0.16f, 0.52f, 1.28f);
        const float facet = smoothstep(0.35f, 0.88f, turb);
        return lerp(rimeTail, iceCore, saturate((1.0f - uAge01 * 0.78f) * vRadial01 + facet * 0.35f));
    }
    if (elemKind == 3u) {
        // Aetherial Shock Arc: ultraviolet-cyan filament core
        return lerp(float3(0.42f, 0.26f, 1.35f), float3(0.95f, 1.55f, 2.60f), saturate((1.0f - uAge01) * vRadial01 + turb * 0.3f));
    }
    // Tempered Steel Air-Shear Ribbon: crisp Mach-edge silver-blue specular glint
    return lerp(float3(0.32f, 0.40f, 0.52f), float3(1.18f, 1.28f, 1.46f), pow(saturate(vRadial01), 3.0f) * (1.0f - uAge01 * 0.7f));
}

float3 rawEvalWeaponArcSurfaceLight(float3 worldPosAbs, float3 worldN) {
    if (!rawWeaponRibbonActiveV70()) return 0.0f.xxx;
    const float3 arcMidW = 0.5f * (impactDecalPosR[10].xyz + impactDecalPosR[11].xyz);
    const float3 toArc = arcMidW - worldPosAbs;
    const float distU = length(toArc);
    if (distU > 560.0f) return 0.0f.xxx;

    const float packed = max(impactDecalMeta[10].z, 0.0f);
    const uint elemKind = min(uint(floor(packed)), 3u);
    const float alpha01 = saturate(-impactDecalMeta[10].w);
    const float3 L = toArc / max(distU, 1.0f);
    const float ndl = max(dot(worldN, L), 0.18f);
    const float atten = saturate(1.0f - distU / 560.0f);
    const float3 tint = (elemKind == 1u) ? float3(2.25f, 0.98f, 0.26f)
                      : (elemKind == 2u) ? float3(0.32f, 0.92f, 1.65f)
                      : (elemKind == 3u) ? float3(0.68f, 0.75f, 1.85f)
                                         : float3(0.35f, 0.42f, 0.55f);
    const float eMult = (elemKind == 0u) ? 0.35f : 1.15f;
    return tint * (ndl * atten * atten * alpha01 * eMult);
}

float3 rawCompositeWeaponTrailAndElementalArcs(float3 hdrCol, float2 pxCoord, float surfaceDepthU) {
    if (!rawWeaponRibbonActiveV70()) return hdrCol;

    float3 tipC[4], hiltC[4];
    float2 bbMin = float2(1.0e6f, 1.0e6f), bbMax = float2(-1.0e6f, -1.0e6f);
    uint validVerts = 0u;
    [unroll]
    for (uint k = 0u; k < 4u; ++k) {
        const float lenU = abs(impactDecalPosR[10u + k].w);
        const float3 dirW = rawOctDecodeV70(impactDecalMeta[10u + k].xy);
        const float3 tW = impactDecalPosR[10u + k].xyz - camPosW.xyz;
        const float3 hW = tW - dirW * lenU;
        tipC[k] = tW;
        hiltC[k] = hW;
        const float4 st = screenOf(tW);
        const float4 sh = screenOf(hW);
        if (st.w > 8.0f && isfinite(st.x) && isfinite(st.y)) { bbMin = min(bbMin, st.xy); bbMax = max(bbMax, st.xy); ++validVerts; }
        if (sh.w > 8.0f && isfinite(sh.x) && isfinite(sh.y)) { bbMin = min(bbMin, sh.xy); bbMax = max(bbMax, sh.xy); ++validVerts; }
    }
    if (validVerts < 4u) return hdrCol;
    if (pxCoord.x < bbMin.x - 42.0f || pxCoord.x > bbMax.x + 42.0f ||
        pxCoord.y < bbMin.y - 42.0f || pxCoord.y > bbMax.y + 42.0f) return hdrCol;

    const float packed = max(impactDecalMeta[10].z, 0.0f);
    const uint elemKind = min(uint(floor(packed)), 3u);
    const float trailAlpha = saturate(-impactDecalMeta[10].w);

    // Extrapolate phantom end-knots so uniform Catmull-Rom sweeps through all 4 recorded knots [0..3]!
    const float3 tPre = tipC[0] + (tipC[0] - tipC[1]);
    const float3 tPost = tipC[3] + (tipC[3] - tipC[2]);
    const float3 hPre = hiltC[0] + (hiltC[0] - hiltC[1]);
    const float3 hPost = hiltC[3] + (hiltC[3] - hiltC[2]);

    float3 ribbonAccum = 0.0f.xxx;
    float2 prevTipS = 0.0f.xx, prevHiltS = 0.0f.xx;
    float prevDepth = 0.0f;
    bool hasPrev = false;

    const uint kSegs = 15u;
    [loop]
    for (uint s = 0u; s <= kSegs; ++s) {
        const float u = float(s) / float(kSegs); // 0 = leading blade edge, 1 = oldest trail tail
        const float segF = u * 3.0f;
        float3 pT, pH;
        if (segF < 1.0f) {
            pT = rawCatmullRom3V70(tPre, tipC[0], tipC[1], tipC[2], segF);
            pH = rawCatmullRom3V70(hPre, hiltC[0], hiltC[1], hiltC[2], segF);
        } else if (segF < 2.0f) {
            pT = rawCatmullRom3V70(tipC[0], tipC[1], tipC[2], tipC[3], segF - 1.0f);
            pH = rawCatmullRom3V70(hiltC[0], hiltC[1], hiltC[2], hiltC[3], segF - 1.0f);
        } else {
            pT = rawCatmullRom3V70(tipC[1], tipC[2], tipC[3], tPost, segF - 2.0f);
            pH = rawCatmullRom3V70(hiltC[1], hiltC[2], hiltC[3], hPost, segF - 2.0f);
        }
        const float4 sT = screenOf(pT);
        const float4 sH = screenOf(pH);
        if (sT.w <= 10.0f || sH.w <= 10.0f) { hasPrev = false; continue; }

        if (hasPrev) {
            const float2 midH = 0.5f * (prevHiltS + sH.xy);
            const float2 midT = 0.5f * (prevTipS + sT.xy);
            const float2 bladeVec = midT - midH;
            const float vRad = saturate(dot(pxCoord - midH, bladeVec) / max(dot(bladeVec, bladeVec), 1.0f));
            const float2 segA = lerp(prevHiltS, prevTipS, vRad);
            const float2 segB = lerp(sH.xy, sT.xy, vRad);
            const float2 chord = segB - segA;
            const float hSeg = saturate(dot(pxCoord - segA, chord) / max(dot(chord, chord), 0.25f));
            const float dPx = length((pxCoord - segA) - chord * hSeg);
            const float halfWidthPx = (elemKind == 0u) ? 2.2f : (3.4f + 3.2f * vRad);
            const float qDepth = lerp(prevDepth, 0.5f * (sT.w + sH.w), hSeg);

            if (dPx <= halfWidthPx * 2.0f && qDepth <= surfaceDepthU + 12.0f) {
                const float uCont = clamp((float(s - 1u) + hSeg) / float(kSegs), 0.0f, 1.0f);
                const float turb = 0.5f + 0.5f * sin(uCont * 26.0f - vRad * 15.0f + camPosW.w * 19.0f)
                                               * cos(uCont * 17.0f + vRad * 21.0f - camPosW.w * 11.0f);
                const float bladeCrescent = pow(smoothstep(0.28f, 0.98f, vRad), elemKind == 0u ? 2.6f : 1.75f);
                const float ageTaper = pow(saturate(1.0f - uCont), elemKind == 0u ? 1.9f : 1.25f);
                const float crossFalloff = exp(-(dPx * dPx) / max(halfWidthPx * halfWidthPx * 0.45f, 0.5f));
                const float w = bladeCrescent * ageTaper * crossFalloff * trailAlpha * 0.42f;
                ribbonAccum = max(ribbonAccum, rawElementalArcChromaV70(elemKind, uCont, vRad, turb) * w * 2.2f) + rawElementalArcChromaV70(elemKind, uCont, vRad, turb) * (w * 0.22f);
            }
        }
        prevTipS = sT.xy; prevHiltS = sH.xy; prevDepth = 0.5f * (sT.w + sH.w); hasPrev = true;
    }

    // Detached Fire Embers (elemKind == 1) or Frost Rime Shards (elemKind == 2) in the wake!
    if (elemKind == 1u || elemKind == 2u) {
        [loop]
        for (uint i = 0u; i < 14u; ++i) {
            const float fi = float(i);
            const float uP = frac(fi * 0.173f + 0.09f);
            const float3 baseW = lerp(tipC[0], tipC[3], uP);
            const float driftZ = (elemKind == 1u ? 18.0f : -12.0f) * uP * (0.5f + frac(sin(fi * 19.7f) * 4375.8f));
            const float3 jit = float3(sin(fi * 7.3f) * 14.0f * uP, cos(fi * 11.1f) * 14.0f * uP, driftZ);
            const float4 sp = screenOf(baseW + jit);
            if (sp.w <= 10.0f || sp.w > surfaceDepthU + 10.0f) continue;
            const float rP = length(pxCoord - sp.xy);
            if (rP > 3.6f) continue;
            const float3 pCol = (elemKind == 1u) ? float3(2.8f, 1.25f, 0.28f) : float3(0.85f, 1.75f, 2.65f);
            ribbonAccum += pCol * (exp(-rP * rP * 0.55f) * (1.0f - uP) * trailAlpha * 0.72f);
        }
    }

    return hdrCol + min(ribbonAccum, float3(7.5f, 6.8f, 7.5f));
}

#endif // RAW_WEAPON_TRAIL_AND_ELEMENTAL_ARCS_3D_HLSLI
