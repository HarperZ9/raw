// RawClusterCullAs69.hlsl: Native SM 6.9/6.10 Amplification Shader for 64v/64t Cluster Culling.
struct ClusterBounds {
    float4 sphereCenterRadius;
    float4 coneAxisCutoff;
};
struct MeshPayload {
    uint clusterIds[32];
};

StructuredBuffer<ClusterBounds> gClusters : register(t0);
cbuffer CullView : register(b0) {
    float4 gCamPosMaxDist;
    float4 gFrustumPlanes[4];
    uint   gTotalClusters;
    uint3  gPad;
};

groupshared MeshPayload s_payload;

[numthreads(32, 1, 1)]
void main(uint gtid : SV_GroupThreadID, uint gid : SV_GroupID) {
    const uint cid = gid.x * 32u + gtid;
    bool vis = false;
    if (cid < gTotalClusters) {
        ClusterBounds cb = gClusters[cid];
        float3 toCluster = cb.sphereCenterRadius.xyz - gCamPosMaxDist.xyz;
        float dist = length(toCluster);
        float3 viewDir = toCluster / max(dist, 1e-4f);
        bool coneOk = dot(viewDir, cb.coneAxisCutoff.xyz) < cb.coneAxisCutoff.w;
        bool rangeOk = (dist - cb.sphereCenterRadius.w) < gCamPosMaxDist.w;
        bool frustOk = true;
        [unroll]
        for (uint p = 0u; p < 4u; ++p) {
            if (dot(float4(cb.sphereCenterRadius.xyz, 1.0f), gFrustumPlanes[p]) < -cb.sphereCenterRadius.w)
                frustOk = false;
        }
        vis = coneOk && rangeOk && frustOk;
    }
    const uint laneOut = WavePrefixCountBits(vis);
    if (vis) s_payload.clusterIds[laneOut] = cid;
    const uint survivorCount = WaveActiveCountBits(vis);
    DispatchMesh(survivorCount, 1, 1, s_payload);
}
