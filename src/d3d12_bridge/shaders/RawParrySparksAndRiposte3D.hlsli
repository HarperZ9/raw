#ifndef RAW_PARRY_SPARKS_AND_RIPOSTE_3D_HLSLI
#define RAW_PARRY_SPARKS_AND_RIPOSTE_3D_HLSLI
// RawParrySparksAndRiposte3D.hlsli: Ballistic Planckian Steel-on-Steel Parry Sparks (32 anisotropic
// carbon-steel particles with gravity, specular ground bounce, depth-buffer occlusion & velocity streaks)
// plus Golden Riposte Shock-Ring & Dynamic Surface Bounce Light from Uniform Slot [14].
// Original work, MIT. Zero UTF-8 em/en dashes.

float3 rawPlanckSparkRgb(float tempK) {
    // Physical Wien/Planck blackbody chromaticity fit for incandescent carbon-steel sparks (1100K..3600K)
    const float t = clamp(tempK, 1000.0f, 3800.0f) * 0.001f;
    const float r = saturate(1.35f * smoothstep(0.85f, 1.85f, t));
    const float g = saturate(1.18f * pow(saturate((t - 0.95f) / 2.45f), 1.45f));
    const float b = saturate(1.12f * pow(saturate((t - 1.55f) / 2.05f), 2.25f));
    const float lumBoost = 0.55f + 2.85f * pow(saturate((t - 1.0f) / 2.5f), 2.1f);
    return float3(r, g, b) * lumBoost;
}

float3 rawEvalParryClashSurfaceLight(float3 worldPosAbs, float3 worldN) {
    if (abs(impactDecalMeta[14].x - 88.0f) > 0.25f) return 0.0f.xxx;
    const float age = impactDecalMeta[14].y;
    const float energyJ = abs(impactDecalPosR[14].w);
    if (age < 0.0f || age > 0.55f || energyJ < 2.0f) return 0.0f.xxx;

    const float3 clashW = impactDecalPosR[14].xyz;
    const float3 toLight = clashW - worldPosAbs;
    const float distU = length(toLight);
    if (distU > 520.0f) return 0.0f.xxx;

    const float3 L = toLight / max(distU, 1.0f);
    const float ndl = max(dot(worldN, L), 0.15f);
    const float atten = saturate(1.0f - distU / 520.0f);
    const float flashEnv = exp(-age * 7.5f) * saturate(energyJ / 140.0f);
    return rawPlanckSparkRgb(3250.0f - age * 2800.0f) * (ndl * atten * atten * flashEnv * 1.35f);
}

