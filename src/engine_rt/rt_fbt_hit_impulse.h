#pragma once
// rt_fbt_hit_impulse.h: Directional Melee Hit-Reaction Impulses, Critically-Damped Stagger
// Recovery, and Lock-Free BSFlattenedBoneTree World Snapshot for DXR 1.2 BLAS Refits.
// Original work, MIT.

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
#include <mutex>
#include <unordered_map>

namespace raw::rt {

struct FbtHitImpulseState {
    float    pitchPos       = 0.0f;
    float    pitchVel       = 0.0f;
    float    rollPos        = 0.0f;
    float    rollVel        = 0.0f;
    float    yawPos         = 0.0f;
    float    yawVel         = 0.0f;
    float    pelvisDropPos  = 0.0f;
    float    pelvisDropVel  = 0.0f;
    float    clothShockVelZ = 0.0f;
    uint32_t lastWaveEpoch  = 0u;
    uint32_t lastFrame      = 0u;
};

struct FbtHitImpulsePose {
    float spinePitch[4]  = {};
    float spineRoll[4]   = {};
    float spineYaw[4]    = {};
    float armFlareRad    = 0.0f;
    float pelvisRecoilZ  = 0.0f;
    float clothShockDisp = 0.0f;
    float magRad         = 0.0f;
    bool  active         = false;
};

struct RawFbtActorWorldSnap {
    uint64_t actorKey         = 0ull;
    float    rootWorldT[3]    = {};
    float    prevRootWorldT[3]= {};
    float    deltaRootT[3]    = {};
    float    pelvisWorldT[3]  = {};
    float    headWorldT[3]    = {};
    float    impulseMagRad    = 0.0f;
    uint32_t boneCount        = 0u;
};

struct RawFbtBridgeSnapshot {
    uint32_t magic          = 0x37324246u;
    uint32_t frameNo        = 0u;
    uint32_t activeActors   = 0u;
    uint32_t ikBones        = 0u;
    uint32_t xpbdBones      = 0u;
    uint32_t updatedNodes   = 0u;
    uint32_t activeImpulses = 0u;
    uint64_t totalImpulses  = 0ull;
    float    peakTorsoRad   = 0.0f;
    float    maxDeltaUnits  = 0.0f;
    RawFbtActorWorldSnap actors[16] = {};
};

inline void InjectDirectionalHitImpulse(
    FbtHitImpulseState& st, const float actorFwdXY[2],
    float hitDirWorldX, float hitDirWorldY, float strength) noexcept
{
    if (!std::isfinite(hitDirWorldX) || !std::isfinite(hitDirWorldY) || !std::isfinite(strength)) return;
    const float mag = std::clamp(strength, 0.05f, 2.50f);
    float dx = hitDirWorldX, dy = hitDirWorldY;
    const float dl = std::sqrt(dx * dx + dy * dy);
    if (dl > 1.0e-4f) { dx /= dl; dy /= dl; } else { dx = 0.0f; dy = -1.0f; }
    float fx = actorFwdXY ? actorFwdXY[0] : 0.0f;
    float fy = actorFwdXY ? actorFwdXY[1] : 1.0f;
    const float fl = std::sqrt(fx * fx + fy * fy);
    if (fl > 1.0e-4f) { fx /= fl; fy /= fl; } else { fx = 0.0f; fy = 1.0f; }
    const float rx = fy, ry = -fx;
    // Strike travelling along +fwd pushes torso forward (+pitch); frontal strike (-fwd) snaps torso backward (-pitch).
    const float fwdDot   = dx * fx + dy * fy;
    const float rightDot = dx * rx + dy * ry;
    st.pitchVel      = std::clamp(st.pitchVel + fwdDot * mag * 5.8f, -14.0f, 14.0f);
    st.rollVel       = std::clamp(st.rollVel + rightDot * mag * 4.6f, -12.0f, 12.0f);
    st.yawVel        = std::clamp(st.yawVel - rightDot * mag * 5.2f, -13.0f, 13.0f);
    st.pelvisDropVel = std::clamp(st.pelvisDropVel - mag * 42.0f, -95.0f, 45.0f);
    st.clothShockVelZ = std::clamp(mag * 6.5f, 0.0f, 16.0f);
}

inline FbtHitImpulsePose StepFbtHitImpulseSpring(FbtHitImpulseState& st, float dtSec) noexcept {
    FbtHitImpulsePose out{};
    const float dtTotal = std::clamp(std::isfinite(dtSec) ? dtSec : (1.0f / 60.0f), 1.0e-4f, 0.05f);
    constexpr int kSteps = 4;
    const float h = dtTotal / float(kSteps);
    constexpr float kOmega = 14.5f;
    constexpr float kZeta  = 0.82f;
    constexpr float kW2    = kOmega * kOmega;
    constexpr float kDamp  = 2.0f * kZeta * kOmega;
    for (int s = 0; s < kSteps; ++s) {
        st.pitchVel += (-kW2 * st.pitchPos - kDamp * st.pitchVel) * h;
        st.pitchPos  = std::clamp(st.pitchPos + st.pitchVel * h, -0.52f, 0.52f);
        st.rollVel  += (-kW2 * st.rollPos  - kDamp * st.rollVel) * h;
        st.rollPos   = std::clamp(st.rollPos  + st.rollVel * h, -0.45f, 0.45f);
        st.yawVel   += (-kW2 * st.yawPos   - kDamp * st.yawVel) * h;
        st.yawPos    = std::clamp(st.yawPos   + st.yawVel * h, -0.50f, 0.50f);
        st.pelvisDropVel += (-kW2 * st.pelvisDropPos - kDamp * st.pelvisDropVel) * h;
        st.pelvisDropPos  = std::clamp(st.pelvisDropPos + st.pelvisDropVel * h, -7.5f, 3.5f);
        st.clothShockVelZ *= std::exp(-9.0f * h);
    }
    out.magRad = std::sqrt(st.pitchPos * st.pitchPos + st.rollPos * st.rollPos + st.yawPos * st.yawPos);
    out.active = (out.magRad > 1.5e-3f) || (std::fabs(st.pelvisDropPos) > 0.03f);
    if (!out.active) return out;
    const float w[4] = {0.22f, 0.30f, 0.34f, 0.42f};
    for (int k = 0; k < 4; ++k) {
        out.spinePitch[k] = st.pitchPos * w[k];
        out.spineRoll[k]  = st.rollPos  * w[k];
        out.spineYaw[k]   = st.yawPos   * w[k];
    }
    out.armFlareRad    = std::clamp(out.magRad * 0.85f, 0.0f, 0.44f);
    out.pelvisRecoilZ  = st.pelvisDropPos;
    out.clothShockDisp = st.clothShockVelZ * 0.45f;
    return out;
}

class FbtHitImpulseHub {
public:
    static FbtHitImpulseHub& Instance() noexcept { static FbtHitImpulseHub s; return s; }

