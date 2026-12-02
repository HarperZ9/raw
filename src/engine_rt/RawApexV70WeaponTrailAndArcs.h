#pragma once
// RawApexV70WeaponTrailAndArcs.h: Thread-safe 3D Blade-Socket Ring Buffer, Cigolle Octahedral
// Direction Packing, LightUniform Slots [10..13] Streamer (zero cbuffer resize, negative .w sentinel),
// and Live Spatial FDN-8 Combat/Elemental Trigger Bridge. Original work, MIT. Zero em/en dashes.

#include "RawApexV70SpatialFdn8Audio.h"
#include <array>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <mutex>
#include <string>

namespace raw::v70 {

struct BladeSocketKnotV70 {
    float tipW[3]{};
    float dirW[3]{0.0f, 0.0f, 1.0f};
    float bladeLenU = 84.0f;
    float energy01 = 0.0f;
    float timeSec = -99.0f;
};

struct WeaponTrailDirectorV70 {
    std::mutex mu;
    std::array<BladeSocketKnotV70, 32> ring{};
    uint32_t head = 0u;
    uint32_t count = 0u;
    std::atomic<int32_t> activeElem{1}; // Default 1 = Blackbody Fire Arc (cycle: Steel/Fire/Frost/Shock)
    std::atomic<float> synthSwingRemSec{0.0f};
    std::atomic<float> synthSwingDurSec{0.44f};
    std::atomic<float> synthOriginX{0.0f};
    std::atomic<float> synthOriginY{0.0f};
    std::atomic<float> synthOriginZ{72.0f};
    std::atomic<float> synthYawRad{0.0f};
    std::atomic<float> synthBladeLenU{92.0f};
    std::atomic<float> clockSec{0.0f};
};

inline WeaponTrailDirectorV70& GlobalTrailDirectorV70() noexcept {
    static WeaponTrailDirectorV70 s_td;
    return s_td;
}

inline void OctEncodeUnitV70(const float d[3], float& outX, float& outY) noexcept {
    const float l1 = std::max(std::fabs(d[0]) + std::fabs(d[1]) + std::fabs(d[2]), 1.0e-5f);
    float ox = d[0] / l1, oy = d[1] / l1;
    if (d[2] < 0.0f) {
        const float tx = (1.0f - std::fabs(oy)) * (ox >= 0.0f ? 1.0f : -1.0f);
        const float ty = (1.0f - std::fabs(ox)) * (oy >= 0.0f ? 1.0f : -1.0f);
        ox = tx; oy = ty;
    }
    outX = std::clamp(ox, -1.0f, 1.0f);
    outY = std::clamp(oy, -1.0f, 1.0f);
}

inline void OctDecodeUnitV70(float ox, float oy, float outD[3]) noexcept {
    float dz = 1.0f - std::fabs(ox) - std::fabs(oy);
    float dx = ox, dy = oy;
    if (dz < 0.0f) {
        const float tx = dx;
        dx += (dx >= 0.0f) ? dz : -dz;
        dy += (dy >= 0.0f) ? dz : -dz;
        (void)tx;
    }
    const float nrm = std::max(std::sqrt(dx * dx + dy * dy + dz * dz), 1.0e-5f);
    outD[0] = dx / nrm; outD[1] = dy / nrm; outD[2] = dz / nrm;
}

inline void PushBladeSocketKnotV70(const float hiltW[3], const float dirUnitW[3], float bladeLenU, float energy01) noexcept {
    auto& td = GlobalTrailDirectorV70();
    const float nowT = td.clockSec.load(std::memory_order_relaxed);
    std::lock_guard<std::mutex> lk(td.mu);
    const float lenSafe = std::clamp(bladeLenU, 36.0f, 132.0f);
    BladeSocketKnotV70 k{};
    k.bladeLenU = lenSafe;
    k.energy01 = std::clamp(energy01, 0.0f, 1.0f);
    k.timeSec = nowT;
    const float dl = std::max(std::sqrt(dirUnitW[0]*dirUnitW[0] + dirUnitW[1]*dirUnitW[1] + dirUnitW[2]*dirUnitW[2]), 1.0e-4f);
    for (int c = 0; c < 3; ++c) {
        k.dirW[c] = dirUnitW[c] / dl;
        k.tipW[c] = hiltW[c] + k.dirW[c] * lenSafe;
    }
    td.ring[td.head & 31u] = k;
    td.head = (td.head + 1u) & 31u;
    td.count = std::min(td.count + 1u, 32u);
}

inline void TriggerElementalCleaveArcV70(const float chestW[3], float yawRad, float bladeLenU, int32_t elemOverride = -1, float vault01 = 0.35f) noexcept {
    EnsureLiveWinMmAudioStreamV70();
    auto& td = GlobalTrailDirectorV70();
    if (elemOverride >= 0 && elemOverride <= 3) td.activeElem.store(elemOverride, std::memory_order_relaxed);
    const int32_t el = td.activeElem.load(std::memory_order_relaxed);
    td.synthOriginX.store(chestW[0], std::memory_order_relaxed);
    td.synthOriginY.store(chestW[1], std::memory_order_relaxed);
    td.synthOriginZ.store(chestW[2], std::memory_order_relaxed);
    td.synthYawRad.store(yawRad, std::memory_order_relaxed);
    td.synthBladeLenU.store(std::clamp(bladeLenU, 42.0f, 124.0f), std::memory_order_relaxed);
    td.synthSwingDurSec.store(0.44f, std::memory_order_relaxed);
    td.synthSwingRemSec.store(0.44f, std::memory_order_release);

    SpatialAudioEventV70 ev{};
    ev.kind = (el == 1) ? CombatAudioEventKind::FireArcWhoosh
            : (el == 2) ? CombatAudioEventKind::FrostArcWhoosh : CombatAudioEventKind::SteelParryClash;
    ev.f1Hz = (bladeLenU > 96.0f) ? 510.0f : 780.0f;
    ev.impactEnergy01 = 0.92f;
    ev.azimuthRad = 0.18f;
    ev.distanceM = 1.6f;
    ev.vaultReverb01 = vault01;
    GlobalFdn8AudioV70().Trigger(ev);
}

inline void StepWeaponTrailDirectorV70(float dtSec, const float fallbackChestW[3], float fallbackYaw) noexcept {
    auto& td = GlobalTrailDirectorV70();
    const float dt = std::clamp(dtSec, 0.001f, 0.05f);
    const float tNow = td.clockSec.load(std::memory_order_relaxed) + dt;
    td.clockSec.store(tNow, std::memory_order_relaxed);

    const float rem = td.synthSwingRemSec.load(std::memory_order_acquire);
    if (rem > 0.0f) {
        const float nextRem = std::max(0.0f, rem - dt);
        td.synthSwingRemSec.store(nextRem, std::memory_order_release);
        const float dur = std::max(td.synthSwingDurSec.load(std::memory_order_relaxed), 0.15f);
        const float ph = 1.0f - (nextRem / dur);
        const float yaw = (std::fabs(td.synthOriginX.load()) > 0.01f) ? td.synthYawRad.load() : fallbackYaw;
        const float cx = (std::fabs(td.synthOriginX.load()) > 0.01f) ? td.synthOriginX.load() : fallbackChestW[0];
        const float cy = (std::fabs(td.synthOriginY.load()) > 0.01f) ? td.synthOriginY.load() : fallbackChestW[1];
        const float cz = (std::fabs(td.synthOriginZ.load()) > 0.01f) ? td.synthOriginZ.load() : fallbackChestW[2];
        // Diagonal overhead-right to low-left cleave arc in world space around actor forward/right!
        const float sweepAng = -1.35f + 2.75f * ph;
        const float fwd[3] = {std::sin(yaw), std::cos(yaw), 0.0f};
        const float rgt[3] = {std::cos(yaw), -std::sin(yaw), 0.0f};
        const float ca = std::cos(sweepAng), sa = std::sin(sweepAng);
        const float dirW[3] = {
            fwd[0] * ca - rgt[0] * sa * 0.92f,
            fwd[1] * ca - rgt[1] * sa * 0.92f,
            -0.52f * sa + 0.18f * ca
        };
        const float hiltW[3] = {cx + fwd[0] * 26.0f - rgt[0] * sa * 14.0f, cy + fwd[1] * 26.0f - rgt[1] * sa * 14.0f, cz + 6.0f - sa * 10.0f};
        const float bell = std::sin(3.14159265f * std::clamp(ph, 0.02f, 0.98f));
        PushBladeSocketKnotV70(hiltW, dirW, td.synthBladeLenU.load(), std::clamp(0.35f + 0.65f * bell, 0.25f, 1.0f));
    }
}

inline int FillWeaponTrailUniformSlotsV70(float outSlots4x8[32]) noexcept {
    if (!outSlots4x8) return 0;
    auto& td = GlobalTrailDirectorV70();
    const float tNow = td.clockSec.load(std::memory_order_relaxed);
    std::lock_guard<std::mutex> lk(td.mu);
    if (td.count < 4u) return 0;
    const uint32_t newestIdx = (td.head + 31u) & 31u;
    const float age0 = tNow - td.ring[newestIdx].timeSec;
    if (age0 > 0.24f || td.ring[newestIdx].energy01 < 0.08f) return 0;

    const float fade = std::clamp(1.0f - age0 / 0.24f, 0.05f, 1.0f);
    const int32_t elem = std::clamp(td.activeElem.load(std::memory_order_relaxed), 0, 3);
    const uint32_t span = std::min<uint32_t>((td.count - 1u) / 3u, 4u);
    const uint32_t step = std::max(span, 1u);
    for (uint32_t k = 0; k < 4u; ++k) {
        const BladeSocketKnotV70& kn = td.ring[(td.head + 31u - k * step) & 31u];
        float ox = 0.0f, oy = 0.0f;
        OctEncodeUnitV70(kn.dirW, ox, oy);
        float* p = &outSlots4x8[k * 8u];
        p[0] = kn.tipW[0];
        p[1] = kn.tipW[1];
        p[2] = kn.tipW[2];
        p[3] = -std::max(kn.bladeLenU, 36.0f); // Negative .w sentinel isolates Slots [10..13] from surface decals!
        p[4] = ox;
        p[5] = oy;
        p[6] = float(elem) + std::clamp(kn.energy01, 0.05f, 0.95f) * 0.95f;
        p[7] = -std::clamp(fade * kn.energy01, 0.02f, 1.0f); // Negative .w < -0.01f confirms active v7.0 ribbon!
    }
    return 1;
}

inline std::string GetAudioAndTrailStatusJsonV70() {
    auto& au = GlobalFdn8AudioV70();
    auto& td = GlobalTrailDirectorV70();
    char buf[256]{};
    std::snprintf(buf, sizeof buf, R"json({"cmd":"v70_status","audio_events":%u,"peak_dbfs":%.2f,"itd_samples":%d,"vault_reverb":%.2f,"weapon_elem":%d,"trail_knots":%u})json",
                  au.eventsTriggered.load(), au.lastPeakDbfs.load(), au.lastItdSamples.load(),
                  au.lastVault01.load(), td.activeElem.load(), td.count);
    return buf;
}

} // namespace raw::v70
