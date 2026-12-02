// RawClusterCullMs69.hlsl: Native SM 6.9/6.10 64v/64t Bindless Meshlet Mesh Shader.
struct MeshPayload {
    uint clusterIds[32];
};
struct MsVertOut {
    float4 pos       : SV_Position;
    float3 worldNrm  : NORMAL0;
    uint   clusterId : BLENDINDICES0;
};

StructuredBuffer<float4> gMeshletVerts : register(t1);
StructuredBuffer<uint>   gMeshletTris  : register(t2);
cbuffer MeshView : register(b0) {
    float4x4 gWorldToClip;
};

[outputtopology("triangle")]
[numthreads(64, 1, 1)]
void main(
    uint gtid : SV_GroupThreadID,
    uint gid  : SV_GroupID,
    in payload MeshPayload pay,
    out vertices MsVertOut verts[64],
    out indices uint3 tris[64])
{
    SetMeshOutputCounts(64, 64);
    const uint cid = pay.clusterIds[gid & 31u];
    const uint vBase = cid * 64u + gtid;
    const float4 vp = gMeshletVerts[vBase];
    verts[gtid].pos = mul(gWorldToClip, float4(vp.xyz, 1.0f));
    verts[gtid].worldNrm = normalize(float3(frac(vp.w * 3.1f), frac(vp.w * 7.3f), 0.75f));
    verts[gtid].clusterId = cid;

    const uint packedTri = gMeshletTris[vBase];
    tris[gtid] = uint3(packedTri & 63u, (packedTri >> 8u) & 63u, (packedTri >> 16u) & 63u);
}
