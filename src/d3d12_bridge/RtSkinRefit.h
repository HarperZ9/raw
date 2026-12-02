#pragma once
// RtSkinRefit.h: Per-Frame DXR 1.2 Skinned Actor BLAS Refit Engine (ALLOW_UPDATE + PERFORM_UPDATE)
// Fed by Live 2-Hop BSFlattenedBoneTree World Matrix Snapshots from raw_engine.dll.
// Original work, MIT.

#include <d3d12.h>
#include <windows.h>
#include <wrl/client.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <unordered_map>

namespace raw::bridge {

struct RawFbtActorSnapMirror {
    uint64_t actorKey          = 0ull;
    float    rootWorldT[3]     = {};
    float    prevRootWorldT[3] = {};
    float    deltaRootT[3]     = {};
    float    pelvisWorldT[3]   = {};
    float    headWorldT[3]     = {};
    float    impulseMagRad     = 0.0f;
    uint32_t boneCount         = 0u;
};

struct RawFbtBridgeSnapMirror {
    uint32_t magic          = 0u;
    uint32_t frameNo        = 0u;
    uint32_t activeActors   = 0u;
    uint32_t ikBones        = 0u;
    uint32_t xpbdBones      = 0u;
    uint32_t updatedNodes   = 0u;
    uint32_t activeImpulses = 0u;
    uint64_t totalImpulses  = 0ull;
    float    peakTorsoRad   = 0.0f;
    float    maxDeltaUnits  = 0.0f;
    RawFbtActorSnapMirror actors[16] = {};
};

inline uint64_t MakeSkinRefitMeshKey(
    uint64_t vbVa, uint64_t ibVa, uint64_t iStart,
    uint32_t indexCount, uint32_t vertexCount, uint32_t record) noexcept
{
    uint64_t h = 1469598103934665603ull;
    auto mix = [&](uint64_t v) { h ^= v; h *= 1099511628211ull; };
    mix(vbVa); mix(ibVa); mix(iStart);
    mix((uint64_t(indexCount) << 32) | vertexCount);
    mix(record);
    return h;
}

class RtSkinRefitEngine {
public:
    static constexpr uint64_t kSeedPoolBytes = 64ull << 20;

    void BeginFrameAndPollFbt() noexcept {
        ++m_frameIndex;
        m_frameRefits     = 0u;
        m_frameSeedBuilds = 0u;
        m_frameTris       = 0ull;
        m_frameBoneSyncs  = 0u;
        using SnapFn = bool(*)(RawFbtBridgeSnapMirror*);
        if (!m_snapFn) {
            if (HMODULE mod = GetModuleHandleA("raw_engine.dll")) {
                m_snapFn = reinterpret_cast<SnapFn>(GetProcAddress(mod, "RAW_GetLiveFbtBridgeSnapshot"));
            }
        }
        RawFbtBridgeSnapMirror tmp{};
        if (m_snapFn && m_snapFn(&tmp) && tmp.magic == 0x37324246u) {
            m_snap = tmp;
            m_hasSnap = true;
        }
    }

    void SyncActorPaletteDelta(float* palette960) noexcept {
        if (!m_hasSnap || !palette960 || m_snap.activeActors == 0u) return;
        float refT[3] = {}; bool found = false;
        for (uint32_t r = 0u; r < 240u; r += 3u) {
            const float* r0 = palette960 + r * 4u;
            const float* r1 = r0 + 4u;
            const float* r2 = r0 + 8u;
            const float nrm = r0[0]*r0[0] + r0[1]*r0[1] + r0[2]*r0[2] + r1[0]*r1[0] + r1[1]*r1[1] + r1[2]*r1[2];
            if (nrm > 0.05f && nrm < 12.0f && std::isfinite(r0[3]) && std::isfinite(r1[3]) && std::isfinite(r2[3])) {
                refT[0] = r0[3]; refT[1] = r1[3]; refT[2] = r2[3];
                found = true; break;
            }
        }
        if (!found) return;
        const uint32_t cnt = std::min<uint32_t>(m_snap.activeActors, 16u);
        for (uint32_t a = 0u; a < cnt; ++a) {
            const auto& ac = m_snap.actors[a];
            const float dx = refT[0] - ac.prevRootWorldT[0], dy = refT[1] - ac.prevRootWorldT[1];
            if (dx * dx + dy * dy > 180.0f * 180.0f) continue;
            const float dm2 = ac.deltaRootT[0]*ac.deltaRootT[0] + ac.deltaRootT[1]*ac.deltaRootT[1] + ac.deltaRootT[2]*ac.deltaRootT[2];
            if (dm2 > 1.0e-4f && dm2 < 64.0f * 64.0f) {
                for (uint32_t r = 0u; r < 240u; r += 3u) {
                    float* row = palette960 + r * 4u;
                    const float nrm = row[0]*row[0] + row[1]*row[1] + row[2]*row[2];
                    if (nrm > 0.05f && nrm < 12.0f) {
                        row[3]  += ac.deltaRootT[0];
                        row[7]  += ac.deltaRootT[1];
                        row[11] += ac.deltaRootT[2];
                    }
                }
            }
            ++m_frameBoneSyncs;
            ++m_totalBoneSyncs;
            break;
        }
    }

