#pragma once
// RawApexV60LiveCameraAndDodge.h: Live Win32/SEH Natural 3rd-Person Camera (shY = 0 collision-safe
// pivot, 100% unlocked mouse & scroll-wheel freedom), Auto-Releasing ProcessLists Target Lock-On Chest
// Anchor, and 8-Way Directional C2 Quintic Dodge-Step/Roll Displacement.
// Original work, MIT. Zero UTF-8 em/en dashes.

#include "RawApexV60CombatAndHudDirector.h"

#ifndef RAW_SIM_PURE_TEST
#include <windows.h>
#include "RawApexV50LockOnLocoAndRilss8.h"

namespace raw::v60 {

inline void SehStepCameraDodgeAndPoiseV60(const uint8_t* modBase, float dtSec) noexcept {
    if (!modBase) return;
    auto& d60 = GlobalV60Director();
    auto& dir50 = raw::v50::GlobalLockOnDirector();
    const float dt = std::clamp(dtSec, 0.002f, 0.05f);

    const bool isLocked = dir50.lockOnActive.load(std::memory_order_relaxed);
    uint32_t lockH = isLocked ? dir50.lockedHandle.load(std::memory_order_relaxed) : 0u;
    float lockDist = dir50.targetDistU.load(std::memory_order_relaxed);

    __try {
        uint8_t* player = *reinterpret_cast<uint8_t* const*>(modBase + raw::rt::ce17104::kRvaPlayerSingleton);
        if (!player || reinterpret_cast<uintptr_t>(player) < 0x10000ull) return;
        float pPos[3]{};
        std::memcpy(pPos, player + raw::rt::ce17104::kOffRefrLocation, 12);

        if (d60.dodgeActive.load(std::memory_order_acquire)) {
            const float dur = std::max(d60.dodgeDurationSec.load(std::memory_order_relaxed), 0.15f);
            const float el = d60.dodgeElapsedSec.load(std::memory_order_relaxed) + dt;
            if (el >= dur) {
                d60.dodgeActive.store(false, std::memory_order_release);
                d60.dodgeElapsedSec.store(0.0f, std::memory_order_relaxed);
            } else {
                d60.dodgeElapsedSec.store(el, std::memory_order_relaxed);
                const int64_t phQ16 = static_cast<int64_t>((el / dur) * 65536.0f);
                const float spdU = static_cast<float>(StepDodgeImpulseQ16(
                    phQ16, 420ll, d60.dodgeIsRoll.load(std::memory_order_relaxed) ? 1ll : 0ll));
                pPos[0] += d60.dodgeDirWorldX.load(std::memory_order_relaxed) * spdU * dt;
                pPos[1] += d60.dodgeDirWorldY.load(std::memory_order_relaxed) * spdU * dt;
                std::memcpy(player + raw::rt::ce17104::kOffRefrLocation, pPos, 12);
                if (void* r3 = raw::rt::ResolveRefr3DRoot(player, false))
                    std::memcpy(static_cast<uint8_t*>(r3) + raw::rt::ce17104::kOffNiWorldTranslate, pPos, 12);
            }
        }

        if (lockH != 0u) {
            float tPos[3]{};
            void* tRefr = raw::rt::ResolveHandleEntryRefr(modBase + raw::rt::ce17104::kRvaHandleEntriesInline, lockH);
            const bool resolvedTarget = (tRefr != nullptr && tRefr != player && raw::rt::ResolveRefr3DRoot(tRefr, false) != nullptr);
            if (resolvedTarget) {
                std::memcpy(tPos, static_cast<const uint8_t*>(tRefr) + raw::rt::ce17104::kOffRefrLocation, 12);
                const float dx = tPos[0] - pPos[0], dy = tPos[1] - pPos[1], dz = tPos[2] - pPos[2];
                lockDist = std::sqrt(dx * dx + dy * dy + dz * dz);
                if (lockDist > 2750.0f) {
                    dir50.lockOnActive.store(false, std::memory_order_relaxed);
                    dir50.lockedHandle.store(0u, std::memory_order_relaxed);
                    d60.hudLocked.store(false, std::memory_order_release);
                    lockH = 0u;
                } else {
                    dir50.targetDistU.store(lockDist, std::memory_order_relaxed);
                    d60.hudChestX.store(tPos[0], std::memory_order_relaxed);
                    d60.hudChestY.store(tPos[1], std::memory_order_relaxed);
                    d60.hudChestZ.store(tPos[2] + 68.0f, std::memory_order_relaxed);
                    d60.hudDistU.store(lockDist, std::memory_order_relaxed);
                    d60.hudLocked.store(true, std::memory_order_release);
                    const float cyaw = std::atan2(dx, dy);
                    const float cBlend = std::clamp(88.0f / std::max(lockDist, 88.0f), 0.18f, 0.45f);
                    d60.liveClashX.store(pPos[0] + dx * cBlend, std::memory_order_relaxed);
                    d60.liveClashY.store(pPos[1] + dy * cBlend, std::memory_order_relaxed);
                    d60.liveClashZ.store(pPos[2] + dz * cBlend + 68.0f, std::memory_order_relaxed);
                    d60.liveClashYaw.store(cyaw, std::memory_order_relaxed);
                }
            } else {
                d60.hudLocked.store(false, std::memory_order_release);
                lockH = 0u;
            }
        } else {
            d60.hudLocked.store(false, std::memory_order_release);
            float pRotZ = 0.0f;
            std::memcpy(&pRotZ, player + (raw::rt::ce17104::kOffRefrLocation - 4u), 4);
            d60.liveClashX.store(pPos[0] + std::sin(pRotZ) * 82.0f, std::memory_order_relaxed);
            d60.liveClashY.store(pPos[1] + std::cos(pRotZ) * 82.0f, std::memory_order_relaxed);
            d60.liveClashZ.store(pPos[2] + 68.0f, std::memory_order_relaxed);
            d60.liveClashYaw.store(pRotZ, std::memory_order_relaxed);
        }

        uint32_t camRva = 0u, setStateRva = 0u, updModeRva = 0u, f3pRva = 0u;
        raw::v49::ResolveCameraV49Rvas(modBase, camRva, setStateRva, updModeRva, f3pRva);
        if (camRva) {
            uint8_t* cam = *reinterpret_cast<uint8_t* const*>(modBase + camRva);
            if (cam && reinterpret_cast<uintptr_t>(cam) >= 0x10000ull) {
                uint8_t* tps = *reinterpret_cast<uint8_t* const*>(cam + 0x100u);
                if (tps && reinterpret_cast<uintptr_t>(tps) >= 0x10000ull && *reinterpret_cast<const uint32_t*>(tps + 0x18u) == 9u) {
                    const float shX = 22.0f, shY = 0.0f, shZ = 8.0f;
                    std::memcpy(tps + 0x5Cu, &shX, 4);
                    std::memcpy(tps + 0x60u, &shY, 4);
                    std::memcpy(tps + 0x64u, &shZ, 4);
                    if (lockH != 0u) {
                        (void)raw::v50::SehStepThirdPersonLockOnFramingV50(modBase, dt, false);
                        std::memcpy(tps + 0x60u, &shY, 4); // Keep shY = 0 collision-safe even while locked on!
                    }
                }
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {}

    StepV60CombatTimersAndAi(dt, lockH, lockDist);
}

} // namespace raw::v60
#endif
