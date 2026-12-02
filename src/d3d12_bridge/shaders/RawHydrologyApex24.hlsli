#ifndef RAW_HYDROLOGY_APEX24_HLSLI
#define RAW_HYDROLOGY_APEX24_HLSLI
// RawHydrologyApex24.hlsli: BuildLang-Calibrated Submerged Riverbed Caustics,
// Steep-Slope Waterfall/Rapids Whitewater Foam, Shoreline Lace & Sea-of-Ghosts Frazil Ice.
// Aligned with raw_water_caustics_foam.bld & Daylight/Commons Cluster D. Original work, MIT.

float3 rawEvalSubmergedBedCaustics24(float3 worldAbs, float waterPlaneZ, float3 sunD, float3 sunCol, float simTimeSec, float viewZ) {
    if (viewZ > 4200.0f || sunD.z <= 0.04f) { return 0.0f.xxx; }
    const float subDepth = waterPlaneZ - worldAbs.z;
    if (subDepth < -4.0f || subDepth > 320.0f) { return 0.0f.xxx; }
    const float shallowRamp = smoothstep(-4.0f, 16.0f, subDepth) * exp(-max(subDepth, 0.0f) / 210.0f);
    const float distFade = 1.0f - smoothstep(2200.0f, 4200.0f, viewZ);
    const float t = simTimeSec * 0.30f;
    const float2 p0 = worldAbs.xy * 0.026f + float2(t * 0.24f, -t * 0.17f);
    const float2 p1 = float2(worldAbs.x * 0.6018f - worldAbs.y * 0.7986f,
                             worldAbs.x * 0.7986f + worldAbs.y * 0.6018f) * 0.043f + float2(-t * 0.19f, t * 0.25f);
    const float cR = pow(saturate(1.0f - abs(sin(p0.x * 3.14159f + cos(p1.y * 2.7f + 0.18f)))), 3.4f);
    const float cG = pow(saturate(1.0f - abs(sin(p0.x * 3.14159f + cos(p1.y * 2.7f)))), 3.4f);
    const float cB = pow(saturate(1.0f - abs(sin(p0.x * 3.14159f + cos(p1.y * 2.7f - 0.18f)))), 3.4f);
    const float3 beerT = exp(-float3(1.52f, 0.94f, 0.86f) * (max(subDepth, 0.0f) * 0.0045f));
    return sunCol * beerT * float3(cR, cG, cB) * (shallowRamp * distFade * sunD.z * 0.62f);
}

float rawEvalWaterfallAndShoreFoam24(float3 worldAbs, float3 surfN, float riverFlowSpd, float depthV, float simTimeSec, float wDist) {
    if (wDist > 5800.0f) { return 0.0f; }
    const float distFade = 1.0f - smoothstep(3800.0f, 5800.0f, wDist);
    // Steep waterfall / chute / Markarth canal / Riverwood weir kinetic whitewater cascade
    const float cascadeSlope = smoothstep(0.91f, 0.58f, surfN.z);
    const float rapidEnergy  = cascadeSlope * saturate(0.45f + riverFlowSpd * 0.95f);
    const float2 streakUv    = worldAbs.xy * 0.048f - float2(0.0f, simTimeSec * 2.1f);
    const float streakTex    = 0.55f + 0.45f * sin(streakUv.x * 4.1f + sin(streakUv.y * 2.6f)) * cos(streakUv.y * 3.3f);
    // Crisp shoreline contact lace on shallow river pebbles & coastal rocks
    const float shoreBand    = (1.0f - smoothstep(2.0f, 20.0f, depthV)) * smoothstep(0.15f, 2.2f, depthV);
    const float laceWave     = 0.5f + 0.5f * sin(depthV * 0.62f - simTimeSec * 1.45f + sin(worldAbs.x * 0.035f + worldAbs.y * 0.029f) * 2.4f);
    return saturate((rapidEnergy * streakTex * 1.25f + shoreBand * laceWave * 0.48f) * distFade);
}

float3 rawApplyNorthernSeaIce24(float3 waterCol, float3 worldAbs, float surfaceTempC, float riverFlowSpd, float depthV, float3 sunCol, float3 ambTop, float wDist) {
    if (wDist > 7500.0f) { return waterCol; }
    const float latFactor  = smoothstep(68000.0f, 102000.0f, worldAbs.y);
    const float coldFactor = smoothstep(-0.5f, -7.5f, surfaceTempC);
    const float iceZone    = max(latFactor, coldFactor * 0.85f) * (1.0f - saturate(riverFlowSpd * 0.80f));
    if (iceZone <= 0.02f) { return waterCol; }
    const float shoreShelf = 1.0f - smoothstep(14.0f, 95.0f, depthV);
    const float2 cellP     = worldAbs.xy * 0.011f;
    const float floeField  = sin(cellP.x * 3.1f + cos(cellP.y * 2.7f)) * cos(cellP.y * 3.4f - sin(cellP.x * 2.3f));
    const float frazilMask = smoothstep(0.18f, 0.66f, floeField * 0.5f + 0.5f + shoreShelf * 0.38f) * iceZone;
    const float3 iceTint   = (ambTop * 0.82f + sunCol * 0.28f) * float3(0.84f, 0.93f, 1.02f);
    return lerp(waterCol, max(waterCol, iceTint), saturate(frazilMask * 0.72f));
}

#endif // RAW_HYDROLOGY_APEX24_HLSLI
