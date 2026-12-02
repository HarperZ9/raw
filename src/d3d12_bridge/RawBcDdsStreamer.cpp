// RawBcDdsStreamer.cpp: Win32 Memory-Mapped 4,096-Archetype (8,192 SRV) BC7/BC5 DDS
// Bindless Streamer + 8-Archive 512-Tile GPU GDeflate + 15-Region Hold/Apocrypha/SoulCairn/Vale LRU.
// Original work, MIT.
#include "RawBcDdsStreamer.h"
#include "RawDirectStorageGDeflate.h"

#include <windows.h>

#include <algorithm>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <unordered_map>

namespace raw::bridge {
namespace {
namespace fs = std::filesystem;
using Microsoft::WRL::ComPtr;

#pragma pack(push, 1)
struct DdsHeader148 {
    uint32_t magic, size, flags, height, width, pitch, depth, mipMapCount;
    uint32_t reserved1[11], pfSize, pfFlags;
    char     pfFourCC[4];
    uint32_t pfBitCount, pfMasks[4], caps[4], reserved2;
    uint32_t dxgiFormat, resourceDimension, miscFlag, arraySize, miscFlags2;
};
#pragma pack(pop)
static_assert(sizeof(DdsHeader148) == 148u, "DX10 DDS header size");

struct MappedFileView {
    HANDLE         hFile = INVALID_HANDLE_VALUE;
    HANDLE         hMap  = nullptr;
    const uint8_t* data  = nullptr;
    size_t         size  = 0u;
    ~MappedFileView() {
        if (data) UnmapViewOfFile(data);
        if (hMap) CloseHandle(hMap);
        if (hFile != INVALID_HANDLE_VALUE) CloseHandle(hFile);
    }
};

bool MapReadOnlyFile(const std::string& path, MappedFileView& out) noexcept {
    out.hFile = CreateFileA(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
    if (out.hFile == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER sz{};
    if (!GetFileSizeEx(out.hFile, &sz) || sz.QuadPart <= 148) return false;
    out.size = static_cast<size_t>(sz.QuadPart);
    out.hMap = CreateFileMappingW(out.hFile, nullptr, PAGE_READONLY, 0, 0, nullptr);
    out.data = out.hMap ? static_cast<const uint8_t*>(MapViewOfFile(out.hMap, FILE_MAP_READ, 0, 0, 0)) : nullptr;
    return out.data != nullptr;
}

uint64_t AlignUp(uint64_t v, uint64_t a) noexcept { return (v + a - 1ull) & ~(a - 1ull); }

bool StageMappedMips(const uint8_t* data, size_t fileLen, DXGI_FORMAT fmt, uint32_t startMip,
                     uint32_t& outW, uint32_t& outH, uint32_t& outMips,
                     std::vector<D3D12_PLACED_SUBRESOURCE_FOOTPRINT>& fp,
                     std::vector<uint8_t>& stageBuf, uint64_t& gpuBytes) {
    DdsHeader148 h{};
    std::memcpy(&h, data, sizeof h);
    if (h.magic != 0x20534444u || std::memcmp(h.pfFourCC, "DX10", 4) != 0) return false;
    if (static_cast<DXGI_FORMAT>(h.dxgiFormat) != fmt || h.width == 0u || h.height == 0u) return false;
    const uint32_t totalMips = std::clamp(h.mipMapCount, 1u, 12u);
    const uint32_t firstMip = std::min(startMip, totalMips - 1u);
    outW = std::max(1u, h.width >> firstMip); outH = std::max(1u, h.height >> firstMip);
    outMips = totalMips - firstMip;
    fp.resize(outMips);
    size_t srcOff = sizeof(DdsHeader148);
    for (uint32_t m = 0u; m < firstMip; ++m) {
        srcOff += size_t(std::max(1u, (std::max(1u, h.width >> m) + 3u) / 4u) * 16u) * std::max(1u, (std::max(1u, h.height >> m) + 3u) / 4u);
    }
    uint64_t dstOff = 0ull; gpuBytes = 0ull;
    for (uint32_t m = 0u; m < outMips; ++m) {
        const uint32_t mw = std::max(1u, outW >> m), mh = std::max(1u, outH >> m);
        const uint32_t bx = std::max(1u, (mw + 3u) / 4u), by = std::max(1u, (mh + 3u) / 4u);
        const uint32_t srcPitch = bx * 16u, dstPitch = static_cast<uint32_t>(AlignUp(srcPitch, D3D12_TEXTURE_DATA_PITCH_ALIGNMENT));
        const size_t mipBytes = size_t(srcPitch) * size_t(by);
        if (srcOff + mipBytes > fileLen) return false;
        dstOff = AlignUp(dstOff, D3D12_TEXTURE_DATA_PLACEMENT_ALIGNMENT);
        fp[m].Offset = dstOff; fp[m].Footprint = {fmt, mw, mh, 1u, dstPitch};
        const uint64_t needed = dstOff + uint64_t(dstPitch) * uint64_t(by - 1u) + srcPitch;
        if (stageBuf.size() < needed) stageBuf.resize(static_cast<size_t>(needed), 0u);
        for (uint32_t r = 0u; r < by; ++r) std::memcpy(stageBuf.data() + dstOff + size_t(r) * dstPitch, data + srcOff + size_t(r) * srcPitch, srcPitch);
        srcOff += mipBytes; dstOff = needed; gpuBytes += mipBytes;
    }
    return true;
}

void SubmitAndWait(ID3D12GraphicsCommandList* cmd, ID3D12CommandQueue* q, ID3D12Fence* f, uint64_t val) {
    ID3D12CommandList* lists[1] = {cmd};
    q->ExecuteCommandLists(1, lists);
    q->Signal(f, val);
    if (f->GetCompletedValue() >= val) return;
    if (HANDLE ev = CreateEventW(nullptr, FALSE, FALSE, nullptr)) {
        f->SetEventOnCompletion(val, ev); WaitForSingleObject(ev, 8000); CloseHandle(ev);
    }
}
} // namespace

uint8_t RawBcDdsStreamer::ClassifySkyrimHold(float wx, float wy, bool isInterior) noexcept {
    if (isInterior) return 12u; // Interior / Apocrypha realm planes
    if (wx < -120000.0f && wy < -40000.0f) return 14u; // Forgotten Vale
    if (wx > 125000.0f || (wx > 15000.0f && wy < -85000.0f)) return 10u; // Dayspring Canyon
    if (wx > 0.0f && wx < 95000.0f && wy > 0.0f && wy < 85000.0f && (wx + wy < 52000.0f)) return 11u;
    if (wx < -95000.0f) return 3u;
    if (wx > 70000.0f && wy < 5000.0f) return 4u;
    if (wy > 62000.0f && wx > 45000.0f) return 6u;
    if (wy > 35000.0f && wx > 65000.0f) return 1u;
    if (wx < -35000.0f && wy > 55000.0f) return 2u;
    if (wx < -10000.0f && wy > 25000.0f) return 5u;
    return (wy > 55000.0f) ? 7u : ((wy < -45000.0f) ? 8u : 0u);
}

void RawBcDdsStreamer::Shutdown() { m_records.clear(); m_gdeflateUavs.clear(); m_stats = {}; m_epoch = 1u; }

bool RawBcDdsStreamer::UploadMappedBcDds(
    ID3D12Device* dev, ID3D12GraphicsCommandList* cmd, const std::string& path, DXGI_FORMAT fmt,
    uint32_t startMip, ComPtr<ID3D12Resource>& outTex, ComPtr<ID3D12Resource>& outStaging, uint32_t& outMips, uint64_t& outBytes)
{
    MappedFileView mv{};
    uint32_t w = 0u, h = 0u;
    std::vector<D3D12_PLACED_SUBRESOURCE_FOOTPRINT> fp;
    std::vector<uint8_t> stageBuf;
    if (!MapReadOnlyFile(path, mv) || !StageMappedMips(mv.data, mv.size, fmt, startMip, w, h, outMips, fp, stageBuf, outBytes)) return false;
    D3D12_HEAP_PROPERTIES hpDef{D3D12_HEAP_TYPE_DEFAULT}, hpUp{D3D12_HEAP_TYPE_UPLOAD};
    D3D12_RESOURCE_DESC td{D3D12_RESOURCE_DIMENSION_TEXTURE2D, 0, w, h, 1, static_cast<UINT16>(outMips), fmt, {1, 0}, D3D12_TEXTURE_LAYOUT_UNKNOWN, D3D12_RESOURCE_FLAG_NONE};
    D3D12_RESOURCE_DESC bd{D3D12_RESOURCE_DIMENSION_BUFFER, 0, AlignUp(stageBuf.size(), 256ull), 1, 1, 1, DXGI_FORMAT_UNKNOWN, {1, 0}, D3D12_TEXTURE_LAYOUT_ROW_MAJOR, D3D12_RESOURCE_FLAG_NONE};
    if (FAILED(dev->CreateCommittedResource(&hpDef, D3D12_HEAP_FLAG_NONE, &td, D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&outTex))) ||
        FAILED(dev->CreateCommittedResource(&hpUp, D3D12_HEAP_FLAG_NONE, &bd, D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, IID_PPV_ARGS(&outStaging)))) return false;
    void* mapped = nullptr; D3D12_RANGE rr{0, 0};
    if (FAILED(outStaging->Map(0, &rr, &mapped))) return false;
    std::memcpy(mapped, stageBuf.data(), stageBuf.size());
    outStaging->Unmap(0, nullptr);
    for (uint32_t m = 0u; m < outMips; ++m) {
        D3D12_TEXTURE_COPY_LOCATION dst{outTex.Get(), D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX, m};
        D3D12_TEXTURE_COPY_LOCATION src{outStaging.Get(), D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT, fp[m]};
        cmd->CopyTextureRegion(&dst, 0, 0, 0, &src, nullptr);
    }
    D3D12_RESOURCE_BARRIER bar{D3D12_RESOURCE_BARRIER_TYPE_TRANSITION, D3D12_RESOURCE_BARRIER_FLAG_NONE,
                               {outTex.Get(), D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_ALL_SHADER_RESOURCE}};
    cmd->ResourceBarrier(1, &bar);
    return true;
}

bool RawBcDdsStreamer::SwapRecordMip(
    ID3D12Device* dev, ID3D12GraphicsCommandList* cmd, RawBindlessHeap* bindless, RawBcStreamRecord& rec,
    uint32_t targetMip, std::vector<ComPtr<ID3D12Resource>>& staging, std::vector<ComPtr<ID3D12Resource>>& retired)
{
    ComPtr<ID3D12Resource> tA, tN, sA, sN; uint32_t mA = 0u, mN = 0u; uint64_t bA = 0ull, bN = 0ull;
    if (!UploadMappedBcDds(dev, cmd, rec.albPath, DXGI_FORMAT_BC7_UNORM, targetMip, tA, sA, mA, bA) ||
        !UploadMappedBcDds(dev, cmd, rec.nrmPath, DXGI_FORMAT_BC5_UNORM, targetMip, tN, sN, mN, bN)) return false;
    retired.push_back(std::move(rec.albedoBc7)); retired.push_back(std::move(rec.normalBc5));
    staging.push_back(std::move(sA)); staging.push_back(std::move(sN));
    m_stats.totalGpuBytes = (m_stats.totalGpuBytes > rec.gpuBytes) ? (m_stats.totalGpuBytes - rec.gpuBytes) : 0ull;
    rec.albedoBc7 = std::move(tA); rec.normalBc5 = std::move(tN);
    rec.firstResidentMip = targetMip; rec.mipLevels = std::min(mA, mN); rec.gpuBytes = bA + bN; rec.lastTouchEpoch = m_epoch;
    m_stats.totalGpuBytes += rec.gpuBytes;
    bindless->UpdateTexture2DSlot(rec.albedoBindlessIdx, rec.albedoBc7.Get(), DXGI_FORMAT_BC7_UNORM);
    bindless->UpdateTexture2DSlot(rec.normalBindlessIdx, rec.normalBc5.Get(), DXGI_FORMAT_BC5_UNORM);
    return true;
}

bool RawBcDdsStreamer::StreamDirectory(
    ID3D12Device* dev, ID3D12CommandQueue* queue, RawBindlessHeap* bindless,
    const std::string& bcDir, uint64_t vramBudgetBytes, std::string* outLog)
{
    Shutdown();
    std::error_code ec; const fs::path root(bcDir);
    if (!dev || !queue || !fs::exists(root, ec)) return false;
    vramBudgetBytes = std::max<uint64_t>(vramBudgetBytes, 384ull * 1024ull * 1024ull);
    m_stats.vramBudgetBytes = vramBudgetBytes;
    std::unordered_map<std::string, std::pair<uint8_t, uint8_t>> metaMap;
    { std::ifstream in(root / "hold_manifest.tsv"); std::string st, vt; int hId = 0, hr = 0; while (in >> st >> hId >> hr) { std::getline(in, vt); metaMap[st] = {uint8_t(hId), uint8_t(hr)}; } }
    ComPtr<ID3D12CommandAllocator> alloc; ComPtr<ID3D12GraphicsCommandList> cmd; ComPtr<ID3D12Fence> fence;
    if (FAILED(dev->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&alloc))) ||
        FAILED(dev->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, alloc.Get(), nullptr, IID_PPV_ARGS(&cmd))) ||
        FAILED(dev->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&fence)))) return false;
    std::vector<fs::path> albFiles;
    for (const auto& ent : fs::directory_iterator(root, ec)) {
        const std::string fn = ent.path().filename().string();
        if (ent.is_regular_file(ec) && fn.size() > 15 && fn.rfind("_albedo_bc7.dds") == fn.size() - 15) albFiles.push_back(ent.path());
    }
    std::sort(albFiles.begin(), albFiles.end());
    std::vector<ComPtr<ID3D12Resource>> stagingBatch;
    uint64_t fenceVal = 1ull;
    for (size_t idx = 0; idx < albFiles.size(); ++idx) {
        const fs::path& albPath = albFiles[idx];
        const std::string stem = albPath.filename().string().substr(0, albPath.filename().string().size() - 15);
        const fs::path nrmPath = root / (stem + "_normal_bc5.dds");
        if (!fs::exists(nrmPath, ec)) continue;
        RawBcStreamRecord rec{stem, albPath.string(), nrmPath.string()};
        if (auto it = metaMap.find(stem); it != metaMap.end()) { rec.holdId = it->second.first; rec.isHero = it->second.second; }
        const bool prioRegion = (rec.isHero != 0u || rec.holdId >= 10u || rec.holdId == 2u);
        const bool wantFull = prioRegion && (m_stats.totalGpuBytes + 2800000ull <= (vramBudgetBytes * 66ull) / 100ull);
        rec.firstResidentMip = wantFull ? 0u : 3u; rec.lastTouchEpoch = wantFull ? m_epoch : 0u;
        ComPtr<ID3D12Resource> stA, stN; uint32_t mA = 0u, mN = 0u; uint64_t bA = 0ull, bN = 0ull;
        if (!UploadMappedBcDds(dev, cmd.Get(), rec.albPath, DXGI_FORMAT_BC7_UNORM, rec.firstResidentMip, rec.albedoBc7, stA, mA, bA) ||
            !UploadMappedBcDds(dev, cmd.Get(), rec.nrmPath, DXGI_FORMAT_BC5_UNORM, rec.firstResidentMip, rec.normalBc5, stN, mN, bN)) continue;
        stagingBatch.push_back(std::move(stA)); stagingBatch.push_back(std::move(stN));
        rec.mipLevels = std::min(mA, mN); rec.gpuBytes = bA + bN;
        if (bindless && bindless->Ready()) {
            rec.albedoBindlessIdx = bindless->RegisterTexture2D(rec.albedoBc7.Get(), DXGI_FORMAT_BC7_UNORM);
            rec.normalBindlessIdx = bindless->RegisterTexture2D(rec.normalBc5.Get(), DXGI_FORMAT_BC5_UNORM);
            rec.materialSlot = bindless->RegisterMaterial({rec.albedoBindlessIdx, rec.normalBindlessIdx});
            m_stats.firstBindlessSlot = std::min(m_stats.firstBindlessSlot, rec.albedoBindlessIdx);
            m_stats.lastBindlessSlot = (m_stats.lastBindlessSlot == 0xFFFFFFFFu) ? rec.normalBindlessIdx : std::max(m_stats.lastBindlessSlot, rec.normalBindlessIdx);
        }
        m_stats.residentArchetypes++; m_stats.residentSrvTextures += 2u;
        if (rec.firstResidentMip == 0u) m_stats.fullMipArchetypes++; else m_stats.tailMipArchetypes++;
        m_stats.mipLevelsPerTex = std::max(m_stats.mipLevelsPerTex, rec.mipLevels);
        m_stats.totalGpuBytes += rec.gpuBytes;
        m_records.push_back(std::move(rec));
        if (stagingBatch.size() >= 1024u) {
            if (FAILED(cmd->Close())) return false;
            SubmitAndWait(cmd.Get(), queue, fence.Get(), fenceVal++);
            stagingBatch.clear();
            alloc->Reset(); cmd->Reset(alloc.Get(), nullptr);
        }
    }
    if (!stagingBatch.empty()) {
        if (FAILED(cmd->Close())) return false;
        SubmitAndWait(cmd.Get(), queue, fence.Get(), fenceVal++);
        stagingBatch.clear();
    }
    std::string gdLog;
    const std::vector<std::string> archs = {
        (root / "hero64_directstorage.gdef").string(),
        (root / "dlc2_solstheim64_directstorage.gdef").string(),
        (root / "dlc1_dawnguard64_directstorage.gdef").string(),
        (root / "world_vistas64_directstorage.gdef").string(),
        (root / "dlc2_apocrypha64_directstorage.gdef").string(),
        (root / "dlc1_soulcairn64_directstorage.gdef").string(),
        (root / "dlc1_forgottenvale64_directstorage.gdef").string(),
        (root / "armor_weapons_cloth64_directstorage.gdef").string(),
    };
    RunMultiArchiveGpuGDeflateStream(dev, queue, archs, m_gdeflateUavs, &gdLog);
    if (outLog && m_stats.residentSrvTextures > 0u) {
        std::ostringstream oss;
        oss << "[D3D12Bridge] RawBcDdsStreamer v2.8 DIRECTSTORAGE-GDEFLATE-8192 + MMAP-LRU ACTIVE: " << m_stats.residentSrvTextures
            << " resident D3D12 BC7_UNORM/BC5_UNORM SRVs (" << m_stats.residentArchetypes << " BSA archetypes: "
            << m_stats.fullMipArchetypes << " Full-Mip0 + " << m_stats.tailMipArchetypes << " LRU-MipTail, "
            << (m_stats.totalGpuBytes / (1024ull * 1024ull)) << " MB / " << (vramBudgetBytes / (1024ull * 1024ull))
            << " MB VRAM budget, Bindless SRV slots [" << m_stats.firstBindlessSlot << ".." << m_stats.lastBindlessSlot << "])";
        if (!gdLog.empty()) oss << " | " << gdLog;
        *outLog = oss.str();
    }
    return m_stats.residentSrvTextures > 0u;
}

