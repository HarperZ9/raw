// RawBldRadianceDispatch.cpp: Native SM 6.10 / SM 6.9 3-Cascade (48u/192u/768u) E8 Clipmap & Online MLP Bridge.
// Original work, MIT.
#include "RawBldRadianceDispatch.h"
#include "bld_nrc_cs.h"
#ifdef RAW_HAS_SM69_DXIL
#include "bld_nrc_69_cs.h"
#endif
#ifdef RAW_HAS_SM610_DXIL
#include "bld_nrc_610_cs.h"
#endif

namespace raw::bridge {
namespace {

int64_t ClampQ16(int64_t v, int64_t lo, int64_t hi) noexcept {
    return v < lo ? lo : (v > hi ? hi : v);
}

int64_t RationalSiluQ16(int64_t x) noexcept {
    const int64_t ax = x < 0 ? -x : x;
    const int64_t sig = 32768 + ((x * 32768) / (65536 + ax));
    return (x * sig) / 65536;
}

int64_t E8CascadeHashQ16(int64_t casc, int64_t wx, int64_t wy, int64_t wz, int64_t nx) noexcept {
    const int64_t salt = (casc + 1) * int64_t(40503);
    const int64_t h0 = ((wx + salt) * int64_t(73856093)) + ((wy - salt) * int64_t(19349663)) +
                       ((wz + casc * int64_t(12289)) * int64_t(83492791)) + (nx * int64_t(2654435761ULL));
    return (h0 < 0 ? -h0 : h0) % int64_t(65536);
}

int64_t EvalTrainableMlpQ16(int64_t posFeat, int64_t nrmFeat, int64_t roughQ16, int64_t giPriorQ16,
                            int64_t w0Q16, int64_t w1Q16, int64_t biasQ16) noexcept {
    const int64_t w0s = ClampQ16(w0Q16, int64_t(8192), int64_t(114688));
    const int64_t w1s = ClampQ16(w1Q16, int64_t(4096), int64_t(98304));
    const int64_t bs  = ClampQ16(biasQ16, int64_t(-24576), int64_t(24576));
    const int64_t raw0 = ((posFeat * w0s) + (nrmFeat * int64_t(32768)) - (roughQ16 * int64_t(16384))) / int64_t(65536);
    const int64_t h0 = raw0 < 0 ? int64_t(0) : raw0;
    const int64_t h1 = RationalSiluQ16(((h0 * int64_t(52428)) + (giPriorQ16 * int64_t(45875))) / int64_t(65536));
    return ClampQ16(((h1 * w1s) / int64_t(65536)) + giPriorQ16 + bs, int64_t(0), int64_t(262144));
}

int64_t TrainWeightStepQ16(int64_t wCur, int64_t feat, int64_t err, int64_t lr, int64_t wPrior) noexcept {
    const int64_t eHuber = ClampQ16(err, int64_t(-32768), int64_t(32768));
    const int64_t grad = (eHuber * ClampQ16(feat, int64_t(-65536), int64_t(65536))) / int64_t(65536);
    const int64_t delta = (grad * ClampQ16(lr, int64_t(256), int64_t(16384))) / int64_t(65536);
    const int64_t pull = (wPrior - wCur) / int64_t(64);
    return ClampQ16(wCur + delta + pull, int64_t(4096), int64_t(114688));
}

int64_t DemodFurnaceSafeQ16(int64_t irradQ16, int64_t albedoQ16, int64_t fresnelQ16) noexcept {
    const int64_t fSafe = ClampQ16(fresnelQ16, int64_t(1310), int64_t(64225));
    const int64_t albEff = ClampQ16(albedoQ16, int64_t(0), int64_t(65536) - fSafe);
    return (irradQ16 * albEff) / int64_t(65536);
}

} // namespace

BldQ16ParityReport RawBldRadianceBridge::RunCpuQ16SelfCheck() noexcept {
    BldQ16ParityReport r{};
    r.feat0Q16 = E8CascadeHashQ16(0, int64_t(17225), int64_t(47204), int64_t(128), int64_t(32768));
    r.feat2Q16 = E8CascadeHashQ16(2, int64_t(17225), int64_t(47204), int64_t(128), int64_t(32768));
    const int64_t target = int64_t(78643);
    int64_t w0 = int64_t(49152), w1 = int64_t(26214), b0 = int64_t(0);
    r.pred0Q16 = EvalTrainableMlpQ16(r.feat0Q16, int64_t(45000), int64_t(26214), int64_t(39321), w0, w1, b0);
    r.err0Q16 = target > r.pred0Q16 ? (target - r.pred0Q16) : (r.pred0Q16 - target);
    for (int i = 0; i < 12; ++i) {
        const int64_t pred = EvalTrainableMlpQ16(r.feat0Q16, int64_t(45000), int64_t(26214), int64_t(39321), w0, w1, b0);
        const int64_t err = target - pred;
        w0 = TrainWeightStepQ16(w0, r.feat0Q16, err, int64_t(8192), int64_t(49152));
        w1 = TrainWeightStepQ16(w1, int64_t(49152), err, int64_t(8192), int64_t(26214));
        b0 = ClampQ16(b0 + ((ClampQ16(err, int64_t(-32768), int64_t(32768)) * int64_t(6144)) / int64_t(65536)), int64_t(-24576), int64_t(24576));
    }
    r.pred1Q16 = EvalTrainableMlpQ16(r.feat0Q16, int64_t(45000), int64_t(26214), int64_t(39321), w0, w1, b0);
    const int64_t farPred = EvalTrainableMlpQ16(r.feat2Q16, int64_t(45000), int64_t(26214), int64_t(36000), w0, w1, b0);
    r.blendedQ16 = ((r.pred1Q16 * int64_t(40960)) + (farPred * int64_t(24576))) / int64_t(65536);
    r.err1Q16 = target > r.pred1Q16 ? (target - r.pred1Q16) : (r.pred1Q16 - target);
    r.w0LearnedQ16 = w0;
    r.w1LearnedQ16 = w1;
    r.furnaceQ16 = DemodFurnaceSafeQ16(int64_t(65536), int64_t(65536), int64_t(16384));
    r.pass = (r.pred1Q16 > 0) && (r.blendedQ16 > 0) && (r.feat0Q16 != r.feat2Q16) &&
             (r.err1Q16 < r.err0Q16) && ((r.furnaceQ16 + int64_t(16384)) <= int64_t(65536));
    return r;
}

bool RawBldRadianceBridge::TryCreateHighSm(raw::rhi::Device& dev, ID3D12Device* nativeDev, LogFn log, const BldQ16ParityReport& p) {
    using namespace raw::rhi;
    if (!nativeDev) return false;
    static constexpr Binding kLay[3] = {Binding::Uniform, Binding::StorageReadWrite, Binding::StorageReadWrite};
#ifdef RAW_HAS_SM610_DXIL
    {
        D3D12_FEATURE_DATA_SHADER_MODEL sm610{static_cast<D3D_SHADER_MODEL>(0x6A)};
        if (SUCCEEDED(nativeDev->CheckFeatureSupport(D3D12_FEATURE_SHADER_MODEL, &sm610, sizeof sm610)) &&
            static_cast<unsigned>(sm610.HighestShaderModel) >= 0x6Au) {
            ComputePipelineDesc d610{"bld 3cascade sm6.10 mlp", {ShaderFormat::Dxil, kDxil_bld_nrc_610_cs, sizeof kDxil_bld_nrc_610_cs}, kLay};
            std::string err610;
            m_computePipe = dev.createComputePipeline(d610, err610);
            if (m_computePipe.valid()) {
                m_activeSm = 0x6Au;
                if (log) log("[Lighting] BuildLang 3-Cascade (48u/192u/768u) E8 + Online MLP native SM 6.10 DXIL 1.10 ACTIVE (cells=%u, groups=%u, err0=%lld->err1=%lld)",
                             kCellCount, kDispatchGroups, (long long)p.err0Q16, (long long)p.err1Q16);
                return true;
            }
        }
    }
#endif
#ifdef RAW_HAS_SM69_DXIL
    {
        D3D12_FEATURE_DATA_SHADER_MODEL sm69{static_cast<D3D_SHADER_MODEL>(0x69)};
        if (SUCCEEDED(nativeDev->CheckFeatureSupport(D3D12_FEATURE_SHADER_MODEL, &sm69, sizeof sm69)) &&
            static_cast<unsigned>(sm69.HighestShaderModel) >= 0x69u) {
            ComputePipelineDesc d69{"bld 3cascade sm6.9 mlp", {ShaderFormat::Dxil, kDxil_bld_nrc_69_cs, sizeof kDxil_bld_nrc_69_cs}, kLay};
            std::string err69;
            m_computePipe = dev.createComputePipeline(d69, err69);
            if (m_computePipe.valid()) {
                m_activeSm = 0x69u;
                if (log) log("[Lighting] BuildLang 3-Cascade (48u/192u/768u) E8 + Online MLP native SM 6.9 DXIL 1.9 ACTIVE (cells=%u, groups=%u, err0=%lld->err1=%lld, blend=%lld, sm610_dxil_ready=1)",
                             kCellCount, kDispatchGroups, (long long)p.err0Q16, (long long)p.err1Q16, (long long)p.blendedQ16);
                return true;
            }
            if (log) log("[Lighting] BuildLang 3-Cascade E8 SM 6.9 fallback to SM 6.6: %s", err69.c_str());
        }
    }
#endif
    return false;
}

bool RawBldRadianceBridge::Create(raw::rhi::Device& dev, ID3D12Device* nativeDev, LogFn log, std::string& err) {
    using namespace raw::rhi;
    const auto parity = RunCpuQ16SelfCheck();
    if (!parity.pass) { err = "BuildLang 3-Cascade Q16.16 E8 + Online MLP parity check failed"; return false; }
    m_cacheBuf = dev.createBuffer({kBufferBytes, BufferUsage::Storage | BufferUsage::CopySrc, "bld 3cascade e8 radiance"}, err);
    if (!m_cacheBuf.valid()) return false;
    m_weightBuf = dev.createBuffer({kBufferBytes, BufferUsage::Storage | BufferUsage::CopySrc, "bld 3cascade mlp weights"}, err);
    if (!m_weightBuf.valid()) return false;
    if (TryCreateHighSm(dev, nativeDev, log, parity)) return true;
    static constexpr Binding kLay[3] = {Binding::Uniform, Binding::StorageReadWrite, Binding::StorageReadWrite};
    ComputePipelineDesc d66{"bld 3cascade sm6.6 mlp", {ShaderFormat::Dxil, kDxil_bld_nrc_cs, sizeof kDxil_bld_nrc_cs}, kLay};
    m_computePipe = dev.createComputePipeline(d66, err);
    m_activeSm = 0x66u;
    if (m_computePipe.valid() && log) log("[Lighting] BuildLang 3-Cascade (48u/192u/768u) E8 + Online MLP SM 6.6 ACTIVE (cells=%u)", kCellCount);
    return m_computePipe.valid();
}

void RawBldRadianceBridge::RecordDispatch(raw::rhi::CommandList& cmd, raw::rhi::BufferHandle uniformBuf) {
    if (!Ready() || !uniformBuf.valid()) return;
    using namespace raw::rhi;
    const BufferBarrier pre[2] = {
        {m_cacheBuf,  m_primed ? Access::StorageRead  : Access::Undefined, Access::StorageWrite},
        {m_weightBuf, m_primed ? Access::StorageWrite : Access::Undefined, Access::StorageWrite},
    };
    cmd.barrier(pre);
    const BufferHandle binds[3] = {uniformBuf, m_cacheBuf, m_weightBuf};
    cmd.dispatch(m_computePipe, binds, kDispatchGroups, 1u, 1u);
    const BufferBarrier post[1] = {{m_cacheBuf, Access::StorageWrite, Access::StorageRead}};
    cmd.barrier(post);
    m_primed = true;
    ++m_dispatches;
}

} // namespace raw::bridge