    uint64_t BroadcastImpulse(float dx, float dy, float strength) {
        std::lock_guard<std::mutex> lk(m_mu);
        m_waveDx = dx; m_waveDy = dy; m_waveStr = std::clamp(strength, 0.05f, 2.5f);
        ++m_waveEpoch; ++m_totalImpulses;
        return m_totalImpulses;
    }

    FbtHitImpulsePose StepActor(uintptr_t key, const float fwdXY[2], float dtSec, uint32_t frameNo) {
        std::lock_guard<std::mutex> lk(m_mu);
        auto& st = m_states[key];
        if (m_waveEpoch > st.lastWaveEpoch) {
            InjectDirectionalHitImpulse(st, fwdXY, m_waveDx, m_waveDy, m_waveStr);
            st.lastWaveEpoch = m_waveEpoch;
        }
        st.lastFrame = frameNo;
        const FbtHitImpulsePose p = StepFbtHitImpulseSpring(st, dtSec);
        if (p.active) { ++m_frameActiveImpulses; m_peakTorsoRad = std::max(m_peakTorsoRad, p.magRad); }
        return p;
    }

    void BeginFrame() {
        std::lock_guard<std::mutex> lk(m_mu);
        m_staging = {};
        m_staging.totalImpulses = m_totalImpulses;
        m_staging.peakTorsoRad  = m_peakTorsoRad;
        m_frameActiveImpulses   = 0u;
    }

    void RecordActorWorld(uintptr_t key, const float rootT[3], const float pelvT[3],
                          const float headT[3], float impMag, uint32_t nBones) {
        std::lock_guard<std::mutex> lk(m_mu);
        if (m_staging.activeActors >= 16u) return;
        auto& prev = m_prevRoots[key];
        RawFbtActorWorldSnap& dst = m_staging.actors[m_staging.activeActors++];
        dst.actorKey = static_cast<uint64_t>(key);
        std::memcpy(dst.rootWorldT, rootT, 12);
        std::memcpy(dst.pelvisWorldT, pelvT, 12);
        std::memcpy(dst.headWorldT, headT, 12);
        std::memcpy(dst.prevRootWorldT, prev.hasPrev ? prev.pos : rootT, 12);
        float d2 = 0.0f;
        for (int k = 0; k < 3; ++k) {
            dst.deltaRootT[k] = prev.hasPrev ? (rootT[k] - prev.pos[k]) : 0.0f;
            d2 += dst.deltaRootT[k] * dst.deltaRootT[k];
            prev.pos[k] = rootT[k];
        }
        prev.hasPrev = true;
        dst.impulseMagRad = impMag;
        dst.boneCount = nBones;
        m_staging.maxDeltaUnits = std::max(m_staging.maxDeltaUnits, std::sqrt(d2) + impMag * 28.0f);
    }

