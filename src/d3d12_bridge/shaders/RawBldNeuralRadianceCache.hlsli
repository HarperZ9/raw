#pragma once
// RawBldNeuralRadianceCache.hlsli: 3-Cascade (48u/192u/768u) E8 Clipmap + SM 6.9 SER
// Multi-Bounce Diffuse & Roughness-Cone Specular GI + F10 Studio Views 37, 38 & 39.
RWStructuredBuffer<uint4> BldE8RadianceCache : register(u0);

int64_t bld_clamp_q16(int64_t v, int64_t lo, int64_t hi) {
    return (v < lo) ? lo : ((v > hi) ? hi : v);
}

int64_t bld_blend_cascade_radiance_q16(int64_t near_q16, int64_t far_q16, int64_t blend_t_q16) {
    const int64_t t_s = bld_clamp_q16(blend_t_q16, 0, int64_t(65536));
    return ((near_q16 * (int64_t(65536) - t_s)) + (far_q16 * t_s)) / int64_t(65536);
}

int64_t bld_demod_reconstruct_furnace_safe_q16(int64_t irradiance_q16, int64_t albedo_q16, int64_t fresnel_q16) {
    const int64_t f_safe = bld_clamp_q16(fresnel_q16, 1310, int64_t(64225));
    const int64_t alb_eff = bld_clamp_q16(albedo_q16, 0, int64_t(65536) - f_safe);
    return (irradiance_q16 * alb_eff) / int64_t(65536);
}

float bldClipmapCellSize(uint casc) {
    return (casc == 0u) ? 48.0f : ((casc == 1u) ? 192.0f : 768.0f);
}

uint4 fetchCascadeCellTrilinearQ16(uint casc, float3 worldAbs, out bool inBounds) {
    const float cs = bldClipmapCellSize(casc);
    const int3 baseCell = int3(floor(camPosW.xyz / cs));
    const float3 gridF = (worldAbs / cs) - float3(baseCell) + float3(7.5f, 7.5f, 7.5f);
    const int3 c0 = int3(floor(gridF));
    if (any(c0 < 0) || any(c0 > 14)) {
        const int3 cn = int3(floor(worldAbs / cs)) - baseCell + int3(8, 8, 8);
        inBounds = all(cn >= 0) && all(cn <= 15);
        if (!inBounds) { return uint4(0u, 0u, 0u, 0u); }
        return BldE8RadianceCache[(casc << 12u) | uint(cn.x) | (uint(cn.y) << 4u) | (uint(cn.z) << 8u)];
    }
    inBounds = true;
    const float3 f = saturate(gridF - float3(c0));
    const uint baseOff = (casc << 12u);
    float3 acc = 0.0f.xxx;
    uint metaSample = 0u;
    [unroll] for (uint dz = 0u; dz <= 1u; ++dz) {
        [unroll] for (uint dy = 0u; dy <= 1u; ++dy) {
            [unroll] for (uint dx = 0u; dx <= 1u; ++dx) {
                const float w = (dx ? f.x : (1.0f - f.x)) * (dy ? f.y : (1.0f - f.y)) * (dz ? f.z : (1.0f - f.z));
                const uint idx = baseOff | uint(c0.x + int(dx)) | (uint(c0.y + int(dy)) << 4u) | (uint(c0.z + int(dz)) << 8u);
                const uint4 pk = BldE8RadianceCache[idx];
                acc += float3(float(min(pk.x, 262144u)), float(min(pk.y, 262144u)), float(min(pk.z, 262144u))) * w;
                if (dx == 0u && dy == 0u && dz == 0u) { metaSample = pk.w; }
            }
        }
    }
    return uint4(uint(acc.x + 0.5f), uint(acc.y + 0.5f), uint(acc.z + 0.5f), metaSample);
}

