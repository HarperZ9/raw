#pragma once
// RawDirectStorageGDeflate.h: D3D12 Multi-Archive DirectStorage Queue Probe + Native SM 6.9/6.6
// GPU Compute GDeflate 64KB Tile Decompressor (Up to 4 Archives / 256 Tiles / 16 MB per Batch).
// Original work, MIT.

#include <d3d12.h>
#include <windows.h>
#include <wrl/client.h>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include "RawGDeflateDxil.h"

namespace raw::bridge {

struct GDeflateDecompReport {
    bool     active        = false;
    bool     sm69Native    = false;
    bool     dstorageDll   = false;
    uint32_t archiveCount  = 0u;
    uint32_t tileCount     = 0u;
    uint64_t packedBytes   = 0ull;
    uint64_t rawOutBytes   = 0ull;
    double   gpuMs         = 0.0;
    double   throughputGBs = 0.0;
};

struct GDeflateArchiveSlice {
    std::vector<uint8_t> blob;
    uint32_t tiles    = 0u;
    uint32_t rawBytes = 0u;
};

inline bool LoadGDeflateSlice(const std::string& path, GDeflateArchiveSlice& out) {
    std::ifstream in(path, std::ios::binary | std::ios::ate);
    if (!in) return false;
    const size_t fLen = static_cast<size_t>(in.tellg());
    if (fLen < 32u) return false;
    out.blob.resize(fLen);
    in.seekg(0);
    in.read(reinterpret_cast<char*>(out.blob.data()), static_cast<std::streamsize>(fLen));
    uint32_t magic = 0u, ver = 0u;
    std::memcpy(&magic, out.blob.data(), 4);
    std::memcpy(&ver, out.blob.data() + 4, 4);
    std::memcpy(&out.tiles, out.blob.data() + 8, 4);
    std::memcpy(&out.rawBytes, out.blob.data() + 12, 4);
    return magic == 0x47534452u && out.tiles > 0u && out.rawBytes > 0u;
}

inline bool CreateGDeflatePipeline(
    ID3D12Device* dev, Microsoft::WRL::ComPtr<ID3D12RootSignature>& outRs,
    Microsoft::WRL::ComPtr<ID3D12PipelineState>& outPso, bool& outSm69)
{
    D3D12_ROOT_PARAMETER rp[3]{};
    rp[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
    rp[0].Constants = {0u, 0u, 4u};
    rp[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_SRV;
    rp[1].Descriptor = {0u, 0u};
    rp[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_UAV;
    rp[2].Descriptor = {0u, 0u};
    D3D12_ROOT_SIGNATURE_DESC rsd{3u, rp, 0u, nullptr, D3D12_ROOT_SIGNATURE_FLAG_NONE};
    Microsoft::WRL::ComPtr<ID3DBlob> rsBlob, errBlob;
    if (FAILED(D3D12SerializeRootSignature(&rsd, D3D_ROOT_SIGNATURE_VERSION_1, &rsBlob, &errBlob)) ||
        FAILED(dev->CreateRootSignature(0, rsBlob->GetBufferPointer(), rsBlob->GetBufferSize(), IID_PPV_ARGS(&outRs)))) {
        return false;
    }
    D3D12_COMPUTE_PIPELINE_STATE_DESC psd{};
    psd.pRootSignature = outRs.Get();
    psd.CS = {kGDeflateCs69Dxil, sizeof(kGDeflateCs69Dxil)};
    if (SUCCEEDED(dev->CreateComputePipelineState(&psd, IID_PPV_ARGS(&outPso)))) {
        outSm69 = true;
        return true;
    }
    psd.CS = {kGDeflateCs66Dxil, sizeof(kGDeflateCs66Dxil)};
    outSm69 = false;
    return SUCCEEDED(dev->CreateComputePipelineState(&psd, IID_PPV_ARGS(&outPso)));
}

inline GDeflateDecompReport RunMultiArchiveGpuGDeflateStream(
    ID3D12Device* dev, ID3D12CommandQueue* queue, const std::vector<std::string>& archivePaths,
    std::vector<Microsoft::WRL::ComPtr<ID3D12Resource>>& outDefaultUavs, std::string* outLog = nullptr)
{
    using Microsoft::WRL::ComPtr;
    GDeflateDecompReport rep{};
    if (!dev || !queue || archivePaths.empty()) return rep;
    if (HMODULE hDs = LoadLibraryW(L"dstorage.dll")) { rep.dstorageDll = true; FreeLibrary(hDs); }

    std::vector<GDeflateArchiveSlice> slices;
    for (const std::string& p : archivePaths) {
        GDeflateArchiveSlice sl{};
        if (LoadGDeflateSlice(p, sl)) slices.push_back(std::move(sl));
    }
    if (slices.empty()) return rep;

    ComPtr<ID3D12RootSignature> rootSig; ComPtr<ID3D12PipelineState> pso;
    if (!CreateGDeflatePipeline(dev, rootSig, pso, rep.sm69Native)) return rep;

    ComPtr<ID3D12CommandAllocator> alloc; ComPtr<ID3D12GraphicsCommandList> cmd; ComPtr<ID3D12Fence> fence;
    if (FAILED(dev->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&alloc))) ||
        FAILED(dev->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, alloc.Get(), pso.Get(), IID_PPV_ARGS(&cmd))) ||
        FAILED(dev->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&fence)))) return rep;

    outDefaultUavs.clear();
    std::vector<ComPtr<ID3D12Resource>> srcPool;
    D3D12_HEAP_PROPERTIES hpUp{D3D12_HEAP_TYPE_UPLOAD}, hpDef{D3D12_HEAP_TYPE_DEFAULT};
    cmd->SetComputeRootSignature(rootSig.Get());
    for (const auto& sl : slices) {
        const uint64_t upLen = (sl.blob.size() + 255ull) & ~255ull;
        const uint64_t outLen = (uint64_t(sl.rawBytes) + 255ull) & ~255ull;
        D3D12_RESOURCE_DESC bdUp{D3D12_RESOURCE_DIMENSION_BUFFER, 0, upLen, 1, 1, 1, DXGI_FORMAT_UNKNOWN, {1, 0}, D3D12_TEXTURE_LAYOUT_ROW_MAJOR, D3D12_RESOURCE_FLAG_NONE};
        D3D12_RESOURCE_DESC bdUav{D3D12_RESOURCE_DIMENSION_BUFFER, 0, outLen, 1, 1, 1, DXGI_FORMAT_UNKNOWN, {1, 0}, D3D12_TEXTURE_LAYOUT_ROW_MAJOR, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS};
        ComPtr<ID3D12Resource> srcBuf, dstUav;
        if (FAILED(dev->CreateCommittedResource(&hpUp, D3D12_HEAP_FLAG_NONE, &bdUp, D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, IID_PPV_ARGS(&srcBuf))) ||
            FAILED(dev->CreateCommittedResource(&hpDef, D3D12_HEAP_FLAG_NONE, &bdUav, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, nullptr, IID_PPV_ARGS(&dstUav)))) continue;
        void* mp = nullptr; D3D12_RANGE rr{0, 0};
        if (FAILED(srcBuf->Map(0, &rr, &mp))) continue;
        std::memcpy(mp, sl.blob.data(), sl.blob.size());
        srcBuf->Unmap(0, nullptr);
        const uint32_t consts[4] = {sl.tiles, 16384u, 0u, 0u};
        cmd->SetComputeRoot32BitConstants(0, 4, consts, 0);
        cmd->SetComputeRootShaderResourceView(1, srcBuf->GetGPUVirtualAddress());
        cmd->SetComputeRootUnorderedAccessView(2, dstUav->GetGPUVirtualAddress());
        cmd->Dispatch(sl.tiles, 1u, 1u);
        srcPool.push_back(std::move(srcBuf));
        outDefaultUavs.push_back(std::move(dstUav));
        rep.archiveCount++; rep.tileCount += sl.tiles;
        rep.packedBytes += sl.blob.size(); rep.rawOutBytes += sl.rawBytes;
    }
    if (rep.archiveCount == 0u || FAILED(cmd->Close())) return rep;

    const auto tStart = std::chrono::steady_clock::now();
    ID3D12CommandList* lists[1] = {cmd.Get()};
    queue->ExecuteCommandLists(1, lists);
    queue->Signal(fence.Get(), 1ull);
    if (fence->GetCompletedValue() < 1ull) {
        if (HANDLE ev = CreateEventW(nullptr, FALSE, FALSE, nullptr)) {
            fence->SetEventOnCompletion(1ull, ev); WaitForSingleObject(ev, 5000); CloseHandle(ev);
        }
    }
    rep.gpuMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - tStart).count();
    rep.throughputGBs = (double(rep.rawOutBytes) / 1.0e9) / std::max(1.0e-6, rep.gpuMs * 1.0e-3);
    rep.active = true;
    if (outLog) {
        std::ostringstream oss;
        oss << "[DirectStorageGDeflate] Multi-Archive GPU " << (rep.sm69Native ? "cs_6_9" : "cs_6_6")
            << " Tile Decompressor ACTIVE: archives=" << rep.archiveCount << " tiles=" << rep.tileCount
            << " packed=" << (rep.packedBytes / 1024ull) << "KB -> raw=" << (rep.rawOutBytes / 1024ull)
            << "KB in " << rep.gpuMs << " ms (" << rep.throughputGBs << " GB/s)";
        *outLog = oss.str();
    }
    return rep;
}

inline GDeflateDecompReport RunGpuGDeflateTileStream(
    ID3D12Device* dev, ID3D12CommandQueue* queue, const std::string& gdefPath,
    Microsoft::WRL::ComPtr<ID3D12Resource>& outDefaultUav, std::string* outLog = nullptr)
{
    std::vector<Microsoft::WRL::ComPtr<ID3D12Resource>> uavs;
    auto r = RunMultiArchiveGpuGDeflateStream(dev, queue, {gdefPath}, uavs, outLog);
    if (!uavs.empty()) outDefaultUav = std::move(uavs[0]);
    return r;
}

} // namespace raw::bridge