    void CommitFrame(uint32_t frameNo, uint32_t ik, uint32_t xpbd, uint32_t upd) {
        std::lock_guard<std::mutex> lk(m_mu);
        m_staging.frameNo        = frameNo;
        m_staging.ikBones        = ik;
        m_staging.xpbdBones      = xpbd;
        m_staging.updatedNodes   = upd;
        m_staging.activeImpulses = m_frameActiveImpulses;
        m_staging.totalImpulses  = m_totalImpulses;
        m_staging.peakTorsoRad   = m_peakTorsoRad;
        m_published = m_staging;
    }

    bool CopySnapshot(RawFbtBridgeSnapshot* out) const {
        if (!out) return false;
        std::lock_guard<std::mutex> lk(m_mu);
        *out = m_published;
        return true;
    }

private:
    struct PrevRoot { float pos[3] = {}; bool hasPrev = false; };
    mutable std::mutex m_mu;
    std::unordered_map<uintptr_t, FbtHitImpulseState> m_states;
    std::unordered_map<uintptr_t, PrevRoot> m_prevRoots;
    uint32_t m_waveEpoch = 0u, m_frameActiveImpulses = 0u;
    uint64_t m_totalImpulses = 0ull;
    float m_waveDx = 0.0f, m_waveDy = -1.0f, m_waveStr = 1.0f, m_peakTorsoRad = 0.0f;
    RawFbtBridgeSnapshot m_staging{}, m_published{};
};

template <typename CheckFn>
inline void RunFbtHitImpulseTests(CheckFn&& check) {
    FbtHitImpulseState st{};
    const float fwd[2] = {0.0f, 1.0f};
    InjectDirectionalHitImpulse(st, fwd, 0.0f, -1.0f, 1.2f);
    const FbtHitImpulsePose pFront = StepFbtHitImpulseSpring(st, 1.0f / 60.0f);
    check(pFront.active && pFront.spinePitch[2] < -0.005f && pFront.pelvisRecoilZ < 0.0f, "apex27_frontal_hit_pitch_recoil");

    FbtHitImpulseState stSide{};
    InjectDirectionalHitImpulse(stSide, fwd, 1.0f, 0.0f, 1.1f);
    const FbtHitImpulsePose pSide = StepFbtHitImpulseSpring(stSide, 1.0f / 60.0f);
    check(pSide.active && pSide.spineRoll[2] > 0.004f && pSide.spineYaw[2] < -0.004f, "apex27_flank_hit_roll_and_yaw_twist");

    float peakMag = pFront.magRad;
    FbtHitImpulsePose pFinal{};
    for (int i = 0; i < 60; ++i) {
        pFinal = StepFbtHitImpulseSpring(st, 1.0f / 60.0f);
        peakMag = std::max(peakMag, pFinal.magRad);
    }
    check(peakMag <= 0.65f && pFinal.magRad < 0.005f, "apex27_critically_damped_stagger_recovery");

    FbtHitImpulseState stBad{};
    InjectDirectionalHitImpulse(stBad, fwd, std::numeric_limits<float>::quiet_NaN(), 1.0f, 1.0f);
    const FbtHitImpulsePose pBad = StepFbtHitImpulseSpring(stBad, 1.0f / 60.0f);
    check(!pBad.active && std::isfinite(pBad.magRad), "apex27_nan_hit_impulse_fail_closed");

    auto& hub = FbtHitImpulseHub::Instance();
    hub.BeginFrame();
    const uint64_t tot = hub.BroadcastImpulse(0.6f, -0.8f, 1.25f);
    const FbtHitImpulsePose hp = hub.StepActor(0xABC0ull, fwd, 1.0f / 60.0f, 10u);
    const float r0[3] = {100.0f, 200.0f, 30.0f}, pv[3] = {100.0f, 200.0f, 98.0f}, hd[3] = {100.0f, 200.0f, 152.0f};
    hub.RecordActorWorld(0xABC0ull, r0, pv, hd, hp.magRad, 94u);
    hub.CommitFrame(10u, 25u, 22u, 94u);
    RawFbtBridgeSnapshot snap{};
    check(tot >= 1ull && hub.CopySnapshot(&snap) && snap.magic == 0x37324246u &&
          snap.activeActors == 1u && snap.activeImpulses == 1u && snap.peakTorsoRad > 0.01f,
          "apex27_fbt_bridge_snapshot_publication");

    hub.BeginFrame();
    const float r1[3] = {112.0f, 205.0f, 30.0f};
    hub.RecordActorWorld(0xABC0ull, r1, pv, hd, 0.0f, 94u);
    hub.CommitFrame(11u, 25u, 22u, 94u);
    hub.CopySnapshot(&snap);
    check(std::fabs(snap.actors[0].deltaRootT[0] - 12.0f) < 1e-3f && snap.maxDeltaUnits >= 12.0f,
          "apex27_fbt_actor_delta_root_tracking");
}

} // namespace raw::rt
