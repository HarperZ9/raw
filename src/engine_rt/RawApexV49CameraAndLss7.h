#pragma once
// RawApexV49CameraAndLss7.h: Bit-exact C++23 parity for raw_lss7_camera_orbit_v49.bld
// plus combined TESCamera::SetState (0x558F90) + ThirdPersonState::UpdateMode (0x8FD920)
// + PlayerCamera::ForceThirdPerson (0x8F8F40) and continuous 3rd-Person Combat Orbit Controller.
// Original work, MIT. Zero UTF-8 em/en dashes.

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>

#ifndef RAW_SIM_PURE_TEST
#include <windows.h>
#endif

namespace raw::v49 {

inline int64_t ClampQ16(int64_t v, int64_t lo, int64_t hi) noexcept {
    return v < lo ? lo : (v > hi ? hi : v);
}

inline int64_t WrapPiQ16(int64_t angleQ16) noexcept {
    constexpr int64_t kPiQ16 = 205887ll;
    constexpr int64_t kTwoPiQ16 = 411775ll;
    int64_t a = angleQ16;
    if (a > kPiQ16) a -= kTwoPiQ16;
    if (a < -kPiQ16) a += kTwoPiQ16;
    return a;
}

inline int64_t StepCombatOrbitYawQ16(int64_t curYawQ16, int64_t rateQ16S, int64_t dtUsec) noexcept {
    const int64_t dtSafe = ClampQ16(dtUsec, 1000ll, 50000ll);
    const int64_t rSafe = ClampQ16(rateQ16S, -262144ll, 262144ll);
    const int64_t deltaQ16 = (rSafe * dtSafe) / 1000000ll;
    return WrapPiQ16(curYawQ16 + deltaQ16);
}

inline int64_t ComputeCombatOrbitZoomQ16(int64_t speedUS, int64_t weaponMassKgQ16) noexcept {
    const int64_t vSafe = ClampQ16(speedUS, 0ll, 550ll);
    const int64_t mSafe = ClampQ16(weaponMassKgQ16, 65536ll, 1310720ll);
    const int64_t baseZoomQ16 = 18350ll;
    const int64_t speedAddQ16 = vSafe * 12ll;
    const int64_t massAddQ16 = mSafe / 256ll;
    return ClampQ16(baseZoomQ16 + speedAddQ16 + massAddQ16, 14418ll, 31457ll);
}

inline int64_t SchedulePassMaskV49(int64_t frameIdx, int64_t isInterior, int64_t rawlss7On) noexcept {
    const int64_t warmup = (frameIdx < 4ll) ? 1ll : 0ll;
    const int64_t phase = frameIdx & 3ll;
    const int64_t bCloud = (warmup != 0ll || (phase & 1ll) == 0ll) ? 1ll : 0ll;
    const int64_t bVol = (warmup != 0ll || phase == 1ll) ? 16ll : 0ll;
    const int64_t bFrox = (warmup != 0ll || phase == 2ll) ? 32ll : 0ll;
    const int64_t bSim = (warmup != 0ll || phase == 3ll) ? 2ll : 0ll;
    const int64_t bGi1 = (isInterior != 0ll || warmup != 0ll || phase == 3ll) ? 4ll : 0ll;
    const int64_t bGi2 = (isInterior != 0ll) ? 8ll : 0ll;
    const int64_t bRlss7 = (rawlss7On != 0ll) ? 64ll : 0ll;
    return bCloud + bSim + bGi1 + bGi2 + bVol + bFrox + bRlss7;
}

inline int64_t EvalRawlss7TrustQ16(int64_t depthDisoccQ16, int64_t mvDivQ16, int64_t folLiftQ16, int64_t isThin) noexcept {
    const int64_t dTerm = (depthDisoccQ16 * 44564ll) / 65536ll;
    const int64_t mTerm = (mvDivQ16 * 38011ll) / 65536ll;
    const int64_t reactQ16 = ClampQ16(dTerm + mTerm, 0ll, 63570ll);
    const int64_t folPen = (isThin != 0ll) ? ((folLiftQ16 * 14418ll) / 65536ll) : 0ll;
    const int64_t keepQ16 = 65536ll - reactQ16;
    const int64_t baseWQ16 = ClampQ16(56361ll - folPen, 13107ll, 61604ll);
    return ClampQ16((keepQ16 * baseWQ16) / 65536ll, 1311ll, 61604ll);
}

template <typename CheckFn>
inline void RunApexV49RuntimeChecks(CheckFn&& check) {
    const int64_t y1 = StepCombatOrbitYawQ16(26214ll, 32768ll, 16667ll);
    const int64_t zm = ComputeCombatOrbitZoomQ16(415ll, 707788ll);
    check(y1 == 26760ll, "apex49_bld_combat_orbit_yaw_step_exact");
    check(zm == 26094ll, "apex49_bld_combat_orbit_zoom_q16_exact");
    check(SchedulePassMaskV49(8ll, 0ll, 1ll) == 65ll, "apex49_bld_phase0_cloud_rawlss7");
    check(SchedulePassMaskV49(9ll, 0ll, 1ll) == 80ll, "apex49_bld_phase1_volfog_rawlss7");
    check(SchedulePassMaskV49(10ll, 0ll, 1ll) == 97ll, "apex49_bld_phase2_cloud_froxel_rawlss7");
    check(SchedulePassMaskV49(11ll, 0ll, 1ll) == 70ll, "apex49_bld_phase3_sim_gi_rawlss7");
    check((SchedulePassMaskV49(2ll, 0ll, 1ll) & 55ll) == 55ll, "apex49_bld_warmup_populates_all_temporal_targets");
    const int64_t trStatic = EvalRawlss7TrustQ16(0ll, 0ll, 19660ll, 0ll);
    const int64_t trFoliage = EvalRawlss7TrustQ16(0ll, 0ll, 32768ll, 1ll);
    const int64_t trDisocc = EvalRawlss7TrustQ16(58982ll, 52428ll, 0ll, 0ll);
    check(trStatic > trFoliage && trFoliage > trDisocc, "apex49_bld_rawlss7_subpixel_trust_ordering");
}

struct CombatOrbitConfig {
    std::atomic<bool> enabled{false};
    std::atomic<float> orbitYawRad{0.48f};
    std::atomic<float> orbitPitchRad{0.11f};
    std::atomic<float> orbitRateRadPerFrame{0.0055f};
    std::atomic<float> targetZoom{0.34f};
    std::atomic<float> shoulderX{18.0f};
    std::atomic<float> shoulderAddY{-48.0f};
    std::atomic<float> shoulderZ{14.0f};
};

inline CombatOrbitConfig& GlobalCombatOrbit() noexcept {
    static CombatOrbitConfig s_cfg{};
    return s_cfg;
}

struct CameraOrbitProbe {
    uint32_t camSingletonRva = 0u;
    uint32_t setStateRva = 0u;
    uint32_t updateModeRva = 0u;
    uint32_t force3pRva = 0u;
    uint32_t camStateBefore = 0xFFFFFFFFu;
    uint32_t camStateAfter = 0xFFFFFFFFu;
    float freeYawRad = 0.0f;
    float zoomOffset = 0.0f;
    bool invokedSetState = false;
};

#ifndef RAW_SIM_PURE_TEST

inline bool VerifyBytesPrefix(const uint8_t* p, const uint8_t* sig, size_t n) noexcept {
    for (size_t i = 0u; i < n; ++i) {
        if (p[i] != sig[i]) return false;
    }
    return true;
}

inline void ResolveCameraV49Rvas(const uint8_t* modBase, uint32_t& outCamSing,
                                 uint32_t& outSetState, uint32_t& outUpdateMode, uint32_t& outForce3p) noexcept {
    static constexpr uint8_t kSigSetState[15] = {0x48,0x89,0x5C,0x24,0x08,0x57,0x48,0x83,0xEC,0x20,0x48,0x8B,0xF9,0x48,0x8B};
    static constexpr uint8_t kSigUpdMode[12]  = {0x8B,0x41,0x5C,0x89,0x41,0x68,0x8B,0x41,0x60,0x89,0x41,0x6C};
    static constexpr uint8_t kSigForce3p[14]  = {0x40,0x57,0x48,0x83,0xEC,0x20,0x48,0x8B,0xF9,0x33,0xC0,0x48,0x8B,0x49};
    outCamSing = 0x31A5478u;
    outSetState = VerifyBytesPrefix(modBase + 0x558F90u, kSigSetState, sizeof kSigSetState) ? 0x558F90u : 0u;
    outUpdateMode = VerifyBytesPrefix(modBase + 0x8FD920u, kSigUpdMode, sizeof kSigUpdMode) ? 0x8FD920u : 0u;
    outForce3p = VerifyBytesPrefix(modBase + 0x8F8F40u, kSigForce3p, sizeof kSigForce3p) ? 0x8F8F40u : 0u;
}

inline void ApplyThirdPersonOrbitFraming(uint8_t* tps, float yawRad, float pitchRad, float zoom,
                                         float shX, float shY, float shZ) noexcept {
    const float sh[3] = {shX, shY, shZ};
    std::memcpy(tps + 0x5Cu, sh, sizeof sh);
    std::memcpy(tps + 0x68u, sh, sizeof sh);
    std::memcpy(tps + 0x74u, &zoom, sizeof(float));
    std::memcpy(tps + 0x78u, &zoom, sizeof(float));
    std::memcpy(tps + 0x84u, &zoom, sizeof(float));
    std::memcpy(tps + 0xD4u, &yawRad, sizeof(float));
    std::memcpy(tps + 0xD8u, &pitchRad, sizeof(float));
    tps[0xDFu] = 1u;
    tps[0xE0u] = 1u;
}

inline CameraOrbitProbe SehForceThirdPersonCombatOrbit(const uint8_t* modBase, bool advanceStep) noexcept {
    CameraOrbitProbe out{};
    if (!modBase) return out;
    __try {
        uint32_t camRva = 0u, setStateRva = 0u, updModeRva = 0u, f3pRva = 0u;
        ResolveCameraV49Rvas(modBase, camRva, setStateRva, updModeRva, f3pRva);
        out.camSingletonRva = camRva;
        out.setStateRva = setStateRva;
        out.updateModeRva = updModeRva;
        out.force3pRva = f3pRva;
        if (!camRva || !setStateRva) return out;

        uint8_t* cam = *reinterpret_cast<uint8_t* const*>(modBase + camRva);
        if (!cam || reinterpret_cast<uintptr_t>(cam) < 0x10000ull) return out;

        if (const uint8_t* st = *reinterpret_cast<const uint8_t* const*>(cam + 0x28u)) {
            out.camStateBefore = *reinterpret_cast<const uint32_t*>(st + 0x18u);
        }
        uint8_t* tps = *reinterpret_cast<uint8_t* const*>(cam + 0x100u);
        if (!tps || reinterpret_cast<uintptr_t>(tps) < 0x10000ull) return out;
        if (*reinterpret_cast<const uint32_t*>(tps + 0x18u) != 9u) return out;

        auto& cfg = GlobalCombatOrbit();
        float yaw = cfg.orbitYawRad.load(std::memory_order_relaxed);
        const float pitch = cfg.orbitPitchRad.load(std::memory_order_relaxed);
        const float zoom = cfg.targetZoom.load(std::memory_order_relaxed);
        if (advanceStep) {
            yaw += cfg.orbitRateRadPerFrame.load(std::memory_order_relaxed);
            if (yaw > 3.14159265f) yaw -= 6.2831853f;
            if (yaw < -3.14159265f) yaw += 6.2831853f;
            cfg.orbitYawRad.store(yaw, std::memory_order_relaxed);
        }

        if (out.camStateBefore != 9u && out.camStateBefore != 10u) {
            tps[0xDFu] = 1u;
            tps[0xE0u] = 1u;
            if (updModeRva) {
                using UpdModeFn = void(__fastcall*)(void*, uint8_t, uint8_t);
                reinterpret_cast<UpdModeFn>(const_cast<uint8_t*>(modBase + updModeRva))(tps, 0u, 0u);
            }
            using SetStateFn = void(__fastcall*)(void*, void*);
            reinterpret_cast<SetStateFn>(const_cast<uint8_t*>(modBase + setStateRva))(cam, tps);
            out.invokedSetState = true;
        }

        ApplyThirdPersonOrbitFraming(
            tps, yaw, pitch, zoom,
            cfg.shoulderX.load(std::memory_order_relaxed),
            cfg.shoulderAddY.load(std::memory_order_relaxed),
            cfg.shoulderZ.load(std::memory_order_relaxed));

        if (const uint8_t* st2 = *reinterpret_cast<const uint8_t* const*>(cam + 0x28u)) {
            out.camStateAfter = *reinterpret_cast<const uint32_t*>(st2 + 0x18u);
        }
        std::memcpy(&out.freeYawRad, tps + 0xD4u, sizeof(float));
        std::memcpy(&out.zoomOffset, tps + 0x74u, sizeof(float));
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
    return out;
}
#endif

} // namespace raw::v49
