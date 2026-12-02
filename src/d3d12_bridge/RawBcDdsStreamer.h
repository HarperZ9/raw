#pragma once
// RawBcDdsStreamer.h: Zero-Copy Memory-Mapped 4,096-Archetype (8,192 SRV) BC7/BC5 DDS
// Bindless Streamer + 8-Archive 512-Tile GPU GDeflate + 15-Region Apocrypha/SoulCairn/Vale LRU.
// Original work, MIT.

#include <d3d12.h>
#include <wrl/client.h>

#include <cstdint>
#include <string>
#include <vector>

#include "RawBindlessHeap.h"

namespace raw::bridge {

struct RawBcStreamRecord {
    std::string stem;
    std::string albPath;
    std::string nrmPath;
    Microsoft::WRL::ComPtr<ID3D12Resource> albedoBc7;
    Microsoft::WRL::ComPtr<ID3D12Resource> normalBc5;
    uint32_t albedoBindlessIdx = 0xFFFFFFFFu;
    uint32_t normalBindlessIdx = 0xFFFFFFFFu;
    uint32_t materialSlot      = 0xFFFFFFFFu;
    uint32_t mipLevels         = 0u;
    uint32_t firstResidentMip  = 0u;
    uint8_t  holdId            = 0u;
    uint8_t  isHero            = 0u;
    uint32_t lastTouchEpoch    = 0u;
    uint64_t gpuBytes          = 0ull;
};

struct RawBcResidencyStats {
    uint32_t residentArchetypes  = 0u;
    uint32_t fullMipArchetypes   = 0u;
    uint32_t tailMipArchetypes   = 0u;
    uint32_t residentSrvTextures = 0u;
    uint32_t mipLevelsPerTex     = 0u;
    uint64_t totalGpuBytes       = 0ull;
    uint64_t vramBudgetBytes     = 0ull;
    uint32_t firstBindlessSlot   = 0xFFFFFFFFu;
    uint32_t lastBindlessSlot    = 0xFFFFFFFFu;
    uint32_t activeHoldId        = 0u;
    uint64_t lruPromotions       = 0ull;
    uint64_t lruDemotions        = 0ull;
};

class RawBcDdsStreamer {
public:
    void Shutdown();
    bool StreamDirectory(ID3D12Device* dev, ID3D12CommandQueue* queue,
                         RawBindlessHeap* bindless, const std::string& bcDir,
                         uint64_t vramBudgetBytes, std::string* outLog = nullptr);
    bool TickHoldResidencyLru(ID3D12Device* dev, ID3D12CommandQueue* queue,
                              RawBindlessHeap* bindless, float worldX, float worldY,
                              bool isInterior, std::string* outLog = nullptr);

    static uint8_t ClassifySkyrimHold(float worldX, float worldY, bool isInterior) noexcept;
    const RawBcResidencyStats& Stats() const noexcept { return m_stats; }
    const std::vector<RawBcStreamRecord>& Records() const noexcept { return m_records; }

private:
    bool UploadMappedBcDds(ID3D12Device* dev, ID3D12GraphicsCommandList* cmd,
                           const std::string& path, DXGI_FORMAT expectedFmt, uint32_t startMip,
                           Microsoft::WRL::ComPtr<ID3D12Resource>& outTex,
                           Microsoft::WRL::ComPtr<ID3D12Resource>& outStaging,
                           uint32_t& outMips, uint64_t& outBytes);
    bool SwapRecordMip(ID3D12Device* dev, ID3D12GraphicsCommandList* cmd, RawBindlessHeap* bindless,
                       RawBcStreamRecord& rec, uint32_t targetMip,
                       std::vector<Microsoft::WRL::ComPtr<ID3D12Resource>>& staging,
                       std::vector<Microsoft::WRL::ComPtr<ID3D12Resource>>& retired);

    std::vector<RawBcStreamRecord> m_records;
    RawBcResidencyStats m_stats{};
    std::vector<Microsoft::WRL::ComPtr<ID3D12Resource>> m_gdeflateUavs;
    uint32_t m_epoch = 1u;
};

} // namespace raw::bridge
