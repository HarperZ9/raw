#pragma once
// RawApexV60CoreMath.h: Bit-exact 0-ULP C++23 parity for raw_apex_v60_dodge_parry_hud_4k.bld.
// Covers C2 quintic dodge-roll velocity, timed precision parry/riposte impulse, Newtonian weapon-mass
// poise-break hitstop, stamina-coupled posture AI, world-projected lock-on HUD opacity, and RILSS 8.5-4K
// phase-deficit albedo synthesis. Original work, MIT. Zero UTF-8 em/en dashes.

#include <algorithm>
#include <cstdint>

namespace raw::v60 {

enum class EnemyTacticV60 : int64_t {
    AggressivePress = 0,
    FeintBaitParry = 1,
    GuardRegenerate = 2,
    BackstepCatchBreath = 3,
    RiposteVulnerableStagger = 4
};

inline int64_t ClampQ16(int64_t v, int64_t lo, int64_t hi) noexcept {
    return v < lo ? lo : (v > hi ? hi : v);
}

inline int64_t StepDodgeImpulseQ16(int64_t phaseQ16, int64_t peakSpeedUS, int64_t isRoll) noexcept {
    const int64_t u = ClampQ16(phaseQ16, 0ll, 65536ll);
    const int64_t invU = 65536ll - u;
    const int64_t u2 = (u * u) / 65536ll;
    const int64_t inv2 = (invU * invU) / 65536ll;
    const int64_t bellQ16 = ClampQ16((16ll * u2 * inv2) / 65536ll, 0ll, 65536ll);
    const int64_t rollMultQ16 = (isRoll != 0ll) ? 79953ll : 65536ll;
    const int64_t effPeak = (ClampQ16(peakSpeedUS, 120ll, 620ll) * rollMultQ16) / 65536ll;
    return (effPeak * bellQ16) / 65536ll;
}

inline int64_t EvalParryWindowGrade(int64_t deflectAgeMs, int64_t spamCount, int64_t incomingHeavy) noexcept {
    if (deflectAgeMs < 0ll) return 0ll;
    const int64_t spamPen = ClampQ16(spamCount, 0ll, 4ll) * 20ll;
    const int64_t heavyTighten = (incomingHeavy != 0ll) ? 12ll : 0ll;
    const int64_t perfWinMs = ClampQ16(125ll - spamPen - heavyTighten, 45ll, 125ll);
    if (deflectAgeMs <= perfWinMs) return 2ll;
    if (deflectAgeMs <= 280ll) return 1ll;
    return 0ll;
}

inline int64_t EvalParryRiposteImpulseQ16(int64_t grade, int64_t bladeMassQ16, int64_t relVelQ16, int64_t isRiposte) noexcept {
    const int64_t mS = ClampQ16(bladeMassQ16, 32768ll, 655360ll);
    const int64_t vS = ClampQ16(relVelQ16, 131072ll, 1572864ll);
    const int64_t pNs = (mS * vS) / 65536ll;
    const int64_t baseJ = 589824ll + (pNs * 54ll) / 64ll;
    const int64_t gradeMult = (grade == 2ll) ? 173670ll : ((grade == 1ll) ? 75366ll : 65536ll);
    const int64_t ripMult = (isRiposte != 0ll) ? 157286ll : 65536ll;
    const int64_t outJ = (((baseJ / 256ll) * gradeMult) / 256ll * ripMult) / 65536ll;
    return ClampQ16(outJ, 393216ll, 19660800ll);
}

inline int64_t EvalWeaponPoiseDamageQ16(int64_t massKgQ16, int64_t tipVelQ16, int64_t isHeavy, int64_t isCounter) noexcept {
    const int64_t mSafe = ClampQ16(massKgQ16, 26214ll, 655360ll);
    const int64_t vSafe = ClampQ16(tipVelQ16, 131072ll, 1441792ll);
    const int64_t pNsQ16 = (mSafe * vSafe) / 65536ll;
    const int64_t basePoiseQ16 = 524288ll + (pNsQ16 * 52ll) / 64ll;
    const int64_t heavyQ16 = (isHeavy != 0ll) ? 95027ll : 65536ll;
    const int64_t cntQ16 = (isCounter != 0ll) ? 81920ll : 65536ll;
    const int64_t scaled = (((basePoiseQ16 / 256ll) * heavyQ16) / 256ll * cntQ16) / 65536ll;
    return ClampQ16(scaled, 393216ll, 5898240ll);
}

inline int64_t ComputeHitstopDurationMs(int64_t poiseBroken, int64_t isParry, int64_t massKgQ16, int64_t isHeavy) noexcept {
    if (isParry != 0ll) return 48ll;
    if (poiseBroken != 0ll) return 46ll;
    const int64_t mBonus = ClampQ16(massKgQ16 / 32768ll, 0ll, 14ll);
    const int64_t baseMs = (isHeavy != 0ll) ? 26ll : 16ll;
    return ClampQ16(baseMs + mBonus, 16ll, 44ll);
}

inline int64_t StepEnemyPostureRecoveryQ16(int64_t postureQ16, int64_t staminaQ16, int64_t regenDelayMs, int64_t activeGuard, int64_t dtMs) noexcept {
    const int64_t pCur = ClampQ16(postureQ16, 0ll, 65536ll);
    if (regenDelayMs > 0ll) return pCur;
    const int64_t sClamped = ClampQ16(staminaQ16, 0ll, 65536ll);
    const int64_t s2Q16 = (sClamped * sClamped) / 65536ll;
    const int64_t stamFactorQ16 = 11796ll + (53740ll * s2Q16) / 65536ll;
    const int64_t guardMultQ16 = (activeGuard != 0ll) ? 121241ll : 65536ll;
    const int64_t baseRec = (14418ll * ClampQ16(dtMs, 0ll, 250ll)) / 1000ll;
    const int64_t effRec = (((baseRec * stamFactorQ16) / 65536ll) * guardMultQ16) / 65536ll;
    return ClampQ16(pCur - effRec, 0ll, 65536ll);
}

inline int64_t SelectEnemyTacticV60(int64_t postureQ16, int64_t staminaQ16, int64_t playerParryStreak, int64_t distU) noexcept {
    if (postureQ16 >= 65536ll) return 4ll;
    if (staminaQ16 < 14418ll && postureQ16 > 42598ll) return 3ll;
    if (postureQ16 > 47185ll && staminaQ16 >= 14418ll) return 2ll;
    if (playerParryStreak >= 2ll && distU <= 280ll) return 1ll;
    return 0ll;
}

inline int64_t EvalReticlePoiseAlphaQ16(int64_t lockedOn, int64_t distU, int64_t poiseFracQ16, int64_t staggerFlashQ16) noexcept {
    if (lockedOn == 0ll || distU > 2800ll) return 0ll;
    const int64_t dSafe = ClampQ16(distU, 60ll, 2800ll);
    const int64_t fadeQ16 = 65536ll - ((dSafe - 60ll) * 19660ll) / 2740ll;
    const int64_t baseA = (49152ll * fadeQ16) / 65536ll;
    const int64_t lowPoiseLift = ((65536ll - ClampQ16(poiseFracQ16, 0ll, 65536ll)) * 6553ll) / 65536ll;
    const int64_t flashLift = (ClampQ16(staggerFlashQ16, 0ll, 65536ll) * 9830ll) / 65536ll;
    return ClampQ16(baseA + lowPoiseLift + flashLift, 22937ll, 58982ll);
}

inline int64_t EvalRilss85MissingAlbedoQ16(int64_t wExactQ16, int64_t wNeighborQ16, int64_t wMean5Q16) noexcept {
    (void)wMean5Q16;
    const int64_t capExact = ClampQ16(wExactQ16, 0ll, 65536ll);
    const int64_t capNeigh = (ClampQ16(wNeighborQ16, 0ll, 65536ll) * 28246ll) / 65536ll;
    return ClampQ16(65536ll - capExact - capNeigh, 0ll, 65536ll);
}

template <typename CheckFn>
inline void RunApexV60CoreRuntimeChecks(CheckFn&& Check) {
    Check(StepDodgeImpulseQ16(0ll, 420ll, 1ll) == 0ll && StepDodgeImpulseQ16(65536ll, 420ll, 1ll) == 0ll,
          "apex60_bld_dodge_c2_zero_boundaries");
    Check(StepDodgeImpulseQ16(32768ll, 420ll, 1ll) > StepDodgeImpulseQ16(32768ll, 420ll, 0ll),
          "apex60_bld_dodge_roll_gt_sidestep");
    Check(EvalParryWindowGrade(95ll, 0ll, 0ll) == 2ll && EvalParryWindowGrade(95ll, 4ll, 0ll) == 1ll,
          "apex60_bld_parry_125ms_and_spam_decay");
    Check(EvalParryRiposteImpulseQ16(2ll, 196608ll, 655360ll, 1ll) > EvalParryRiposteImpulseQ16(2ll, 196608ll, 655360ll, 0ll),
          "apex60_bld_parry_riposte_impulse_hierarchy");
    Check(EvalWeaponPoiseDamageQ16(340787ll, 655360ll, 1ll, 0ll) > EvalWeaponPoiseDamageQ16(58982ll, 655360ll, 0ll, 0ll),
          "apex60_bld_newtonian_poise_warhammer_gt_dagger");
    Check(ComputeHitstopDurationMs(0ll, 1ll, 196608ll, 0ll) == 48ll && ComputeHitstopDurationMs(1ll, 0ll, 340787ll, 1ll) == 46ll,
          "apex60_bld_hitstop_parry_48ms_poisebreak_46ms");
    Check(StepEnemyPostureRecoveryQ16(50000ll, 62000ll, 0ll, 1ll, 100ll) < StepEnemyPostureRecoveryQ16(50000ll, 10000ll, 0ll, 0ll, 100ll),
          "apex60_bld_stamina_modulated_posture_recovery");
    Check(EvalReticlePoiseAlphaQ16(0ll, 220ll, 32768ll, 0ll) == 0ll && EvalReticlePoiseAlphaQ16(1ll, 2950ll, 32768ll, 0ll) == 0ll,
          "apex60_bld_hud_zero_clutter_unlocked_and_2800u_fade");
    Check(EvalRilss85MissingAlbedoQ16(6554ll, 13107ll, 45875ll) > EvalRilss85MissingAlbedoQ16(58982ll, 6554ll, 0ll),
          "apex60_bld_rilss85_missing_albedo_monotonic");
}

} // namespace raw::v60
