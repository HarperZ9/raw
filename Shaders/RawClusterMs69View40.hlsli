#ifndef RAW_CLUSTER_MS69_VIEW40_HLSLI
#define RAW_CLUSTER_MS69_VIEW40_HLSLI
// RawClusterMs69View40.hlsli: SM 6.9/6.10 64v/64t Mesh-Shader Cluster Cone/Hi-Z & 1024-SRV Visualizer.
float3 renderBldClusterMs69View40(float3 relWorldPos, float3 worldNormal, float3 viewDir, float viewZ) {
    const float3 worldAbs = camPosW.xyz + relWorldPos;
    const int3 clusterCell = int3(floor(worldAbs / 64.0f));
    const uint cid = uint(clusterCell.x * 73856093 ^ clusterCell.y * 19349663 ^ clusterCell.z * 83492791);
    const uint srvSlot = cid & 1023u;
    const float coneDot = saturate(dot(normalize(worldNormal), normalize(viewDir)) * 0.65f + 0.35f);
    const float hizBand = saturate(log2(max(1.0f, viewZ / 160.0f)) / 7.0f);
    const float3 pal = float3(
        0.16f + 0.78f * float((cid >> 0u) & 7u) / 7.0f,
        0.22f + 0.74f * float((cid >> 3u) & 7u) / 7.0f,
        0.28f + 0.68f * float((srvSlot >> 5u) & 7u) / 7.0f);
    const float3 gridF = abs(frac(worldAbs / 64.0f) - 0.5f);
    const float edge = smoothstep(0.455f, 0.496f, max(gridF.x, max(gridF.y, gridF.z))) * (1.0f - smoothstep(2600.0f, 9600.0f, viewZ));
    const float3 baseCol = pal * (0.38f + 0.82f * coneDot) * lerp(1.12f, 0.52f, hizBand);
    return saturate(lerp(baseCol, float3(0.12f, 0.98f, 0.84f), edge * 0.75f));
}
#endif
