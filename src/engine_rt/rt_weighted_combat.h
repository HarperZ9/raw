#pragma once
// rt_weighted_combat.h: Newtonian & Eulerian Material-Weighted Combat Kinematics + 2-Bone Parry/Shield IK.
// Computes weapon mass M from metallurgical density rho (kg/m^3) and archetype volume, rotational inertia
// I = kappa * M * L^2, angular momentum L_ang = I * omega, tip momentum p = M_eff * v_tip, kinetic energy
// K = 0.5 * I * omega^2, center-of-percussion sweet-spot impulse J (N*s), wind-up lag, follow-through, and 2-bone parry IK.
// Original work, MIT.

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>

#include "rt_skeleton_ik.h"

namespace raw::rt {

enum class WeaponMaterialKind : uint8_t {
    Glass      = 0, // 2,850 kg/m^3
    Stalhrim   = 1, // 3,400 kg/m^3
    Dragonbone = 2, // 4,200 kg/m^3
    Steel      = 3, // 7,850 kg/m^3
    Iron       = 4, // 7,870 kg/m^3
    Orcish     = 5, // 8,450 kg/m^3
    Dwarven    = 6, // 8,750 kg/m^3
    Ebony      = 7, // 10,400 kg/m^3
    Daedric    = 8, // 11,600 kg/m^3
};

enum class WeaponClassKind : uint8_t {
    Unarmed     = 0,
    Dagger      = 1,
    Sword1H     = 2,
    WarAxe1H    = 3,
    Mace1H      = 4,
    Greatsword2H= 5,
    Battleaxe2H = 6,
    Warhammer2H = 7,
};

struct WeaponPhysicalSpec {
    WeaponMaterialKind material      = WeaponMaterialKind::Steel;
    WeaponClassKind    weaponClass   = WeaponClassKind::Sword1H;
    float              densityKgM3   = 7850.0f;
    float              massKg        = 1.45f;
    float              lengthM       = 0.92f;
    float              inertiaKgM2   = 0.31f;
    float              copFraction   = 0.67f;
};

struct ActorWeightedCombatState {
    WeaponMaterialKind material       = WeaponMaterialKind::Steel;
    WeaponClassKind    weaponClass    = WeaponClassKind::Sword1H;
    float              prevHandRel[3] = {};
    float              prevOmegaRadS  = 0.0f;
    float              followPosRad   = 0.0f;
    float              followVelRadS  = 0.0f;
    float              demoTimerSec   = 0.0f;
    float              demoDurationSec= 0.0f;
    float              demoPeakOmega  = 0.0f;
    float              parryTimerSec  = 0.0f;
    float              lastPeakLinMom = 0.0f;
    float              lastPeakAngMom = 0.0f;
    float              lastPeakJoules = 0.0f;
    bool               initialized    = false;
};

struct WeightedCombatKinematicsOutput {
    float spineCoilYawRad    = 0.0f;
    float spineDrivePitchRad = 0.0f;
    float hipBraceZ          = 0.0f;
    float rShoulderPitchRad  = 0.0f;
    float rShoulderRollRad   = 0.0f;
    float rForearmPitchRad   = 0.0f;
    float lParryUpperPitch   = 0.0f;
    float lParryForearmPitch = 0.0f;
    float linearMomentumNs   = 0.0f;
    float angularMomentumNms = 0.0f;
    float kineticEnergyJ     = 0.0f;
    float impactImpulseNs    = 0.0f;
    bool  coreBracing        = false;
    bool  strikeReleaseEdge  = false;
};

inline float GetMaterialDensityKgM3(WeaponMaterialKind m) noexcept {
    switch (m) {
    case WeaponMaterialKind::Glass:      return 2850.0f;
    case WeaponMaterialKind::Stalhrim:   return 3400.0f;
    case WeaponMaterialKind::Dragonbone: return 4200.0f;
    case WeaponMaterialKind::Steel:      return 7850.0f;
    case WeaponMaterialKind::Iron:       return 7870.0f;
    case WeaponMaterialKind::Orcish:     return 8450.0f;
    case WeaponMaterialKind::Dwarven:    return 8750.0f;
    case WeaponMaterialKind::Ebony:      return 10400.0f;
    case WeaponMaterialKind::Daedric:    return 11600.0f;
    default:                             return 7850.0f;
    }
}

inline WeaponPhysicalSpec ComputeWeaponPhysicalSpec(WeaponMaterialKind mat, WeaponClassKind cls) noexcept {
    WeaponPhysicalSpec s{};
    s.material = mat; s.weaponClass = cls;
    s.densityKgM3 = GetMaterialDensityKgM3(mat);
    const float rhoRatio = s.densityKgM3 / 7850.0f; // normalized to forged carbon steel
    float baseMass = 1.42f, lenM = 0.92f, kappa = 0.25f, cop = 0.67f, metalFrac = 0.72f;
    switch (cls) {
    case WeaponClassKind::Unarmed:      baseMass = 0.65f; lenM = 0.30f; kappa = 0.20f; cop = 0.55f; metalFrac = 0.15f; break;
    case WeaponClassKind::Dagger:       baseMass = 0.55f; lenM = 0.38f; kappa = 0.17f; cop = 0.58f; metalFrac = 0.70f; break;
    case WeaponClassKind::Sword1H:      baseMass = 1.42f; lenM = 0.92f; kappa = 0.25f; cop = 0.67f; metalFrac = 0.78f; break;
    case WeaponClassKind::WarAxe1H:     baseMass = 1.95f; lenM = 0.78f; kappa = 0.45f; cop = 0.78f; metalFrac = 0.74f; break;
    case WeaponClassKind::Mace1H:       baseMass = 2.35f; lenM = 0.72f; kappa = 0.55f; cop = 0.84f; metalFrac = 0.82f; break;
    case WeaponClassKind::Greatsword2H: baseMass = 3.25f; lenM = 1.42f; kappa = 0.33f; cop = 0.70f; metalFrac = 0.84f; break;
    case WeaponClassKind::Battleaxe2H:  baseMass = 4.35f; lenM = 1.32f; kappa = 0.48f; cop = 0.80f; metalFrac = 0.78f; break;
    case WeaponClassKind::Warhammer2H:  baseMass = 5.60f; lenM = 1.38f; kappa = 0.62f; cop = 0.88f; metalFrac = 0.86f; break;
    }
    // Haft/hilt wood/leather fraction + metallic head/blade fraction scaled by exact alloy density:
    s.massKg      = baseMass * ((1.0f - metalFrac) + metalFrac * rhoRatio);
    s.lengthM     = lenM;
    s.inertiaKgM2 = std::max(0.008f, kappa * s.massKg * lenM * lenM);
    s.copFraction = cop;
    return s;
}

inline void ParseWeaponNameForPhysics(const char* name, WeaponMaterialKind& ioMat, WeaponClassKind& ioCls) noexcept {
    if (!name || !*name) return;
    auto has = [&](const char* sub) {
        const size_t n = std::strlen(sub);
        for (const char* p = name; *p; ++p) {
            size_t i = 0;
            while (i < n && p[i] && ((p[i] >= 'A' && p[i] <= 'Z' ? p[i] + 32 : p[i]) == sub[i])) ++i;
            if (i == n) return true;
        }
        return false;
    };
    if      (has("daedric"))                      ioMat = WeaponMaterialKind::Daedric;
    else if (has("ebony") || has("nightingale"))  ioMat = WeaponMaterialKind::Ebony;
    else if (has("dwarven") || has("dwemer"))     ioMat = WeaponMaterialKind::Dwarven;
    else if (has("orcish"))                       ioMat = WeaponMaterialKind::Orcish;
    else if (has("dragon") || has("chitin"))      ioMat = WeaponMaterialKind::Dragonbone;
    else if (has("stalhrim"))                     ioMat = WeaponMaterialKind::Stalhrim;
    else if (has("glass") || has("elven"))        ioMat = WeaponMaterialKind::Glass;
    else if (has("iron") || has("draugr"))        ioMat = WeaponMaterialKind::Iron;
    else if (has("steel") || has("nord") || has("silver") || has("dawnguard")) ioMat = WeaponMaterialKind::Steel;

    if      (has("warhammer"))                    ioCls = WeaponClassKind::Warhammer2H;
    else if (has("battleaxe") || has("halberd"))  ioCls = WeaponClassKind::Battleaxe2H;
    else if (has("greatsword") || has("claymore"))ioCls = WeaponClassKind::Greatsword2H;
    else if (has("mace"))                         ioCls = WeaponClassKind::Mace1H;
    else if (has("axe"))                          ioCls = WeaponClassKind::WarAxe1H;
    else if (has("dagger"))                       ioCls = WeaponClassKind::Dagger;
    else if (has("sword") || has("katana") || has("scimitar")) ioCls = WeaponClassKind::Sword1H;
}

inline WeightedCombatKinematicsOutput StepWeightedCombatKinematics(
    ActorWeightedCombatState& st, const float shoulderRWorld[3], const float handRWorld[3],
    bool blockingNow, float hitRatio01, float dtSec) noexcept
{
    WeightedCombatKinematicsOutput out{};
    const float dt = std::clamp(std::isfinite(dtSec) ? dtSec : (1.0f / 60.0f), 1.0e-4f, 0.05f);
    const WeaponPhysicalSpec spec = ComputeWeaponPhysicalSpec(st.material, st.weaponClass);
    const float rel[3] = {
        (handRWorld[0] - shoulderRWorld[0]) / 70.0f,
        (handRWorld[1] - shoulderRWorld[1]) / 70.0f,
        (handRWorld[2] - shoulderRWorld[2]) / 70.0f
    };
    if (!st.initialized) { std::memcpy(st.prevHandRel, rel, 12); st.initialized = true; }
    const float vHand[3] = {(rel[0] - st.prevHandRel[0]) / dt, (rel[1] - st.prevHandRel[1]) / dt, (rel[2] - st.prevHandRel[2]) / dt};
    std::memcpy(st.prevHandRel, rel, 12);
    const float handSpeedMs = std::clamp(std::sqrt(vHand[0]*vHand[0] + vHand[1]*vHand[1] + vHand[2]*vHand[2]), 0.0f, 18.0f);

    // Live swing angular velocity + optional triggered weighted-swing trajectory (wind-up -> whip -> follow-through)
    float omega = handSpeedMs / 0.62f;
    float phaseDrivePitch = 0.0f, phaseCoilYaw = 0.0f;
    if (st.demoTimerSec < st.demoDurationSec && st.demoDurationSec > 0.05f) {
        const float prevU = st.demoTimerSec / st.demoDurationSec;
        st.demoTimerSec = std::min(st.demoTimerSec + dt, st.demoDurationSec);
        const float u = st.demoTimerSec / st.demoDurationSec;
        // Torque-limited velocity profile: heavier inertia I lengthens wind-up & deepens follow-through!
        const float windEnd = std::clamp(0.26f + 0.04f * spec.inertiaKgM2, 0.24f, 0.44f);
        const float strikeU = windEnd + 0.24f;
        if (u < windEnd) {
            const float w = std::sin((u / windEnd) * 1.5707963f);
            phaseCoilYaw    = -0.34f * w * std::clamp(0.6f + 0.15f * spec.massKg, 0.6f, 1.35f);
            phaseDrivePitch = -0.52f * w;
            omega = std::max(omega, st.demoPeakOmega * 0.28f * w);
        } else if (u < strikeU) {
            const float s = (u - windEnd) / 0.24f;
            const float bell = std::sin(s * 3.14159265f);
            omega = std::max(omega, st.demoPeakOmega * bell);
            phaseCoilYaw    = (-0.34f + 0.66f * s);
            phaseDrivePitch = (-0.52f + 1.18f * s);
            if (prevU < (windEnd + 0.12f) && u >= (windEnd + 0.12f)) out.strikeReleaseEdge = true;
        } else {
            const float f = (u - strikeU) / std::max(1.0f - strikeU, 0.1f);
            const float decay = std::exp(-3.2f * f / std::clamp(0.55f + 0.18f * spec.inertiaKgM2, 0.55f, 1.85f));
            phaseCoilYaw    = 0.32f * decay;
            phaseDrivePitch = 0.66f * decay;
            omega = std::max(omega, st.demoPeakOmega * 0.35f * decay);
        }
    }

    const float alpha = std::clamp((omega - st.prevOmegaRadS) / dt, -140.0f, 140.0f);
    st.prevOmegaRadS = omega;

    // Exact Newtonian / Eulerian rotational dynamics:
    const float vTipMs = omega * (spec.lengthM + 0.55f);
    const float mEff   = spec.inertiaKgM2 / std::max(spec.lengthM * spec.lengthM * spec.copFraction * spec.copFraction, 0.04f);
    out.angularMomentumNms = spec.inertiaKgM2 * omega;
    out.linearMomentumNs   = mEff * vTipMs;
    out.kineticEnergyJ     = 0.5f * spec.inertiaKgM2 * omega * omega;
    const float copErr     = (hitRatio01 - spec.copFraction) / 0.28f;
    const float sweetMult  = 0.72f + 0.43f * std::exp(-copErr * copErr);
    out.impactImpulseNs    = 1.32f * out.linearMomentumNs * sweetMult;
    out.coreBracing        = (omega > 2.2f);

    st.lastPeakLinMom = std::max(st.lastPeakLinMom * 0.992f, out.linearMomentumNs);
    st.lastPeakAngMom = std::max(st.lastPeakAngMom * 0.992f, out.angularMomentumNms);
    st.lastPeakJoules = std::max(st.lastPeakJoules * 0.992f, out.kineticEnergyJ);

    // Inertial wrist/shoulder lag (-I*alpha/k_grip) + momentum follow-through spring:
    const float inertialLag = std::clamp(-spec.inertiaKgM2 * alpha * 0.0042f, -0.34f, 0.34f);
    const float kFollow = 115.0f / std::clamp(0.65f + 0.22f * spec.inertiaKgM2, 0.65f, 2.4f);
    const float dFollow = 14.5f;
    st.followVelRadS += (inertialLag * 42.0f - kFollow * st.followPosRad - dFollow * st.followVelRadS) * dt;
    st.followPosRad   = std::clamp(st.followPosRad + st.followVelRadS * dt, -0.46f, 0.46f);

    out.spineCoilYawRad    = std::clamp(phaseCoilYaw + st.followPosRad * 0.32f, -0.45f, 0.45f);
    out.spineDrivePitchRad = std::clamp(phaseDrivePitch * 0.28f + st.followPosRad * 0.24f, -0.30f, 0.32f);
    out.hipBraceZ          = out.coreBracing ? std::clamp(-0.55f * spec.massKg, -4.2f, -0.4f) : 0.0f;
    out.rShoulderPitchRad  = std::clamp(phaseDrivePitch + st.followPosRad * 0.65f, -0.75f, 0.85f);
    out.rShoulderRollRad   = std::clamp(phaseCoilYaw * 0.35f, -0.28f, 0.28f);
    out.rForearmPitchRad   = std::clamp(std::fabs(phaseDrivePitch) * 0.42f + st.followPosRad * 0.45f, -0.42f, 0.65f);

    // Exact Analytical 2-Bone Weapon-Parry & Shield-Deflection Contact IK:
    st.parryTimerSec = blockingNow ? std::min(st.parryTimerSec + dt * 6.0f, 1.0f) : std::max(st.parryTimerSec - dt * 5.0f, 0.0f);
    if (st.parryTimerSec > 1.0e-3f) {
        const TwoBoneIkResult restArm  = SolveTwoBoneIK({0, 0, 0}, {4.0f, 18.0f, -24.0f}, {0, -1, 0}, 22.8f, 16.0f);
        const TwoBoneIkResult guardArm = SolveTwoBoneIK({0, 0, 0}, {-6.0f, 26.0f, -4.0f}, {0, -1, 0}, 22.8f, 16.0f);
        if (restArm.solved && guardArm.solved) {
            out.lParryUpperPitch   = std::clamp((guardArm.upperBendRad - restArm.upperBendRad) * st.parryTimerSec, -0.65f, 0.75f);
            out.lParryForearmPitch = std::clamp((guardArm.midBendRad   - restArm.midBendRad)   * st.parryTimerSec, -0.65f, 0.95f);
        }
    }
    return out;
}

template <typename CheckFn>
inline void RunWeightedCombatTests(CheckFn&& check) {
    const auto glassDag = ComputeWeaponPhysicalSpec(WeaponMaterialKind::Glass, WeaponClassKind::Dagger);
    const auto steelSwd = ComputeWeaponPhysicalSpec(WeaponMaterialKind::Steel, WeaponClassKind::Sword1H);
    const auto daedHam  = ComputeWeaponPhysicalSpec(WeaponMaterialKind::Daedric, WeaponClassKind::Warhammer2H);
    check(glassDag.massKg < steelSwd.massKg && daedHam.massKg > 6.5f && daedHam.inertiaKgM2 > steelSwd.inertiaKgM2 * 10.0f,
          "apex28_metallurgical_density_and_moment_of_inertia_scaling");

    WeaponMaterialKind pm = WeaponMaterialKind::Iron; WeaponClassKind pc = WeaponClassKind::Dagger;
    ParseWeaponNameForPhysics("DaedricWarhammer:0", pm, pc);
    check(pm == WeaponMaterialKind::Daedric && pc == WeaponClassKind::Warhammer2H, "apex28_weapon_node_material_parser");

    ActorWeightedCombatState stD{}, stH{};
    stD.material = WeaponMaterialKind::Glass;   stD.weaponClass = WeaponClassKind::Dagger;
    stD.demoDurationSec = 0.55f; stD.demoPeakOmega = 16.5f;
    stH.material = WeaponMaterialKind::Daedric; stH.weaponClass = WeaponClassKind::Warhammer2H;
    stH.demoDurationSec = 0.95f; stH.demoPeakOmega = 9.2f;
    const float sh[3] = {0, 0, 105.0f}, hd[3] = {12.0f, 24.0f, 92.0f};
    float peakImpD = 0.0f, peakImpH = 0.0f;
    WeightedCombatKinematicsOutput parryOut{};
    for (int i = 0; i < 45; ++i) {
        const auto oD = StepWeightedCombatKinematics(stD, sh, hd, false, glassDag.copFraction, 1.0f / 60.0f);
        const auto oH = StepWeightedCombatKinematics(stH, sh, hd, true,  daedHam.copFraction,  1.0f / 60.0f);
        peakImpD = std::max(peakImpD, oD.impactImpulseNs);
        peakImpH = std::max(peakImpH, oH.impactImpulseNs);
        parryOut = oH;
    }
    check(peakImpH > peakImpD * 4.5f && stH.lastPeakJoules > stD.lastPeakJoules * 3.0f &&
          std::fabs(parryOut.lParryForearmPitch) > 0.05f,
          "apex28_weighted_swing_momentum_impulse_and_2bone_parry_ik");
}

} // namespace raw::rt
