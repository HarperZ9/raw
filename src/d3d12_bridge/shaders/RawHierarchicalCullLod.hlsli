#ifndef RAW_HIERARCHICAL_CULL_LOD_HLSLI
#define RAW_HIERARCHICAL_CULL_LOD_HLSLI
// RawHierarchicalCullLod.hlsli: Exterior Hold Hierarchical Distance, Roughness,
// Wave-Coherent Shadow-Umbra & Sky-Tile Occlusion Culling (aligned with raw_rayquery_cull_lod.bld).
// Original work, MIT.

// Tier 3 (<7.5m): Full POM + finite-diff micro-bevel; Tier 2 (<12m): 1-tap height + ddx/ddy bevel;
// Tier 1 (<28m): Macro hex breakup only; Tier 0 (>=28m): Zero extra material overhaul cost.
uint rawSelectMaterialLodTier(float viewZ, float roughness, bool isExterior) {
    if (isExterior) {
        if (viewZ > 1960.0f) { return 0u; }
        if (viewZ > 840.0f || roughness > 0.86f) { return 1u; }
        if (viewZ > 525.0f) { return 2u; }
        return 3u;
    }
    if (viewZ > 3400.0f) { return 0u; }
    if (viewZ > 1350.0f) { return 1u; }
    if (viewZ > 680.0f) { return 2u; }
    return 3u;
}

// Temperate vs Arctic Hold climate gate: prevents snowy carryover in Markarth (The Reach),
// Riften, Falkreath, Solitude courtyard, and Whiterun basin unless explicit winter/snow weather is active.
float rawEvalHoldSnowClimateGate(float3 worldAbs, float explicitWeatherSnow, uint seasonOverride) {
    if (seasonOverride == 4u || explicitWeatherSnow > 0.14f) { return 1.0f; }
    // Markarth / The Reach (X < -95,000): craggy temperate canyon, snow-free below high alpine peaks
    if (worldAbs.x < -95000.0f && worldAbs.z < 5200.0f) { return 0.0f; }
    // Riften / The Rift (X > 70,000, Y < 5,000) & Falkreath (Y < -55,000): autumn/pine temperate
    if ((worldAbs.x > 70000.0f && worldAbs.y < 5000.0f && worldAbs.z < 5600.0f) ||
        (worldAbs.y < -55000.0f && worldAbs.z < 4800.0f)) { return 0.0f; }
    // Solitude peninsula & Whiterun plains below snowline (Z < 2,600u, Y < 58,000u unless Eastmarch/Pale/Winterhold)
    const bool isNorthernSnowHold = (worldAbs.y > 58000.0f && worldAbs.x > -25000.0f) ||
                                    (worldAbs.x > 72000.0f && worldAbs.y >= 5000.0f);
    if (!isNorthernSnowHold && worldAbs.z < 2600.0f) { return 0.0f; }
    return smoothstep(2400.0f, 4400.0f, worldAbs.z) * (isNorthernSnowHold ? 0.0f : 1.0f) + (isNorthernSnowHold ? 1.0f : 0.0f);
}

#endif // RAW_HIERARCHICAL_CULL_LOD_HLSLI