    bool BuildOrRefitJobBlas(
        ID3D12Device5* dev, ID3D12GraphicsCommandList4* cl,
        const D3D12_RAYTRACING_GEOMETRY_DESC& g, uint64_t meshKey,
        ID3D12Resource* destPool, uint64_t& blasAt, uint64_t kBlasMax,
        ID3D12Resource* scratchPool, uint64_t& scratchAt, uint64_t kScratchMax,
        uint32_t triCount, uint64_t& outBlasOffset)
    {
        if (!EnsureSeedPool(dev)) return false;
        const auto baseFlags = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_ALLOW_UPDATE |
                               D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_PREFER_FAST_TRACE;
        auto it = m_seeds.find(meshKey);
        if (it != m_seeds.end() && it->second.Matches(g) && (m_frameIndex - it->second.seedFrame) < 120u) {
            const SeedEntry& se = it->second;
            if (blasAt + se.resultBytes > kBlasMax || scratchAt + se.updateScratchBytes > kScratchMax) return false;
            D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_DESC b{};
            b.Inputs.Type = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL;
            b.Inputs.Flags = baseFlags | D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_PERFORM_UPDATE;
            b.Inputs.NumDescs = 1u; b.Inputs.DescsLayout = D3D12_ELEMENTS_LAYOUT_ARRAY; b.Inputs.pGeometryDescs = &g;
            b.SourceAccelerationStructureData  = se.seedGpuVa;
            b.DestAccelerationStructureData    = destPool->GetGPUVirtualAddress() + blasAt;
            b.ScratchAccelerationStructureData = scratchPool->GetGPUVirtualAddress() + scratchAt;
            cl->BuildRaytracingAccelerationStructure(&b, 0, nullptr);
            outBlasOffset = blasAt;
            blasAt += se.resultBytes; scratchAt += se.updateScratchBytes;
            ++m_frameRefits; ++m_totalRefits; m_frameTris += triCount;
            return true;
        }

        D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_INPUTS in{};
        in.Type = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL;
        in.Flags = baseFlags; in.NumDescs = 1u; in.DescsLayout = D3D12_ELEMENTS_LAYOUT_ARRAY; in.pGeometryDescs = &g;
        D3D12_RAYTRACING_ACCELERATION_STRUCTURE_PREBUILD_INFO pre{};
        dev->GetRaytracingAccelerationStructurePrebuildInfo(&in, &pre);
        const uint64_t resBytes = Align256(pre.ResultDataMaxSizeInBytes);
        const uint64_t bldScratch = Align256(pre.ScratchDataSizeInBytes);
        const uint64_t updScratch = std::max<uint64_t>(256ull, Align256(pre.UpdateScratchDataSizeInBytes));
        if (blasAt + resBytes > kBlasMax || scratchAt + bldScratch > kScratchMax) return false;

        uint64_t seedVa = 0ull;
        if (it != m_seeds.end() && it->second.resultBytes >= resBytes) {
            seedVa = it->second.seedGpuVa;
        } else if (m_seedUsed + resBytes <= kSeedPoolBytes) {
            seedVa = m_seedPool->GetGPUVirtualAddress() + m_seedUsed;
            m_seedUsed += resBytes;
        }

        if (seedVa != 0ull) {
            D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_DESC b{};
            b.Inputs = in; b.DestAccelerationStructureData = seedVa;
            b.ScratchAccelerationStructureData = scratchPool->GetGPUVirtualAddress() + scratchAt;
            cl->BuildRaytracingAccelerationStructure(&b, 0, nullptr);
            D3D12_RESOURCE_BARRIER ub{}; ub.Type = D3D12_RESOURCE_BARRIER_TYPE_UAV; ub.UAV.pResource = m_seedPool.Get();
            cl->ResourceBarrier(1, &ub);
            cl->CopyRaytracingAccelerationStructure(destPool->GetGPUVirtualAddress() + blasAt, seedVa,
                                                    D3D12_RAYTRACING_ACCELERATION_STRUCTURE_COPY_MODE_CLONE);
            m_seeds[meshKey] = {seedVa, resBytes, updScratch, g.Triangles.VertexCount, g.Triangles.IndexCount, uint32_t(g.Flags), m_frameIndex};
            ++m_frameSeedBuilds; ++m_totalSeedBuilds;
        } else {
            in.Flags = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_PREFER_FAST_BUILD;
            D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_DESC b{};
            b.Inputs = in; b.DestAccelerationStructureData = destPool->GetGPUVirtualAddress() + blasAt;
            b.ScratchAccelerationStructureData = scratchPool->GetGPUVirtualAddress() + scratchAt;
            cl->BuildRaytracingAccelerationStructure(&b, 0, nullptr);
        }
        outBlasOffset = blasAt;
        blasAt += resBytes; scratchAt += bldScratch; m_frameTris += triCount;
        return true;
    }