bool RawBcDdsStreamer::TickHoldResidencyLru(
    ID3D12Device* dev, ID3D12CommandQueue* queue, RawBindlessHeap* bindless, float worldX, float worldY, bool isInterior, std::string* outLog)
{
    if (!dev || !queue || !bindless || m_records.empty()) return false;
    const uint8_t hold = ClassifySkyrimHold(worldX, worldY, isInterior);
    if (hold == m_stats.activeHoldId && m_epoch > 1u) return false;
    m_stats.activeHoldId = hold; ++m_epoch;
    ComPtr<ID3D12CommandAllocator> alloc; ComPtr<ID3D12GraphicsCommandList> cmd; ComPtr<ID3D12Fence> fence;
    if (FAILED(dev->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&alloc))) ||
        FAILED(dev->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, alloc.Get(), nullptr, IID_PPV_ARGS(&cmd))) ||
        FAILED(dev->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&fence)))) return false;
    std::vector<ComPtr<ID3D12Resource>> staging, retired;
    uint32_t promoted = 0u, demoted = 0u;
    for (auto& rec : m_records) {
        if (rec.isHero == 0u && rec.holdId != hold && rec.firstResidentMip == 0u && m_stats.totalGpuBytes >= (m_stats.vramBudgetBytes * 72ull) / 100ull) {
            if (SwapRecordMip(dev, cmd.Get(), bindless, rec, 3u, staging, retired)) { m_stats.fullMipArchetypes--; m_stats.tailMipArchetypes++; m_stats.lruDemotions++; demoted++; }
        }
    }
    for (auto& rec : m_records) {
        if (rec.holdId == hold && rec.firstResidentMip != 0u && m_stats.totalGpuBytes + 750000ull <= m_stats.vramBudgetBytes) {
            if (SwapRecordMip(dev, cmd.Get(), bindless, rec, 0u, staging, retired)) { m_stats.fullMipArchetypes++; m_stats.tailMipArchetypes--; m_stats.lruPromotions++; promoted++; }
        }
    }
    if (FAILED(cmd->Close()) || (promoted == 0u && demoted == 0u)) return false;
    SubmitAndWait(cmd.Get(), queue, fence.Get(), 1ull);
    if (outLog) {
        std::ostringstream oss;
        oss << "[BcResidencyLRU] Hold=" << unsigned(hold) << " transition: promoted=" << promoted
            << " Full-Mip0, demoted=" << demoted << " MipTail | full=" << m_stats.fullMipArchetypes
            << "/" << m_stats.residentArchetypes << " (" << (m_stats.totalGpuBytes / (1024ull * 1024ull)) << " MB VRAM)";
        *outLog = oss.str();
    }
    return true;
}

} // namespace raw::bridge