uint4 eval3CascadeClipmapQ16(float3 relWorldPos, out uint activeCascOut, out float cascBlendOut) {
    const float3 worldAbs = camPosW.xyz + relWorldPos;
    const float chebDist = max(abs(relWorldPos.x), max(abs(relWorldPos.y), abs(relWorldPos.z)));
    bool ok0 = false, ok1 = false, ok2 = false;
    if (chebDist < 336.0f) {
        const uint4 p0 = fetchCascadeCellTrilinearQ16(0u, worldAbs, ok0);
        if (ok0 && chebDist < 240.0f) { activeCascOut = 0u; cascBlendOut = 0.0f; return p0; }
        const uint4 p1 = fetchCascadeCellTrilinearQ16(1u, worldAbs, ok1);
        if (ok0 && ok1) {
            const float t01 = smoothstep(240.0f, 336.0f, chebDist);
            const int64_t tQ = int64_t(t01 * 65536.0f);
            activeCascOut = (t01 < 0.5f) ? 0u : 1u; cascBlendOut = t01;
            return uint4(
                uint(bld_blend_cascade_radiance_q16(int64_t(p0.x), int64_t(p1.x), tQ)),
                uint(bld_blend_cascade_radiance_q16(int64_t(p0.y), int64_t(p1.y), tQ)),
                uint(bld_blend_cascade_radiance_q16(int64_t(p0.z), int64_t(p1.z), tQ)), p0.w);
        }
    }
    if (chebDist < 1344.0f) {
        const uint4 p1 = fetchCascadeCellTrilinearQ16(1u, worldAbs, ok1);
        if (ok1 && chebDist < 960.0f) { activeCascOut = 1u; cascBlendOut = 0.0f; return p1; }
        const uint4 p2 = fetchCascadeCellTrilinearQ16(2u, worldAbs, ok2);
        if (ok1 && ok2) {
            const float t12 = smoothstep(960.0f, 1344.0f, chebDist);
            const int64_t tQ = int64_t(t12 * 65536.0f);
            activeCascOut = (t12 < 0.5f) ? 1u : 2u; cascBlendOut = t12;
            return uint4(
                uint(bld_blend_cascade_radiance_q16(int64_t(p1.x), int64_t(p2.x), tQ)),
                uint(bld_blend_cascade_radiance_q16(int64_t(p1.y), int64_t(p2.y), tQ)),
                uint(bld_blend_cascade_radiance_q16(int64_t(p1.z), int64_t(p2.z), tQ)), p1.w);
        }
    }
    const uint4 p2 = fetchCascadeCellTrilinearQ16(2u, worldAbs, ok2);
    activeCascOut = ok2 ? 2u : 3u; cascBlendOut = 0.0f;
    return p2;
}

float3 sampleBldE8RadianceFurnaceSafe(float3 relWorldPos, float3 worldN, float3 albedo, float fresnelLuma) {
    uint cascId = 0u; float blendT = 0.0f;
    const uint4 pk = eval3CascadeClipmapQ16(relWorldPos, cascId, blendT);
    if (cascId >= 3u) { return 0.0f.xxx; }
    const int64_t fQ = int64_t(saturate(fresnelLuma) * 65536.0f);
    const int64_t oR = bld_demod_reconstruct_furnace_safe_q16(int64_t(min(pk.x, 262144u)), int64_t(saturate(albedo.r) * 65536.0f), fQ);
    const int64_t oG = bld_demod_reconstruct_furnace_safe_q16(int64_t(min(pk.y, 262144u)), int64_t(saturate(albedo.g) * 65536.0f), fQ);
    const int64_t oB = bld_demod_reconstruct_furnace_safe_q16(int64_t(min(pk.z, 262144u)), int64_t(saturate(albedo.b) * 65536.0f), fQ);
    return float3(float(oR), float(oG), float(oB)) * (saturate(worldN.z * 0.35f + 0.65f) / 65536.0f);
}

