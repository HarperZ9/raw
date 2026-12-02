#pragma once
// rt_fbt_topological_fk.h: World-Space Anatomical Rodrigues Solver, Dodge-Roll, Timed Precision Parry
// High-Guard Deflection & Step-In Riposte Counter-Cleave Kinematics (v5.2).
// Preserves 100% clean Havok animations without artificial crouched guard offsets, applies C2 dodge,
// parry deflection, and riposte cleave in world coordinates. Original work, MIT. Zero em/en dashes.

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <unordered_map>

#include "rt_biomech_physics.h"
#include "rt_fbt_hit_impulse.h"
#include "rt_skeleton_ik.h"
#include "rt_softbody.h"
#include "rt_weighted_combat.h"

namespace raw::rt {

struct FbtPoseCache {
    int32_t  numBones = 0;
    float    havokR[128][9]   = {};
    float    havokT[128][3]   = {};
    float    havokS[128]      = {};
    float    prevRelThighL[9] = {};
    float    prevRelArmR[9]   = {};
    bool     hasPrevRel       = false;
    ActorAnatomicalFieldState bio{};
    ActorWeightedCombatState  wcombat{};
};

struct FbtPhysicsDirector {
    float              demoSpeedU        = 0.0f;
    float              demoLocoRemSec    = 0.0f;
    uint32_t           attackWaveEpoch   = 0u;
    WeaponMaterialKind attackMat         = WeaponMaterialKind::Daedric;
    WeaponClassKind    attackCls         = WeaponClassKind::Warhammer2H;
    float              attackOmega       = 11.5f;
    float              attackDurSec      = 0.85f;
    float              lastFroude        = 0.0f;
    float              lastBreastDispU   = 0.0f;
    float              lastCloakForceN   = 0.0f;
    float              lastPeakLinMomNs  = 0.0f;
    float              lastPeakAngMomNms = 0.0f;
    float              lastPeakEnergyJ   = 0.0f;
    uint32_t           lastRescueCount   = 0u;
    std::unordered_map<uintptr_t, FbtPoseCache> caches;
    std::unordered_map<uintptr_t, uint32_t>     actorAtkEpoch;