float3 rawCompositeParrySparksAndRiposte(float3 hdrCol, float2 pxCoord, float surfaceDepthU) {
    if (abs(impactDecalMeta[14].x - 88.0f) > 0.25f) return hdrCol;
    const float age = impactDecalMeta[14].y;
    const float energyJ = abs(impactDecalPosR[14].w);
    if (age < 0.0f || age > 0.85f || energyJ < 2.0f) return hdrCol;

    const float3 clashCamRel = impactDecalPosR[14].xyz - camPosW.xyz;
    const float4 scrCenter = screenOf(clashCamRel);
    if (scrCenter.w <= 12.0f || !isfinite(scrCenter.x) || !isfinite(scrCenter.y)) return hdrCol;
    if (length(pxCoord - scrCenter.xy) > 360.0f) return hdrCol; // Fast tile early-out!

    const float yaw = impactDecalMeta[14].z;
    const float ripShock = saturate(impactDecalMeta[14].w);
    const float3 rightDir = float3(cos(yaw), -sin(yaw), 0.0f);
    const float3 fwdDir   = float3(sin(yaw),  cos(yaw), 0.0f);
    const float3 upDir    = float3(0.0f, 0.0f, 1.0f);
    const float energyScale = clamp(sqrt(energyJ / 110.0f), 0.55f, 1.65f);

    float3 sparkAccum = 0.0f.xxx;

    // 1. Core clash flash + Riposte refractive gold shock-ring at t = 0..180ms
    if (age < 0.22f && scrCenter.w <= surfaceDepthU + 18.0f) {
        const float rPx = length(pxCoord - scrCenter.xy);
        const float coreGlow = exp(-rPx * rPx * 0.018f) * exp(-age * 22.0f) * energyScale;
        sparkAccum += rawPlanckSparkRgb(3550.0f) * coreGlow * 1.4f;
        if (ripShock > 0.02f) {
            const float ringRad = 12.0f + age * 290.0f;
            const float ringMask = exp(-abs(rPx - ringRad) * 0.42f) * (1.0f - age / 0.22f) * ripShock;
            sparkAccum += float3(1.85f, 1.28f, 0.42f) * ringMask;
        }
    }

    // 2. 32 Ballistic Anisotropic Steel-on-Steel Sparks with Gravity & Floor Bounce (1m = 70 Skyrim units)
    const float dtStreak = 0.014f;
    const float t0 = max(0.0f, age - dtStreak);
    const float t1 = age;
    const float floorRelZ = -96.0f; // Approximate ground plane relative to chest-height blade clash

    [loop]
    for (uint i = 0u; i < 32u; ++i) {
        const float fi = float(i);
        const float phi = fi * 2.3999632f; // Golden angle
        const float u1 = frac(sin(fi * 12.9898f + 78.233f) * 43758.5453f);
        const float u2 = frac(sin(fi * 39.3467f + 11.135f) * 24634.6345f);
        const float life = 0.28f + 0.54f * u1;
        if (t1 > life) continue;

        const float speedU = (240.0f + 580.0f * u2) * energyScale;
        // Bi-lobed tangent deflection fan along blade edge + upward shower
        const float coneSide = (i & 1u) ? 1.0f : -1.0f;
        const float3 vDir = normalize(
            rightDir * (coneSide * (0.45f + 0.55f * cos(phi)))
            + upDir * (0.25f + 0.75f * abs(sin(phi * 0.7f)))
            - fwdDir * (0.18f + 0.32f * u1)
        );
        const float3 v0 = vDir * speedU;
        const float gravU = 686.7f; // 9.81 m/s^2 * 70 units/m

        float3 pos0 = v0 * t0 + float3(0.0f, 0.0f, -0.5f * gravU * t0 * t0);
        float3 pos1 = v0 * t1 + float3(0.0f, 0.0f, -0.5f * gravU * t1 * t1);
        if (pos0.z < floorRelZ) pos0.z = floorRelZ + abs(pos0.z - floorRelZ) * 0.44f;
        if (pos1.z < floorRelZ) pos1.z = floorRelZ + abs(pos1.z - floorRelZ) * 0.44f;

        const float4 s0 = screenOf(clashCamRel + pos0);
        const float4 s1 = screenOf(clashCamRel + pos1);
        if (s1.w <= 10.0f || s1.w > surfaceDepthU + 12.0f) continue;

        // Distance from pixel to motion-blurred 2D spark capsule segment [s0.xy, s1.xy]
        const float2 seg = s1.xy - s0.xy;
        const float segLen2 = max(dot(seg, seg), 0.25f);
        const float h = saturate(dot(pxCoord - s0.xy, seg) / segLen2);
        const float distPx = length((pxCoord - s0.xy) - seg * h);
        const float radiusPx = clamp(920.0f / max(s1.w, 120.0f), 0.85f, 2.35f);
        if (distPx > radiusPx * 2.4f) continue;

        const float tempK = lerp(3480.0f, 1220.0f, saturate(t1 / life));
        const float core = exp(-(distPx * distPx) / max(radiusPx * radiusPx * 0.55f, 0.2f));
        const float fade = saturate(1.0f - t1 / life) * (0.65f + 0.35f * h);
        sparkAccum += rawPlanckSparkRgb(tempK) * (core * fade * 0.92f);
    }

    return hdrCol + min(sparkAccum, float3(8.0f, 6.5f, 4.5f));
}

#endif // RAW_PARRY_SPARKS_AND_RIPOSTE_3D_HLSLI