// v2.4 Anisotropic 2-Step Specular GI Cone Trace across the 3-Cascade E8 Radiance Clipmap
float3 sampleBldSpecGiConeQ16(float3 relWorldPos, float3 reflDir, float roughness, float fresnelLuma) {
    const float rClamped = saturate(roughness);
    if (rClamped > 0.78f) { return 0.0f.xxx; }
    uint cA = 0u, cB = 0u; float bA = 0.0f, bB = 0.0f;
    const float stepNear = lerp(52.0f, 128.0f, rClamped);
    const float stepFar  = lerp(160.0f, 420.0f, rClamped);
    const uint4 pA = eval3CascadeClipmapQ16(relWorldPos + reflDir * stepNear, cA, bA);
    const uint4 pB = eval3CascadeClipmapQ16(relWorldPos + reflDir * stepFar,  cB, bB);
    if (cA >= 3u && cB >= 3u) { return 0.0f.xxx; }
    const float3 rNear = (cA < 3u) ? (float3(float(min(pA.x, 262144u)), float(min(pA.y, 262144u)), float(min(pA.z, 262144u))) / 65536.0f) : 0.0f.xxx;
    const float3 rFar  = (cB < 3u) ? (float3(float(min(pB.x, 262144u)), float(min(pB.y, 262144u)), float(min(pB.z, 262144u))) / 65536.0f) : rNear;
    const float coneSharp = (1.0f - rClamped * 0.82f);
    return lerp(rNear, rFar, saturate(rClamped * 1.15f)) * (saturate(fresnelLuma) * coneSharp * 0.28f);
}

float3 bldTurboHeatmapRamp(float t) {
    const float x = saturate(t);
    const float3 c0 = float3(0.07f, 0.10f, 0.36f), c1 = float3(0.08f, 0.68f, 0.92f);
    const float3 c2 = float3(0.18f, 0.90f, 0.46f), c3 = float3(0.98f, 0.78f, 0.16f);
    const float3 c4 = float3(1.00f, 0.24f, 0.18f);
    if (x < 0.25f) { return lerp(c0, c1, x * 4.0f); }
    if (x < 0.50f) { return lerp(c1, c2, (x - 0.25f) * 4.0f); }
    if (x < 0.75f) { return lerp(c2, c3, (x - 0.50f) * 4.0f); }
    return lerp(c3, c4, (x - 0.75f) * 4.0f);
}

float3 renderBldE8RadianceHeatmap37(float3 relWorldPos, float3 worldN, float viewZ) {
    uint cascId = 0u; float blendT = 0.0f;
    const uint4 pk = eval3CascadeClipmapQ16(relWorldPos, cascId, blendT);
    const float cs = bldClipmapCellSize(min(cascId, 2u));
    const float3 cellFrac = abs(frac((camPosW.xyz + relWorldPos) / cs) - 0.5f);
    const float edgeGrid = max(smoothstep(0.455f, 0.498f, cellFrac.x), max(smoothstep(0.455f, 0.498f, cellFrac.y), smoothstep(0.455f, 0.498f, cellFrac.z))) * (1.0f - smoothstep(2200.0f, 9500.0f, viewZ));
    const float nContour = 0.44f + 0.56f * saturate(worldN.z * 0.5f + 0.5f);
    if (cascId >= 3u) { return bldTurboHeatmapRamp(saturate(1.0f - viewZ / 24000.0f) * 0.20f) * nContour; }
    const float3 radRgb = float3(float(min(pk.x, 262144u)), float(min(pk.y, 262144u)), float(min(pk.z, 262144u))) / 65536.0f;
    const float conv01 = float((pk.w >> 16u) & 0xFFu) / 255.0f;
    const float gain01 = float((pk.w >> 24u) & 0xFFu) / 255.0f;
    const float heatT = saturate(log2(1.0f + dot(radRgb, float3(0.2126f, 0.7152f, 0.0722f)) * 6.5f) * 0.42f + gain01 * 0.18f);
    return saturate(lerp(bldTurboHeatmapRamp(heatT) * nContour + float3(0.02f, 0.07f, 0.04f) * conv01, float3(0.75f, 0.98f, 1.00f), edgeGrid * 0.78f));
}

