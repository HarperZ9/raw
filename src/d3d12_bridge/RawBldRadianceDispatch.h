#pragma once
// RawBldRadianceDispatch.h: Native SM 6.10 / SM 6.9 3-Cascade (48u/192u/768u) E8 Clipmap & Online GPU MLP Bridge.
// Original work, MIT.

#include <cstdint>
#include <string>
#include "D3D12Bridge.h"
#include "raw/rhi/rhi.hpp"

namespace raw::bridge {

struct BldQ16ParityReport {
    bool    pass = false;
    int64_t feat0Q16 = 0;
    int64_t feat2Q16 = 0;
    int64_t pred0Q16 = 0;
    int64_t pred1Q16 = 0;
    int64_t blendedQ16 = 0;
    int64_t err0Q16 = 0;
    int64_t err1Q16 = 0;
    int64_t w0LearnedQ16 = 0;
    int64_t w1LearnedQ16 = 0;
    int64_t furnaceQ16 = 0;
};

class RawBldRadianceBridge {
public:
    static constexpr uint32_t kCascadeCount = 3u;
    static constexpr uint32_t kCellsPerCascade = 4096u;
    static constexpr uint32_t kCellCount = kCascadeCount * kCellsPerCascade; // 12,288 cells (48u, 192u, 768u)
    static constexpr uint32_t kGroupSize = 64u;
    static constexpr uint32_t kDispatchGroups = kCellCount / kGroupSize;     // 192 groups
    static constexpr uint64_t kBufferBytes = uint64_t(kCellCount) * 16ull;   // 196,608 bytes

    bool Create(raw::rhi::Device& dev, ID3D12Device* nativeDev, LogFn log, std::string& err);
    void RecordDispatch(raw::rhi::CommandList& cmd, raw::rhi::BufferHandle uniformBuf);
    raw::rhi::BufferHandle CacheBuffer() const noexcept { return m_cacheBuf; }
    raw::rhi::BufferHandle WeightBuffer() const noexcept { return m_weightBuf; }
    bool Ready() const noexcept { return m_computePipe.valid() && m_cacheBuf.valid() && m_weightBuf.valid(); }
    bool UsingSm69() const noexcept { return m_activeSm >= 0x69u; }
    uint32_t ActiveShaderModel() const noexcept { return m_activeSm; }
    uint64_t Dispatches() const noexcept { return m_dispatches; }
    static BldQ16ParityReport RunCpuQ16SelfCheck() noexcept;

private:
    bool TryCreateHighSm(raw::rhi::Device& dev, ID3D12Device* nativeDev, LogFn log, const BldQ16ParityReport& p);

    raw::rhi::PipelineHandle m_computePipe{};
    raw::rhi::BufferHandle   m_cacheBuf{};
    raw::rhi::BufferHandle   m_weightBuf{};
    uint32_t                 m_activeSm   = 0x66u;
    bool                     m_primed     = false;
    uint64_t                 m_dispatches = 0;
};

} // namespace raw::bridge