    void EndFrameLog(void (*logFn)(const char*, ...)) noexcept {
        if (!logFn || (m_frameRefits == 0u && m_frameSeedBuilds == 0u)) return;
        if (m_frameIndex == 4u || m_frameIndex == 30u || (m_frameIndex % 120u) == 0u) {
            logFn("[RT] DXR 1.2 Skinned Actor BLAS Refit ACTIVE: refits=%llu seedBuilds=%llu frameRefits=%u selfShadowTris=%llu "
                  "paletteSyncs=%llu | FBT bridge: actors=%u ik=%u xpbd=%u upd=%u hitImpulses=%llu peakRad=%.3f",
                  (unsigned long long)m_totalRefits, (unsigned long long)m_totalSeedBuilds, m_frameRefits,
                  (unsigned long long)m_frameTris, (unsigned long long)m_totalBoneSyncs,
                  m_snap.activeActors, m_snap.ikBones, m_snap.xpbdBones, m_snap.updatedNodes,
                  (unsigned long long)m_snap.totalImpulses, m_snap.peakTorsoRad);
        }
    }

private:
    struct SeedEntry {
        uint64_t seedGpuVa = 0ull, resultBytes = 0ull, updateScratchBytes = 0ull;
        uint32_t vertexCount = 0u, indexCount = 0u, flags = 0u, seedFrame = 0u;
        bool Matches(const D3D12_RAYTRACING_GEOMETRY_DESC& g) const noexcept {
            return vertexCount == g.Triangles.VertexCount && indexCount == g.Triangles.IndexCount && flags == uint32_t(g.Flags);
        }
    };
    static constexpr uint64_t Align256(uint64_t v) noexcept { return (v + 255ull) & ~255ull; }
    bool EnsureSeedPool(ID3D12Device5* dev) {
        if (m_seedPool) return true;
        if (!dev) return false;
        D3D12_HEAP_PROPERTIES hp{D3D12_HEAP_TYPE_DEFAULT};
        D3D12_RESOURCE_DESC d{};
        d.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER; d.Width = kSeedPoolBytes;
        d.Height = 1; d.DepthOrArraySize = 1; d.MipLevels = 1; d.SampleDesc.Count = 1;
        d.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR; d.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
        return SUCCEEDED(dev->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &d,
                         D3D12_RESOURCE_STATE_RAYTRACING_ACCELERATION_STRUCTURE, nullptr, IID_PPV_ARGS(&m_seedPool)));
    }
    Microsoft::WRL::ComPtr<ID3D12Resource> m_seedPool;
    uint64_t m_seedUsed = 0ull, m_totalRefits = 0ull, m_totalSeedBuilds = 0ull, m_frameTris = 0ull, m_totalBoneSyncs = 0ull;
    uint32_t m_frameIndex = 0u, m_frameRefits = 0u, m_frameSeedBuilds = 0u, m_frameBoneSyncs = 0u;
    bool m_hasSnap = false;
    RawFbtBridgeSnapMirror m_snap{};
    bool (*m_snapFn)(RawFbtBridgeSnapMirror*) = nullptr;
    std::unordered_map<uint64_t, SeedEntry> m_seeds;
};

} // namespace raw::bridge