    static FbtPhysicsDirector& Instance() noexcept { static FbtPhysicsDirector d; return d; }
};

struct DodgeKinematicsOverlay {
    bool  active          = false;
    bool  isRoll          = false;
    float phase01         = 0.0f;
    float fwdDot          = 0.0f;
    float rightDot        = 0.0f;
    float parryDeflect01  = 0.0f; // v5.2: angled cross-body blade deflection envelope [0..1]
    float riposteCleave01 = 0.0f; // v5.2: hip-driven step-in riposte counter cleave [0..1]
};

inline void Mat3Mul(const float A[9], const float B[9], float out[9]) noexcept {
    for (int r = 0; r < 3; ++r)
        for (int c = 0; c < 3; ++c)
            out[r*3+c] = A[r*3+0]*B[0*3+c] + A[r*3+1]*B[1*3+c] + A[r*3+2]*B[2*3+c];
}

inline void Mat3TransposeMul(const float A[9], const float B[9], float out[9]) noexcept {
    for (int r = 0; r < 3; ++r)
        for (int c = 0; c < 3; ++c)
            out[r*3+c] = A[0*3+r]*B[0*3+c] + A[1*3+r]*B[1*3+c] + A[2*3+r]*B[2*3+c];
}

inline bool IsValidOrthonormalMat3(const float m[9]) noexcept {
    float n0 = m[0]*m[0] + m[3]*m[3] + m[6]*m[6];
    float n1 = m[1]*m[1] + m[4]*m[4] + m[7]*m[7];
    float n2 = m[2]*m[2] + m[5]*m[5] + m[8]*m[8];
    return std::isfinite(n0) && std::isfinite(n1) && std::isfinite(n2) &&
           n0 > 0.75f && n0 < 1.25f && n1 > 0.75f && n1 < 1.25f && n2 > 0.75f && n2 < 1.25f;
}

inline void ApplyWorldAxisRodriguesToLocal(const float pR[9], const float axisW[3], float angleRad, float ioLocR[9]) noexcept {
    if (!std::isfinite(angleRad) || std::fabs(angleRad) < 1.0e-5f) return;
    const float len = std::sqrt(axisW[0]*axisW[0] + axisW[1]*axisW[1] + axisW[2]*axisW[2]);
    if (len < 1.0e-5f) return;
    const float ux = axisW[0] / len, uy = axisW[1] / len, uz = axisW[2] / len;
    const float c = std::cos(angleRad), s = std::sin(angleRad), omc = 1.0f - c;
    const float rw[9] = {
        c + ux*ux*omc,      ux*uy*omc - uz*s,  ux*uz*omc + uy*s,
        uy*ux*omc + uz*s,   c + uy*uy*omc,     uy*uz*omc - ux*s,
        uz*ux*omc - uy*s,   uz*uy*omc + ux*s,  c + uz*uz*omc
    };
    float t1[9]{}, mPar[9]{}, outR[9]{};
    Mat3TransposeMul(pR, rw, t1);
    Mat3Mul(t1, pR, mPar);
    Mat3Mul(mPar, ioLocR, outR);
    std::memcpy(ioLocR, outR, 36);
}

inline void ApplyWorldDeltaToLocalTrans(const float pR[9], float pS, const float deltaW[3], float ioLocT[3]) noexcept {
    const float invS = 1.0f / std::max(pS, 1.0e-4f);
    for (int c = 0; c < 3; ++c)
        ioLocT[c] += (pR[0*3+c]*deltaW[0] + pR[1*3+c]*deltaW[1] + pR[2*3+c]*deltaW[2]) * invS;
}

inline void ComputeHavokParentRelatives(
    const FbtPoseCache& pc, int32_t numBones, const int16_t parents[128],
    const float rootR[9], const float rootT[3], float rootS,
    float relR[128][9], float relT[128][3], float relS[128]) noexcept
{
    for (int32_t i = 0; i < numBones; ++i) {
        const int16_t p = parents[i];
        const float* pR = (p >= 0 && p < i) ? pc.havokR[p] : rootR;
        const float* pT = (p >= 0 && p < i) ? pc.havokT[p] : rootT;
        const float  pS = (p >= 0 && p < i) ? pc.havokS[p] : rootS;
        Mat3TransposeMul(pR, pc.havokR[i], relR[i]);
        const float d[3] = {pc.havokT[i][0] - pT[0], pc.havokT[i][1] - pT[1], pc.havokT[i][2] - pT[2]};
        const float invS = 1.0f / std::max(pS, 1.0e-4f);
        for (int c = 0; c < 3; ++c) relT[i][c] = (pR[0*3+c]*d[0] + pR[1*3+c]*d[1] + pR[2*3+c]*d[2]) * invS;
        relS[i] = pc.havokS[i] * invS;
    }
}

inline void ApplyHumanoidBonePhysicsDelta(
    HumanoidBoneRole role, const float pR[9], float pS, const float fwdXY[2],
    const ActorIkPoseDelta& ikD, const FbtHitImpulsePose& hp,
    const BiomechGaitAndTissueOutput& bio, const WeightedCombatKinematicsOutput& wc,
    const DodgeKinematicsOverlay& dg, float locR[9], float locT[3]) noexcept
{
    const float rightW[3] = {fwdXY[1], -fwdXY[0], 0.0f};
    const float fwdW[3]   = {fwdXY[0],  fwdXY[1], 0.0f};
    const float upW[3]    = {0.0f, 0.0f, 1.0f};
    const float dgBell    = dg.active ? std::sin(3.14159265f * std::clamp(dg.phase01, 0.0f, 1.0f)) : 0.0f;
    const float dgCrouchZ = dg.active ? ((dg.isRoll ? -14.0f : -5.5f) * dgBell) : 0.0f;
    const float dgPitch   = dg.active ? ((dg.isRoll ? 0.58f : 0.24f) * dg.fwdDot * dgBell) : 0.0f;
    const float dgBank    = dg.active ? ((dg.isRoll ? 0.42f : 0.26f) * dg.rightDot * dgBell) : 0.0f;
    const float dgTuck    = (dg.active && dg.isRoll) ? (0.65f * dgBell) : (dg.active ? 0.22f * dgBell : 0.0f);
    const float parEnv    = std::clamp(dg.parryDeflect01, 0.0f, 1.0f);
    const float ripEnv    = std::clamp(dg.riposteCleave01, 0.0f, 1.0f);

    switch (role) {
    case HumanoidBoneRole::Pelvis: {
        const float dz = std::clamp(ikD.pelvisDeltaZ * 0.5f + hp.pelvisRecoilZ + bio.hipBounceZ * 0.45f + wc.hipBraceZ + dgCrouchZ - parEnv * 2.2f - ripEnv * 3.4f, -16.0f, 3.0f);
        const float dW[3] = {fwdW[0] * ripEnv * 6.5f, fwdW[1] * ripEnv * 6.5f, dz};
        ApplyWorldDeltaToLocalTrans(pR, pS, dW, locT);
        ApplyWorldAxisRodriguesToLocal(pR, rightW, -(bio.accelLeanPitch * 0.25f + dgPitch * 0.55f + ripEnv * 0.18f), locR);
        ApplyWorldAxisRodriguesToLocal(pR, fwdW, bio.hipObliquityRoll * 0.5f + dgBank * 0.55f, locR);
        ApplyWorldAxisRodriguesToLocal(pR, upW, bio.hipCounterYaw * 0.5f - parEnv * 0.22f + ripEnv * 0.34f, locR);
        break;
    }
    case HumanoidBoneRole::Spine0:
        ApplyWorldAxisRodriguesToLocal(pR, rightW, -(ikD.spinePitchRad[0] * 0.6f + hp.spinePitch[0] + bio.accelLeanPitch * 0.25f + wc.spineDrivePitchRad * 0.25f + dgPitch * 0.45f + ripEnv * 0.16f), locR);
        ApplyWorldAxisRodriguesToLocal(pR, fwdW, ikD.spineBankRollRad * 0.30f + hp.spineRoll[0] + dgBank * 0.40f, locR);
        ApplyWorldAxisRodriguesToLocal(pR, upW, ikD.spineYawRad[0] * 0.6f + hp.spineYaw[0] + wc.spineCoilYawRad * 0.28f - parEnv * 0.18f + ripEnv * 0.28f, locR);
        break;
    case HumanoidBoneRole::Spine1:
        ApplyWorldAxisRodriguesToLocal(pR, rightW, -(ikD.spinePitchRad[1] * 0.6f + hp.spinePitch[1] + wc.spineDrivePitchRad * 0.25f + dgPitch * 0.35f + ripEnv * 0.14f), locR);
        ApplyWorldAxisRodriguesToLocal(pR, fwdW, ikD.spineBankRollRad * 0.25f + hp.spineRoll[1] + dgBank * 0.25f, locR);
        ApplyWorldAxisRodriguesToLocal(pR, upW, ikD.spineYawRad[1] * 0.6f + hp.spineYaw[1] + wc.spineCoilYawRad * 0.28f - parEnv * 0.16f + ripEnv * 0.26f, locR);
        break;
    case HumanoidBoneRole::Spine2:
        ApplyWorldAxisRodriguesToLocal(pR, rightW, -(ikD.spinePitchRad[2] * 0.5f + hp.spinePitch[2] + bio.chestCoupledP * 0.5f + wc.spineDrivePitchRad * 0.20f), locR);
        ApplyWorldAxisRodriguesToLocal(pR, fwdW, hp.spineRoll[2] + bio.chestCoupledR * 0.5f, locR);
        ApplyWorldAxisRodriguesToLocal(pR, upW, ikD.spineYawRad[2] * 0.5f + hp.spineYaw[2] + wc.spineCoilYawRad * 0.24f, locR);
        break;
    case HumanoidBoneRole::Head:
        ApplyWorldAxisRodriguesToLocal(pR, rightW, -(ikD.spinePitchRad[3] * 0.5f + hp.spinePitch[3] - dgPitch * 0.35f), locR);
        ApplyWorldAxisRodriguesToLocal(pR, upW, ikD.spineYawRad[3] * 0.5f + hp.spineYaw[3] + parEnv * 0.14f, locR);
        break;
    case HumanoidBoneRole::LeftThigh:
        ApplyWorldAxisRodriguesToLocal(pR, rightW, std::clamp(ikD.leftThighPitchRad + bio.thighPitchL + dgTuck + ripEnv * 0.28f, -0.45f, 0.78f), locR);
        break;
    case HumanoidBoneRole::LeftCalf:
        ApplyWorldAxisRodriguesToLocal(pR, rightW, std::clamp(ikD.leftCalfPitchRad + bio.calfPitchL - dgTuck * 1.25f - ripEnv * 0.32f, -1.30f, 0.0f), locR);
        break;
    case HumanoidBoneRole::LeftFoot:
        ApplyWorldAxisRodriguesToLocal(pR, rightW, std::clamp(ikD.leftAnklePitchRad + bio.anklePitchL, -0.35f, 0.35f), locR);
        ApplyWorldAxisRodriguesToLocal(pR, fwdW, std::clamp(ikD.leftAnkleRollRad, -0.22f, 0.22f), locR);
        break;
    case HumanoidBoneRole::RightThigh:
        ApplyWorldAxisRodriguesToLocal(pR, rightW, std::clamp(ikD.rightThighPitchRad + bio.thighPitchR + dgTuck * 0.9f - ripEnv * 0.18f, -0.45f, 0.78f), locR);
        break;
    case HumanoidBoneRole::RightCalf:
        ApplyWorldAxisRodriguesToLocal(pR, rightW, std::clamp(ikD.rightCalfPitchRad + bio.calfPitchR - dgTuck * 1.15f - parEnv * 0.14f, -1.30f, 0.0f), locR);
        break;
    case HumanoidBoneRole::RightFoot:
        ApplyWorldAxisRodriguesToLocal(pR, rightW, std::clamp(ikD.rightAnklePitchRad + bio.anklePitchR, -0.35f, 0.35f), locR);
        ApplyWorldAxisRodriguesToLocal(pR, fwdW, std::clamp(ikD.rightAnkleRollRad, -0.22f, 0.22f), locR);
        break;
    case HumanoidBoneRole::LeftUpperArm:
        ApplyWorldAxisRodriguesToLocal(pR, rightW, std::clamp(bio.armSwingPitchL + wc.lParryUpperPitch * 0.45f + dgTuck * 0.45f + parEnv * 0.62f, -0.35f, 0.98f), locR);
        ApplyWorldAxisRodriguesToLocal(pR, fwdW, -bio.armRelaxRollL + parEnv * 0.28f, locR);
        break;
    case HumanoidBoneRole::LeftForearm:
        ApplyWorldAxisRodriguesToLocal(pR, rightW, std::clamp(bio.forearmPitchL + wc.lParryForearmPitch * 0.45f + dgTuck * 0.55f + parEnv * 0.68f, 0.0f, 1.30f), locR);
        break;
    case HumanoidBoneRole::RightUpperArm:
        ApplyWorldAxisRodriguesToLocal(pR, rightW, std::clamp(bio.armSwingPitchR + wc.rShoulderPitchRad * 0.50f + dgTuck * 0.45f + parEnv * 0.74f + ripEnv * 0.86f, -0.35f, 1.15f), locR);
        ApplyWorldAxisRodriguesToLocal(pR, fwdW, -bio.armRelaxRollR + wc.rShoulderRollRad * 0.30f - parEnv * 0.44f + ripEnv * 0.32f, locR);
        break;
    case HumanoidBoneRole::RightForearm:
        ApplyWorldAxisRodriguesToLocal(pR, rightW, std::clamp(bio.forearmPitchR + wc.rForearmPitchRad * 0.50f + dgTuck * 0.55f + parEnv * 0.82f + ripEnv * 0.35f, 0.0f, 1.32f), locR);
        break;
    default: break;
    }
}

} // namespace raw::rt