float3 renderBldE8ClipmapCascades38(float3 relWorldPos, float3 worldN, float viewZ) {
    uint cascId = 0u; float blendT = 0.0f;
    const uint4 pk = eval3CascadeClipmapQ16(relWorldPos, cascId, blendT);
    const float nShade = 0.38f + 0.62f * saturate(worldN.z * 0.5f + 0.5f);
    if (cascId >= 3u) { return float3(0.05f, 0.07f, 0.16f) * nShade; }
    const float cs = bldClipmapCellSize(cascId);
    const float3 cellFrac = abs(frac((camPosW.xyz + relWorldPos) / cs) - 0.5f);
    const float gridLine = max(smoothstep(0.452f, 0.496f, cellFrac.x), max(smoothstep(0.452f, 0.496f, cellFrac.y), smoothstep(0.452f, 0.496f, cellFrac.z))) * (1.0f - smoothstep(3200.0f, 11500.0f, viewZ));
    const float3 c0Col = float3(0.08f, 0.92f, 0.72f), c1Col = float3(0.98f, 0.76f, 0.16f), c2Col = float3(0.86f, 0.24f, 0.92f);
    const float3 baseTint = (cascId == 0u) ? lerp(c0Col, c1Col, blendT) : ((cascId == 1u) ? lerp(c1Col, c2Col, blendT) : c2Col);
    const float3 radRgb = float3(float(min(pk.x, 262144u)), float(min(pk.y, 262144u)), float(min(pk.z, 262144u))) / 65536.0f;
    return saturate(lerp(baseTint * (nShade * clamp(0.42f + dot(radRgb, float3(0.2126f, 0.7152f, 0.0722f)) * 1.15f, 0.38f, 1.35f)), float3(0.96f, 0.99f, 1.00f), gridLine * 0.80f));
}

// Debug View 39: SM 6.9/6.10 SER Coherence Partition + Cooperative-Vector 2-Bounce Diffuse/Specular GI Visualizer
float3 renderBldSerCoopVecGi39(float3 relWorldPos, float3 worldN, float3 viewDir, float roughness, float viewZ) {
    uint cascId = 0u; float blendT = 0.0f;
    const uint4 pk = eval3CascadeClipmapQ16(relWorldPos, cascId, blendT);
    const float nShade = 0.40f + 0.60f * saturate(worldN.z * 0.5f + 0.5f);
    if (cascId >= 3u) { return float3(0.04f, 0.08f, 0.18f) * nShade; }
    const float serCoh01 = float((pk.w >> 24u) & 0xFFu) / 255.0f;
    const float conv01   = float((pk.w >> 16u) & 0xFFu) / 255.0f;
    const float3 reflDir = reflect(-viewDir, worldN);
    const float3 specCone = sampleBldSpecGiConeQ16(relWorldPos, reflDir, roughness, 0.65f);
    const float3 diffRad  = float3(float(min(pk.x, 262144u)), float(min(pk.y, 262144u)), float(min(pk.z, 262144u))) / 65536.0f;
    const float cs = bldClipmapCellSize(cascId);
    const float3 cellFrac = abs(frac((camPosW.xyz + relWorldPos) / cs) - 0.5f);
    const float wire = max(smoothstep(0.460f, 0.498f, cellFrac.x), max(smoothstep(0.460f, 0.498f, cellFrac.y), smoothstep(0.460f, 0.498f, cellFrac.z))) * (1.0f - smoothstep(2600.0f, 9800.0f, viewZ));
    const float3 serPalette = bldTurboHeatmapRamp(saturate(serCoh01 * 0.62f + dot(diffRad, float3(0.2126f, 0.7152f, 0.0722f)) * 0.38f));
    const float3 combined = serPalette * nShade * (0.72f + 0.45f * conv01) + specCone * float3(0.55f, 0.92f, 1.25f) * 1.65f;
    return saturate(lerp(combined, float3(0.42f, 1.00f, 0.88f), wire * 0.72f));
}
