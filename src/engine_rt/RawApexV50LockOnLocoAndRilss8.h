#pragma once
// RawApexV50LockOnLocoAndRilss8.h: Bit-exact C++23 parity for raw_apex_v50_lockon_loco_rilss8.bld
// plus Live NPC Target Lock-On Scanner, Critically-Damped Head-to-Boots Third-Person Framing,
// and Multi-Frame RILSS 8.0 / Dungeon-DLC Realm Telemetry. Original work, MIT. Zero em/en dashes.

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>

#ifndef RAW_SIM_PURE_TEST
#include <windows.h>
#include "RawApexV49CameraAndLss7.h"
#include "rt_softbody.h"
#endif

namespace raw::v50 {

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

inline int64_t StepCritSpringYawQ16(int64_t curQ16, int64_t targetQ16, int64_t omegaQ16, int64_t dtUsec) noexcept {
    const int64_t dtSafe = ClampQ16(dtUsec, 1000ll, 50000ll);
    const int64_t omSafe = ClampQ16(omegaQ16, 65536ll, 1048576ll);
    const int64_t errQ16 = WrapPiQ16(targetQ16 - curQ16);
    const int64_t num = (omSafe * dtSafe) / 1000000ll;
    const int64_t den = 65536ll + num;
    const int64_t alphaQ16 = ClampQ16((num * 65536ll) / den, 0ll, 58982ll);
    return WrapPiQ16(curQ16 + (errQ16 * alphaQ16) / 65536ll);
}

inline int64_t ComputeLockOnZoomQ16(int64_t distU, int64_t speedUS, int64_t swingActive) noexcept {
    const int64_t dSafe = ClampQ16(distU, 80ll, 2600ll);
    const int64_t vSafe = ClampQ16(speedUS, 0ll, 520ll);
    const int64_t swingAdd = (swingActive != 0ll) ? 2621ll : 0ll;
    return ClampQ16(35389ll + dSafe * 2ll + vSafe * 8ll + swingAdd, 34078ll, 44564ll);
}

inline int64_t EvalRilss8FourFrameBlendQ16(int64_t d1Q16, int64_t d2Q16, int64_t d3Q16, int64_t disoccQ16) noexcept {
    const int64_t w1 = ClampQ16(65536ll - d1Q16, 4096ll, 65536ll);
    const int64_t w2 = ClampQ16(52428ll - d2Q16, 2048ll, 52428ll);
    const int64_t w3 = ClampQ16(39321ll - d3Q16, 1024ll, 39321ll);
    const int64_t multiSum = (w1 * 38011ll + w2 * 18350ll + w3 * 9175ll) / 65536ll;
    const int64_t keepQ16 = ClampQ16(65536ll - disoccQ16, 2621ll, 65536ll);
    return ClampQ16((multiSum * keepQ16) / 65536ll, 2621ll, 61604ll);
}

inline int64_t ClassifyDungeonDlcRealm(int64_t isInt, int64_t ambRQ16, int64_t ambGQ16, int64_t ambBQ16) noexcept {
    if (isInt == 0ll) return 0ll;
    if ((ambGQ16 * 100ll) > (ambRQ16 * 112ll) && (ambGQ16 * 100ll) > (ambBQ16 * 108ll)) return 18ll;
    if ((ambBQ16 * 100ll) > (ambGQ16 * 114ll)) {
        return ((ambRQ16 * 100ll) > (ambGQ16 * 94ll)) ? 15ll : 14ll;
    }
    return ((ambRQ16 * 100ll) > (ambBQ16 * 125ll)) ? 11ll : 12ll;
}

template <typename CheckFn>
inline void RunApexV50RuntimeChecks(CheckFn&& check) {
    const int64_t y1 = StepCritSpringYawQ16(0ll, 32768ll, 524288ll, 16667ll);
    check(y1 > 3000ll && y1 < 12000ll, "apex50_bld_crit_spring_yaw_step_monotonic");
    const int64_t zmIdle = ComputeLockOnZoomQ16(300ll, 0ll, 0ll);
    const int64_t zmCombat = ComputeLockOnZoomQ16(600ll, 380ll, 1ll);
    check(zmIdle >= 34078ll && zmCombat > zmIdle && zmCombat <= 44564ll, "apex50_bld_fullbody_lockon_zoom_bounds");
    const int64_t bStatic = EvalRilss8FourFrameBlendQ16(2048ll, 3072ll, 4096ll, 0ll);
    const int64_t bDisocc = EvalRilss8FourFrameBlendQ16(32768ll, 40960ll, 49152ll, 58982ll);
    check(bStatic > 50000ll && bDisocc < 8000ll && bStatic > bDisocc, "apex50_bld_rilss8_4frame_attn_vs_disocc");
    check(ClassifyDungeonDlcRealm(1ll, 8192ll, 16384ll, 9000ll) == 18ll, "apex50_bld_realm_apocrypha_emerald");
    check(ClassifyDungeonDlcRealm(1ll, 13000ll, 9000ll, 16384ll) == 15ll, "apex50_bld_realm_soul_cairn_violet");
    check(ClassifyDungeonDlcRealm(1ll, 6000ll, 12000ll, 16384ll) == 14ll, "apex50_bld_realm_blackreach_biolum");
    check(ClassifyDungeonDlcRealm(1ll, 15000ll, 12000ll, 8000ll) == 11ll, "apex50_bld_realm_dwemer_bronze");
    check(ClassifyDungeonDlcRealm(1ll, 8000ll, 8000ll, 8200ll) == 12ll, "apex50_bld_realm_nordic_barrow");
}

struct LockOnDirectorConfig {
    std::atomic<bool> enabled{false};
    std::atomic<bool> lockOnActive{false};
    std::atomic<bool> combatStanceActive{false};
    std::atomic<uint32_t> lockedHandle{0u};
    std::atomic<uint32_t> candidateCount{0u};
    std::atomic<float> targetDistU{0.0f};
    std::atomic<float> targetRelBearingRad{0.0f};
    std::atomic<float> curYawRad{-0.16f};
    std::atomic<float> curPitchRad{-0.02f};
    std::atomic<float> curZoom{0.56f};
    std::atomic<float> shoulderX{24.0f};
    std::atomic<float> shoulderY{-112.0f};
    std::atomic<float> shoulderZ{-6.0f};
};

inline LockOnDirectorConfig& GlobalLockOnDirector() noexcept {
    static LockOnDirectorConfig s_dir{};
    return s_dir;
}

struct LockOnStepReport {
    uint32_t camStateBefore = 0xFFFFFFFFu;
    uint32_t camStateAfter = 0xFFFFFFFFu;
    uint32_t lockedHandle = 0u;
    uint32_t candidates = 0u;
    float targetDistU = 0.0f;
    float relBearingRad = 0.0f;
    float freeYawRad = 0.0f;
    float zoomOffset = 0.0f;
    float turnStepRad = 0.0f;
    bool locked = false;
};

#ifndef RAW_SIM_PURE_TEST

inline bool ReadPlayerFrameV50(const uint8_t* modBase, const void*& outPc, float outPos[3], float outFwdXY[2]) noexcept {
    outPc = *reinterpret_cast<void* const*>(modBase + raw::rt::ce17104::kRvaPlayerSingleton);
    if (!outPc || reinterpret_cast<uintptr_t>(outPc) < 0x10000ull) return false;
    std::memcpy(outPos, static_cast<const uint8_t*>(outPc) + raw::rt::ce17104::kOffRefrLocation, 12);
    outFwdXY[0] = 0.0f; outFwdXY[1] = 1.0f;
    if (void* root3d = raw::rt::ResolveRefr3DRoot(outPc, false)) {
        float r[9]{};
        std::memcpy(r, static_cast<const uint8_t*>(root3d) + raw::rt::ce17104::kOffNiWorldRotate, 36);
        const float fl = std::hypot(r[1], r[4]);
        if (fl > 1.0e-4f) { outFwdXY[0] = r[1] / fl; outFwdXY[1] = r[4] / fl; }
    }
    return std::isfinite(outPos[0]) && std::isfinite(outPos[1]) && std::isfinite(outPos[2]);
}

inline uint32_t SehAcquireLockOnTargetV50(const uint8_t* modBase, bool cycleNext,
                                          float* outDistU = nullptr, float* outBearing = nullptr,
                                          uint32_t* outCount = nullptr) noexcept {
    if (!modBase) return 0u;
    __try {
        const void* pc = nullptr; float pPos[3]{}, fwd[2]{};
        if (!ReadPlayerFrameV50(modBase, pc, pPos, fwd)) return 0u;
        const uint8_t* pl = *reinterpret_cast<const uint8_t* const*>(modBase + raw::rt::ce17104::kRvaProcessListsSingleton);
        if (!pl || reinterpret_cast<uintptr_t>(pl) < 0x10000ull) return 0u;
        const uint32_t* handles = *reinterpret_cast<const uint32_t* const*>(pl + raw::rt::ce17104::kOffProcessListsHighData);
        const uint32_t count = *reinterpret_cast<const uint32_t*>(pl + raw::rt::ce17104::kOffProcessListsHighSize);
        if (!handles || count == 0u || count > 512u) return 0u;
        const void* entriesBase = modBase + raw::rt::ce17104::kRvaHandleEntriesInline;
        const uint32_t prevH = GlobalLockOnDirector().lockedHandle.load(std::memory_order_relaxed);
        uint32_t candH[64]{}; float candDist[64]{}, candBear[64]{}, candScore[64]{}; uint32_t nCand = 0u;
        const float rx = fwd[1], ry = -fwd[0];
        for (uint32_t i = 0u; i < count && nCand < 64u; ++i) {
            const uint32_t h = handles[i];
            void* refr = raw::rt::ResolveHandleEntryRefr(entriesBase, h);
            if (!refr || refr == pc) continue;
            if (*reinterpret_cast<const uint8_t*>(static_cast<const uint8_t*>(refr) + raw::rt::ce17104::kOffRefrFormType) != 62u) continue;
            if (!raw::rt::ResolveRefr3DRoot(refr, false)) continue;
            float tPos[3]{};
            std::memcpy(tPos, static_cast<const uint8_t*>(refr) + raw::rt::ce17104::kOffRefrLocation, 12);
            const float dx = tPos[0] - pPos[0], dy = tPos[1] - pPos[1], dz = tPos[2] - pPos[2];
            const float dXY = std::hypot(dx, dy);
            if (!std::isfinite(dXY) || dXY < 55.0f || dXY > 3200.0f || std::fabs(dz) > 950.0f) continue;
            const float bear = std::atan2(dx * rx + dy * ry, dx * fwd[0] + dy * fwd[1]);
            candH[nCand] = h; candDist[nCand] = dXY; candBear[nCand] = bear;
            candScore[nCand] = dXY * (1.0f + 0.30f * std::fabs(bear));
            ++nCand;
        }
        if (outCount) *outCount = nCand;
        GlobalLockOnDirector().candidateCount.store(nCand, std::memory_order_relaxed);
        if (nCand == 0u) return 0u;
        uint32_t pick = 0u;
        for (uint32_t i = 1u; i < nCand; ++i) if (candScore[i] < candScore[pick]) pick = i;
        if (cycleNext && prevH != 0u) {
            for (uint32_t i = 0u; i < nCand; ++i) if (candH[i] == prevH) { pick = (i + 1u) % nCand; break; }
        }
        if (outDistU) *outDistU = candDist[pick];
        if (outBearing) *outBearing = candBear[pick];
        return candH[pick];
    } __except (EXCEPTION_EXECUTE_HANDLER) { return 0u; }
}

inline LockOnStepReport SehStepThirdPersonLockOnFramingV50(const uint8_t* modBase, float dtSec, bool isMoving) noexcept {
    LockOnStepReport rep{};
    if (!modBase) return rep;
    __try {
        uint32_t camRva = 0u, setStateRva = 0u, updModeRva = 0u, f3pRva = 0u;
        raw::v49::ResolveCameraV49Rvas(modBase, camRva, setStateRva, updModeRva, f3pRva);
        if (!camRva || !setStateRva) return rep;
        uint8_t* cam = *reinterpret_cast<uint8_t* const*>(modBase + camRva);
        if (!cam || reinterpret_cast<uintptr_t>(cam) < 0x10000ull) return rep;
        if (const uint8_t* st = *reinterpret_cast<const uint8_t* const*>(cam + 0x28u))
            rep.camStateBefore = *reinterpret_cast<const uint32_t*>(st + 0x18u);
        uint8_t* tps = *reinterpret_cast<uint8_t* const*>(cam + 0x100u);
        if (!tps || reinterpret_cast<uintptr_t>(tps) < 0x10000ull || *reinterpret_cast<const uint32_t*>(tps + 0x18u) != 9u) return rep;
        if (rep.camStateBefore != 9u && rep.camStateBefore != 10u) {
            tps[0xDFu] = 1u; tps[0xE0u] = 1u;
            if (updModeRva) reinterpret_cast<void(__fastcall*)(void*, uint8_t, uint8_t)>(const_cast<uint8_t*>(modBase + updModeRva))(tps, 0u, 0u);
            reinterpret_cast<void(__fastcall*)(void*, void*)>(const_cast<uint8_t*>(modBase + setStateRva))(cam, tps);
        }
        auto& dir = GlobalLockOnDirector();
        float desiredYaw = -0.18f, desiredPitch = -0.02f, distU = 380.0f;
        if (dir.lockOnActive.load(std::memory_order_relaxed)) {
            uint32_t h = dir.lockedHandle.load(std::memory_order_relaxed);
            const void* pc = nullptr; float pPos[3]{}, fwd[2]{};
            bool validLock = false;
            if (h != 0u && ReadPlayerFrameV50(modBase, pc, pPos, fwd)) {
                void* refr = raw::rt::ResolveHandleEntryRefr(modBase + raw::rt::ce17104::kRvaHandleEntriesInline, h);
                if (refr && refr != pc && raw::rt::ResolveRefr3DRoot(refr, false)) {
                    float tPos[3]{};
                    std::memcpy(tPos, static_cast<const uint8_t*>(refr) + raw::rt::ce17104::kOffRefrLocation, 12);
                    const float dx = tPos[0] - pPos[0], dy = tPos[1] - pPos[1], dz = tPos[2] - pPos[2];
                    distU = std::hypot(dx, dy);
                    if (std::isfinite(distU) && distU >= 45.0f && distU <= 3400.0f) {
                        const float bear = std::atan2(dx * fwd[1] - dy * fwd[0], dx * fwd[0] + dy * fwd[1]);
                        rep.locked = true; rep.lockedHandle = h; rep.targetDistU = distU; rep.relBearingRad = bear;
                        if (std::fabs(bear) > 0.08f && !isMoving) rep.turnStepRad = std::clamp(bear * 0.22f, -0.11f, 0.11f);
                        desiredYaw = std::clamp(-bear * 0.65f - 0.12f, -0.85f, 0.85f);
                        desiredPitch = std::clamp(-std::atan2(dz + 8.0f, std::max(distU, 90.0f)) * 0.42f - 0.02f, -0.18f, 0.14f);
                        validLock = true;
                    }
                }
            }
            if (!validLock) {
                float acqDist = 0.0f, acqBear = 0.0f; uint32_t acqCnt = 0u;
                h = SehAcquireLockOnTargetV50(modBase, false, &acqDist, &acqBear, &acqCnt);
                dir.lockedHandle.store(h, std::memory_order_relaxed);
                rep.candidates = acqCnt;
                if (h != 0u) {
                    rep.locked = true; rep.lockedHandle = h; rep.targetDistU = acqDist; rep.relBearingRad = acqBear;
                    if (std::fabs(acqBear) > 0.08f && !isMoving) rep.turnStepRad = std::clamp(acqBear * 0.22f, -0.11f, 0.11f);
                    desiredYaw = std::clamp(-acqBear * 0.65f - 0.12f, -0.85f, 0.85f);
                    distU = acqDist;
                }
            }
        }
        dir.targetDistU.store(rep.targetDistU, std::memory_order_relaxed);
        dir.targetRelBearingRad.store(rep.relBearingRad, std::memory_order_relaxed);
        const int64_t dtUs = static_cast<int64_t>(std::clamp(dtSec, 0.004f, 0.05f) * 1000000.0f);
        const int64_t nextYawQ16 = StepCritSpringYawQ16(
            static_cast<int64_t>(dir.curYawRad.load(std::memory_order_relaxed) * 65536.0f),
            static_cast<int64_t>(desiredYaw * 65536.0f), 589824ll, dtUs);
        const float yawNow = static_cast<float>(nextYawQ16) / 65536.0f;
        const float pitchNow = dir.curPitchRad.load(std::memory_order_relaxed) * 0.82f + desiredPitch * 0.18f;
        const float zoomTarget = static_cast<float>(ComputeLockOnZoomQ16(
            static_cast<int64_t>(distU), isMoving ? 360ll : 0ll,
            dir.combatStanceActive.load(std::memory_order_relaxed) ? 1ll : 0ll)) / 65536.0f;
        const float zoomNow = dir.curZoom.load(std::memory_order_relaxed) * 0.84f + zoomTarget * 0.16f;
        dir.curYawRad.store(yawNow, std::memory_order_relaxed);
        dir.curPitchRad.store(pitchNow, std::memory_order_relaxed);
        dir.curZoom.store(zoomNow, std::memory_order_relaxed);
        raw::v49::ApplyThirdPersonOrbitFraming(
            tps, yawNow, pitchNow, zoomNow,
            dir.shoulderX.load(std::memory_order_relaxed),
            dir.shoulderY.load(std::memory_order_relaxed),
            dir.shoulderZ.load(std::memory_order_relaxed));
        if (const uint8_t* st2 = *reinterpret_cast<const uint8_t* const*>(cam + 0x28u))
            rep.camStateAfter = *reinterpret_cast<const uint32_t*>(st2 + 0x18u);
        rep.freeYawRad = yawNow; rep.zoomOffset = zoomNow;
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
    return rep;
}

inline std::string ExecuteLockOnCommand(const uint8_t* modBase, const std::string& sub) {
    auto& dir = GlobalLockOnDirector();
    dir.enabled.store(true, std::memory_order_relaxed);
    raw::v49::GlobalCombatOrbit().enabled.store(false, std::memory_order_relaxed);
    const std::string mode = sub.empty() ? "acquire" : sub;
    float distU = 0.0f, bear = 0.0f; uint32_t cnt = 0u;
    if (mode == "off") {
        dir.lockOnActive.store(false, std::memory_order_relaxed);
        dir.lockedHandle.store(0u, std::memory_order_relaxed);
    } else if (mode == "toggle" && dir.lockOnActive.load(std::memory_order_relaxed)) {
        dir.lockOnActive.store(false, std::memory_order_relaxed);
        dir.lockedHandle.store(0u, std::memory_order_relaxed);
    } else if (mode != "status") {
        const uint32_t h = SehAcquireLockOnTargetV50(modBase, mode == "next", &distU, &bear, &cnt);
        dir.lockedHandle.store(h, std::memory_order_relaxed);
        dir.lockOnActive.store(true, std::memory_order_relaxed);
        dir.combatStanceActive.store(true, std::memory_order_relaxed);
    }
    const LockOnStepReport rep = SehStepThirdPersonLockOnFramingV50(modBase, 1.0f / 60.0f, false);
    char jb[448];
    std::snprintf(jb, sizeof jb,
                  "{\"cmd\":\"lock_on\",\"ok\":true,\"mode\":\"%s\",\"locked\":%s,\"handle\":\"0x%X\","
                  "\"candidates\":%u,\"target_dist_u\":%.2f,\"rel_bearing_rad\":%.4f,"
                  "\"cam_state\":%u,\"free_yaw\":%.4f,\"zoom\":%.4f}",
                  mode.c_str(), rep.locked ? "true" : "false", rep.lockedHandle,
                  std::max(cnt, dir.candidateCount.load(std::memory_order_relaxed)),
                  rep.targetDistU, rep.relBearingRad, rep.camStateAfter, rep.freeYawRad, rep.zoomOffset);
    return jb;
}

#endif // RAW_SIM_PURE_TEST

} // namespace raw::v50
