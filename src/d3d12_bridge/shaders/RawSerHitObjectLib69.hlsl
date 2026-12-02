// RawSerHitObjectLib69.hlsl: DXR 1.2 SM 6.9/6.10 HitObject Shader Execution Reordering Library.
RWStructuredBuffer<uint> SerReorderOut : register(u0);

[shader("raygeneration")]
void rg_ser_coherence_probe() {
    uint2 px = DispatchRaysIndex().xy;
    uint cohHint = ((px.x >> 3u) ^ (px.y >> 3u)) & 31u;
    dx::HitObject hit = dx::HitObject::MakeNop();
    dx::MaybeReorderThread(hit, cohHint, 5u);
    if (px.x == 0u && px.y == 0u) {
        SerReorderOut[0] = 0x53455239u | cohHint;
    }
}
