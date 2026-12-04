#pragma once
// RawApexV60CombatAndHudDirector.h: Thread-safe runtime state for 8-Way C2 Dodge-Step/Roll,
// Timed Precision Parry Sparks, Riposte Counter-Cleave, Newtonian Weapon-Mass Poise-Break Hitstop,
// Stamina-Coupled Enemy Posture AI, World-Projected Lock-On HUD (Slot [15]), Parry Sparks (Slot [14]),
// and 2x Native 4K RILSS 8.5-4K Toggle. Original work, MIT. Zero UTF-8 em/en dashes.

#include "RawApexV60CoreMath.h"
#include <atomic>
#include <cmath>
#include <cstdio>
#include <mutex>
#include <string>
#include <unordered_map>

namespace raw::v60 {

struct EnemyCombatEntryV60 {
    float postureDamage01 = 0.0f;  // 0.0 = fresh poise, 1.0 = poise broken!
    float staminaFrac01 = 1.0f;    // 0.0 = exhausted, 1.0 = full stamina
    float regenDelayMs = 0.0f;
    float riposteVulnSec = 0.0f;
    float staggerFlash01 = 0.0f;
    EnemyTacticV60 tactic = EnemyTacticV60::AggressivePress;
};

struct ApexV60Director {
    std::mutex mu;
    std::unordered_map<uint32_t, EnemyCombatEntryV60> enemies;
    // 8-Way Lock-On C2 Dodge-Step / Roll
    std::atomic<bool> dodgeActive{false};
    std::atomic<bool> dodgeIsRoll{false};
    std::atomic<float> dodgeElapsedSec{0.0f};
    std::atomic<float> dodgeDurationSec{0.28f};
    std::atomic<float> dodgeDirWorldX{0.0f};
    std::atomic<float> dodgeDirWorldY{1.0f};
    std::atomic<float> lastDodgeTapAgeSec{9.0f};
    // Timed Precision Parry, Riposte & Actor-Only Skeletal Hitstop
    std::atomic<float> parryAnimRemSec{0.0f};
    std::atomic<float> riposteAnimRemSec{0.0f};
    std::atomic<float> riposteReadyRemSec{0.0f};
    std::atomic<float> hitstopRemSec{0.0f};
    std::atomic<float> spamCooldownSec{0.0f};
    std::atomic<int32_t> blockSpamCount{0};
    std::atomic<int32_t> playerParryStreak{0};
    // Live world-space blade-clash anchor (updated per frame from player + locked NPC)
    std::atomic<float> liveClashX{0.0f};
    std::atomic<float> liveClashY{0.0f};
    std::atomic<float> liveClashZ{68.0f};
    std::atomic<float> liveClashYaw{0.0f};
    // Uniform Slot [14]: Ballistic Planckian Steel-on-Steel Parry Sparks
    std::atomic<float> sparkWorldX{0.0f};
    std::atomic<float> sparkWorldY{0.0f};
    std::atomic<float> sparkWorldZ{0.0f};
    std::atomic<float> sparkYawRad{0.0f};
    std::atomic<float> sparkEnergyJ{0.0f};
    std::atomic<float> sparkAgeSec{99.0f};
    std::atomic<float> riposteShock01{0.0f};
    // Uniform Slot [15]: World-Projected Target Lock-On Reticle & Poise/Stamina HUD
    std::atomic<bool> hudLocked{false};
    std::atomic<float> hudChestX{0.0f};
    std::atomic<float> hudChestY{0.0f};
    std::atomic<float> hudChestZ{0.0f};
    std::atomic<float> hudDistU{0.0f};
    std::atomic<float> lockedPoiseHealth01{1.0f};
    std::atomic<float> lockedStamina01{1.0f};
    std::atomic<float> lockedStaggerFlash01{0.0f};
    std::atomic<int32_t> lockedTacticCode{0};
    // Rendering Feature Toggles
    std::atomic<bool> upscale4kEnabled{false};
    std::atomic<bool> neuralBc7Enabled{true};
};

inline ApexV60Director& GlobalV60Director() noexcept {
    static ApexV60Director s_dir;
    return s_dir;
}

inline void TriggerDirectionalDodgeV60(float dirX, float dirY, bool forceRoll) noexcept {
    auto& d = GlobalV60Director();
    const float nrm = std::sqrt(dirX * dirX + dirY * dirY);
    const float nx = (nrm > 1e-4f) ? (dirX / nrm) : 0.0f;
    const float ny = (nrm > 1e-4f) ? (dirY / nrm) : -1.0f;
    const bool isRoll = forceRoll || (d.lastDodgeTapAgeSec.load(std::memory_order_relaxed) < 0.42f);
    d.lastDodgeTapAgeSec.store(0.0f, std::memory_order_relaxed);
    d.dodgeDirWorldX.store(nx, std::memory_order_relaxed);
    d.dodgeDirWorldY.store(ny, std::memory_order_relaxed);
    d.dodgeIsRoll.store(isRoll, std::memory_order_relaxed);
    d.dodgeDurationSec.store(isRoll ? 0.46f : 0.28f, std::memory_order_relaxed);
    d.dodgeElapsedSec.store(0.0f, std::memory_order_relaxed);
    d.dodgeActive.store(true, std::memory_order_release);
}

inline std::string ApplyWeaponPoiseStrikeV60(uint32_t targetHandle, float massKg, float tipVelMps, bool isHeavy, bool isCounter) {
    auto& d = GlobalV60Director();
    const int64_t mQ16 = static_cast<int64_t>(std::clamp(massKg, 0.4f, 10.0f) * 65536.0f);
    const int64_t vQ16 = static_cast<int64_t>(std::clamp(tipVelMps, 2.0f, 22.0f) * 65536.0f);
    const int64_t dmgQ16 = EvalWeaponPoiseDamageQ16(mQ16, vQ16, isHeavy ? 1ll : 0ll, isCounter ? 1ll : 0ll);
    const float dmg01 = std::clamp(float(dmgQ16) / (65536.0f * 100.0f), 0.06f, 0.85f);
    bool broken = false;
    float remPoise01 = 1.0f;
    {
        std::lock_guard<std::mutex> lk(d.mu);
        auto& e = d.enemies[targetHandle ? targetHandle : 1u];
        e.postureDamage01 = std::min(1.0f, e.postureDamage01 + dmg01);
        e.staminaFrac01 = std::max(0.0f, e.staminaFrac01 - dmg01 * 0.35f);
        e.regenDelayMs = 1150.0f;
        e.staggerFlash01 = 1.0f;
        if (e.postureDamage01 >= 1.0f) {
            broken = true;
            e.riposteVulnSec = 1.65f;
            e.tactic = EnemyTacticV60::RiposteVulnerableStagger;
            d.riposteReadyRemSec.store(1.65f, std::memory_order_relaxed);
        }
        remPoise01 = 1.0f - e.postureDamage01;
    }
    const int64_t hsMs = ComputeHitstopDurationMs(broken ? 1ll : 0ll, 0ll, mQ16, isHeavy ? 1ll : 0ll);
    d.hitstopRemSec.store(float(hsMs) * 0.001f, std::memory_order_relaxed);
    d.lockedPoiseHealth01.store(remPoise01, std::memory_order_relaxed);
    d.lockedStaggerFlash01.store(1.0f, std::memory_order_relaxed);
    char buf[160]{};
    std::snprintf(buf, sizeof buf, "{\"cmd\":\"poise_strike\",\"poise_rem\":%.3f,\"broken\":%s,\"hitstop_ms\":%lld}",
                  remPoise01, broken ? "true" : "false", static_cast<long long>(hsMs));
    return buf;
}

inline std::string TriggerParryOrRiposteV60(bool isRiposte, uint32_t targetHandle, const float clashW[3], float yawRad, float deflectAgeMs = 60.0f) {
    auto& d = GlobalV60Director();
    const uint32_t h = targetHandle ? targetHandle : 1u;
    if (isRiposte) {
        d.riposteAnimRemSec.store(0.52f, std::memory_order_relaxed);
        d.riposteReadyRemSec.store(0.0f, std::memory_order_relaxed);
        d.hitstopRemSec.store(0.048f, std::memory_order_relaxed);
        d.sparkWorldX.store(clashW[0], std::memory_order_relaxed);
        d.sparkWorldY.store(clashW[1], std::memory_order_relaxed);
        d.sparkWorldZ.store(clashW[2], std::memory_order_relaxed);
        d.sparkYawRad.store(yawRad, std::memory_order_relaxed);
        d.sparkEnergyJ.store(240.0f, std::memory_order_relaxed);
        d.riposteShock01.store(1.0f, std::memory_order_relaxed);
        d.sparkAgeSec.store(0.0f, std::memory_order_release);
        {
            std::lock_guard<std::mutex> lk(d.mu);
            auto& e = d.enemies[h];
            e.postureDamage01 = 0.0f;
            e.riposteVulnSec = 0.0f;
            e.staggerFlash01 = 1.0f;
            e.tactic = EnemyTacticV60::AggressivePress;
        }
        d.lockedPoiseHealth01.store(1.0f, std::memory_order_relaxed);
        return "{\"cmd\":\"riposte\",\"ok\":true,\"hitstop_ms\":48}";
    }
    const int32_t spam = d.blockSpamCount.fetch_add(1, std::memory_order_relaxed);
    d.spamCooldownSec.store(0.95f, std::memory_order_relaxed);
    const int64_t grade = EvalParryWindowGrade(static_cast<int64_t>(deflectAgeMs), spam, 0ll);
    const int64_t impQ16 = EvalParryRiposteImpulseQ16(grade, 229376ll, 720896ll, 0ll);
    const float postDmg = (grade == 2ll) ? 0.38f : ((grade == 1ll) ? 0.14f : 0.0f);
    d.parryAnimRemSec.store(0.32f, std::memory_order_relaxed);
    if (grade == 2ll) {
        d.playerParryStreak.fetch_add(1, std::memory_order_relaxed);
        d.hitstopRemSec.store(0.048f, std::memory_order_relaxed);
        d.sparkWorldX.store(clashW[0], std::memory_order_relaxed);
        d.sparkWorldY.store(clashW[1], std::memory_order_relaxed);
        d.sparkWorldZ.store(clashW[2], std::memory_order_relaxed);
        d.sparkYawRad.store(yawRad, std::memory_order_relaxed);
        d.sparkEnergyJ.store(std::clamp(float(impQ16) / 65536.0f * 4.5f, 65.0f, 220.0f), std::memory_order_relaxed);
        d.riposteShock01.store(0.45f, std::memory_order_relaxed);
        d.sparkAgeSec.store(0.0f, std::memory_order_release);
    } else {
        d.playerParryStreak.store(0, std::memory_order_relaxed);
    }
    bool broken = false;
    {
        std::lock_guard<std::mutex> lk(d.mu);
        auto& e = d.enemies[h];
        e.postureDamage01 = std::min(1.0f, e.postureDamage01 + postDmg);
        e.staminaFrac01 = std::max(0.0f, e.staminaFrac01 - postDmg * 0.42f);
        e.regenDelayMs = 1250.0f;
        e.staggerFlash01 = (grade == 2ll) ? 1.0f : 0.4f;
        if (e.postureDamage01 >= 1.0f) {
            broken = true;
            e.riposteVulnSec = 1.65f;
            e.tactic = EnemyTacticV60::RiposteVulnerableStagger;
            d.riposteReadyRemSec.store(1.65f, std::memory_order_relaxed);
        }
        d.lockedPoiseHealth01.store(1.0f - e.postureDamage01, std::memory_order_relaxed);
    }
    char buf[160]{};
    std::snprintf(buf, sizeof buf, "{\"cmd\":\"parry\",\"grade\":%lld,\"broken\":%s}", static_cast<long long>(grade), broken ? "true" : "false");
    return buf;
}


inline std::string TriggerLiveParryOrRiposteV60(bool isRiposte, uint32_t targetHandle, float deflectAgeMs = 60.0f) {
    auto& d = GlobalV60Director();
    const float cw[3] = {d.liveClashX.load(), d.liveClashY.load(), d.liveClashZ.load()};
    return TriggerParryOrRiposteV60(isRiposte, targetHandle, cw, d.liveClashYaw.load(), deflectAgeMs);
}

inline void StepV60CombatTimersAndAi(float dtSec, uint32_t lockedHandle, float lockedDistU) noexcept {
    auto& d = GlobalV60Director();
    const float dt = std::clamp(dtSec, 0.001f, 0.05f);
    const float dtMs = dt * 1000.0f;
    d.lastDodgeTapAgeSec.store(std::min(9.0f, d.lastDodgeTapAgeSec.load(std::memory_order_relaxed) + dt), std::memory_order_relaxed);
    d.parryAnimRemSec.store(std::max(0.0f, d.parryAnimRemSec.load(std::memory_order_relaxed) - dt), std::memory_order_relaxed);
    d.riposteAnimRemSec.store(std::max(0.0f, d.riposteAnimRemSec.load(std::memory_order_relaxed) - dt), std::memory_order_relaxed);
    d.riposteReadyRemSec.store(std::max(0.0f, d.riposteReadyRemSec.load(std::memory_order_relaxed) - dt), std::memory_order_relaxed);
    d.hitstopRemSec.store(std::max(0.0f, d.hitstopRemSec.load(std::memory_order_relaxed) - dt), std::memory_order_relaxed);
    d.sparkAgeSec.store(std::min(99.0f, d.sparkAgeSec.load(std::memory_order_relaxed) + dt), std::memory_order_relaxed);
    d.riposteShock01.store(std::max(0.0f, d.riposteShock01.load(std::memory_order_relaxed) - dt * 2.8f), std::memory_order_relaxed);
    const float sc = std::max(0.0f, d.spamCooldownSec.load(std::memory_order_relaxed) - dt);
    d.spamCooldownSec.store(sc, std::memory_order_relaxed);
    if (sc <= 0.0f) d.blockSpamCount.store(0, std::memory_order_relaxed);

    float poiseH = 1.0f, stamF = 1.0f, flashF = 0.0f;
    int32_t tacCode = 0;
    const int32_t streak = d.playerParryStreak.load(std::memory_order_relaxed);
    {
        std::lock_guard<std::mutex> lk(d.mu);
        for (auto& kv : d.enemies) {
            auto& e = kv.second;
            e.regenDelayMs = std::max(0.0f, e.regenDelayMs - dtMs);
            e.staggerFlash01 = std::max(0.0f, e.staggerFlash01 - dt * 2.4f);
            if (e.riposteVulnSec > 0.0f) {
                e.riposteVulnSec = std::max(0.0f, e.riposteVulnSec - dt);
                if (e.riposteVulnSec <= 0.0f) e.postureDamage01 = 0.35f;
            }
            const int64_t pQ16 = static_cast<int64_t>(e.postureDamage01 * 65536.0f);
            const int64_t sQ16 = static_cast<int64_t>(e.staminaFrac01 * 65536.0f);
            const int64_t tac = SelectEnemyTacticV60(pQ16, sQ16, streak, kv.first == lockedHandle ? int64_t(lockedDistU) : 240ll);
            e.tactic = static_cast<EnemyTacticV60>(tac);
            const float stamRate = (e.tactic == EnemyTacticV60::BackstepCatchBreath) ? 0.34f
                                 : (e.tactic == EnemyTacticV60::GuardRegenerate)     ? 0.09f : 0.18f;
            e.staminaFrac01 = std::min(1.0f, e.staminaFrac01 + stamRate * dt);
            if (e.riposteVulnSec <= 0.0f) {
                const int64_t nextP = StepEnemyPostureRecoveryQ16(
                    pQ16, int64_t(e.staminaFrac01 * 65536.0f), int64_t(e.regenDelayMs),
                    e.tactic == EnemyTacticV60::GuardRegenerate ? 1ll : 0ll, int64_t(dtMs));
                e.postureDamage01 = std::clamp(float(nextP) / 65536.0f, 0.0f, 0.99f);
            }
        }
        if (lockedHandle != 0u) {
            auto& e = d.enemies[lockedHandle];
            poiseH = std::clamp(1.0f - e.postureDamage01, 0.0f, 1.0f);
            stamF = e.staminaFrac01;
            flashF = e.staggerFlash01;
            tacCode = static_cast<int32_t>(e.tactic);
        }
    }
    d.lockedPoiseHealth01.store(poiseH, std::memory_order_relaxed);
    d.lockedStamina01.store(stamF, std::memory_order_relaxed);
    d.lockedStaggerFlash01.store(flashF, std::memory_order_relaxed);
    d.lockedTacticCode.store(tacCode, std::memory_order_relaxed);
}

inline int FillParrySparkUniformsV60(float out8[8]) noexcept {
    if (!out8) return 0;
    auto& d = GlobalV60Director();
    const float age = d.sparkAgeSec.load(std::memory_order_acquire);
    const float energy = d.sparkEnergyJ.load(std::memory_order_relaxed);
    if (age < 0.0f || age > 0.85f || energy < 2.0f) return 0;
    out8[0] = d.sparkWorldX.load(std::memory_order_relaxed);
    out8[1] = d.sparkWorldY.load(std::memory_order_relaxed);
    out8[2] = d.sparkWorldZ.load(std::memory_order_relaxed);
    out8[3] = -energy; // Negative .w sentinel keeps surface decal pass [0..13] 100% isolated!
    out8[4] = 88.0f;   // Slot [14] Parry Sparks sentinel
    out8[5] = age;
    out8[6] = d.sparkYawRad.load(std::memory_order_relaxed);
    out8[7] = d.riposteShock01.load(std::memory_order_relaxed);
    return 1;
}

inline int FillLockOnHudUniformsV60(float out8[8]) noexcept {
    if (!out8) return 0;
    auto& d = GlobalV60Director();
    if (!d.hudLocked.load(std::memory_order_acquire)) return 0;
    const float distU = d.hudDistU.load(std::memory_order_relaxed);
    const float poise01 = d.lockedPoiseHealth01.load(std::memory_order_relaxed);
    const float flash01 = d.lockedStaggerFlash01.load(std::memory_order_relaxed);
    const int64_t aQ16 = EvalReticlePoiseAlphaQ16(1ll, int64_t(distU), int64_t(poise01 * 65536.0f), int64_t(flash01 * 65536.0f));
    if (aQ16 <= 0ll) return 0;
    const int32_t tac = std::clamp(d.lockedTacticCode.load(std::memory_order_relaxed), 0, 4);
    const float stam = std::clamp(d.lockedStamina01.load(std::memory_order_relaxed), 0.0f, 0.98f);
    const uint32_t flags = (d.hitstopRemSec.load(std::memory_order_relaxed) > 0.001f ? 1u : 0u)
                         | (d.riposteReadyRemSec.load(std::memory_order_relaxed) > 0.01f ? 2u : 0u);
    out8[0] = d.hudChestX.load(std::memory_order_relaxed);
    out8[1] = d.hudChestY.load(std::memory_order_relaxed);
    out8[2] = d.hudChestZ.load(std::memory_order_relaxed);
    out8[3] = -(poise01 + 0.001f); // Negative .w sentinel keeps surface decal pass 100% isolated!
    out8[4] = 77.0f;               // Slot [15] Lock-On HUD sentinel
    out8[5] = float(tac) + stam * 0.98f;
    out8[6] = float(flags);
    out8[7] = std::clamp(float(aQ16) / 65536.0f, 0.0f, 1.0f);
    return 1;
}

} // namespace raw::v60
