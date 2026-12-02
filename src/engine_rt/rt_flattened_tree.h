#pragma once
// rt_flattened_tree.h: Zero-Drift Direct entry.local (+0x00) & World-Space Topological BSFlattenedBoneTree Solver (v5.1).
// Original work, MIT. Zero UTF-8 em/en dashes.

#include "rt_flattened_tree_helpers.h"

namespace raw::rt {

template <typename ReadFn, typename WriteFn, typename ReadStrFn, typename IkMapT, typename BaseMapT, typename SoftMapT>
inline void StepFlattenedBoneTree(
    const uint8_t* modBase, uint8_t* treeNode, uintptr_t actorKey, float dtSec, float timeSec,
    uint32_t frameNo, ReadFn&& sehRead, WriteFn&& sehWrite, ReadStrFn&& sehStr,
    IkMapT& actorIkMap, BaseMapT& /*unusedLegacyBase*/, SoftMapT& softMap,
    uint32_t& outIk, uint32_t& outXpbd, uint32_t& outUpd)
{
    int32_t numBones = 0; uint8_t* entries = nullptr;
    if (!sehRead(treeNode + fbt17104::kOffNumTransforms, &numBones, 4) ||
        !sehRead(treeNode + fbt17104::kOffTransformsPtr, &entries, 8) ||
        numBones <= 0 || numBones > 128 || !entries) return;

    float rootT[3]{}, rootR[9]{}, rootS = 1.0f;
    if (!sehRead(treeNode + ce17104::kOffNiWorldTranslate, rootT, 12) ||
        !sehRead(treeNode + ce17104::kOffNiWorldRotate, rootR, 36) ||
        !sehRead(treeNode + ce17104::kOffNiWorldScale, &rootS, 4)) return;
    if (!std::isfinite(rootS) || rootS < 0.05f) rootS = 1.0f;
    float fwdXY[2] = {rootR[1], rootR[4]};
    const float fl = std::sqrt(fwdXY[0]*fwdXY[0] + fwdXY[1]*fwdXY[1]);
    if (fl > 1.0e-4f) { fwdXY[0] /= fl; fwdXY[1] /= fl; } else { fwdXY[0] = 0.0f; fwdXY[1] = 1.0f; }

    const uintptr_t effKey = actorKey ? actorKey : reinterpret_cast<uintptr_t>(treeNode);
    auto& dir = FbtPhysicsDirector::Instance();
    FbtPoseCache& pc = dir.caches[effKey];
    pc.numBones = numBones;

    float relR[128][9]{}, relT[128][3]{}, relS[128]{};
    int16_t parents[128]{}; HumanoidBoneRole roles[128]{}; TissueKind softKinds[128]{}; bool isSoft[128]{};
    int32_t pelvIdx = -1, chestIdx = -1, headIdx = -1, thL = -1, clL = -1, ftL = -1, thR = -1, clR = -1, ftR = -1;
    int32_t clvL = -1, uaL = -1, handL = -1, clvR = -1, uaR = -1, handR = -1, weapIdx = -1;
    bool allLocalsValid = true;

    for (int32_t i = 0; i < numBones; ++i) {
        uint8_t* ent = entries + size_t(i) * fbt17104::kEntryStride;
        sehRead(ent + fbt17104::kOffParentIdx, &parents[i], 2);
        // Read clean unmutated Havok entry.local (+0x00, +0x24, +0x30) first!
        float lR[9]{}, lT[3]{}, lS = 1.0f;
        const bool okLR = sehRead(ent + fbt17104::kOffLocalRot, lR, 36) && IsValidOrthonormalMat3(lR);
        const bool okLT = sehRead(ent + fbt17104::kOffLocalTrans, lT, 12) && std::isfinite(lT[0]) && std::isfinite(lT[1]) && std::isfinite(lT[2]);
        if (!sehRead(ent + fbt17104::kOffLocalScale, &lS, 4) || !std::isfinite(lS) || lS < 0.05f || lS > 20.0f) lS = 1.0f;
        if (okLR && okLT) {
            std::memcpy(relR[i], lR, 36);
            std::memcpy(relT[i], lT, 12);
            relS[i] = lS;
        } else {
            allLocalsValid = false;
            sehRead(ent + fbt17104::kOffWorldRot, pc.havokR[i], 36);
            sehRead(ent + fbt17104::kOffWorldTrans, pc.havokT[i], 12);
            if (!sehRead(ent + fbt17104::kOffWorldScale, &pc.havokS[i], 4) || !std::isfinite(pc.havokS[i]) || pc.havokS[i] < 0.05f) pc.havokS[i] = 1.0f;
        }
        const char* np = nullptr; char nbuf[96]{};
        if (!sehRead(ent + fbt17104::kOffBoneName, &np, 8) || !sehStr(np, nbuf, sizeof(nbuf))) continue;
        roles[i] = ClassifyHumanoidBone(nbuf); isSoft[i] = ClassifyFbtSoftBone(nbuf, &softKinds[i]);
        if      (roles[i] == HumanoidBoneRole::Pelvis)        pelvIdx = i;
        else if (roles[i] == HumanoidBoneRole::Spine2)        chestIdx = i;
        else if (roles[i] == HumanoidBoneRole::Head)          headIdx = i;
        else if (roles[i] == HumanoidBoneRole::LeftThigh)     thL = i;
        else if (roles[i] == HumanoidBoneRole::LeftCalf)      clL = i;
        else if (roles[i] == HumanoidBoneRole::LeftFoot)      ftL = i;
        else if (roles[i] == HumanoidBoneRole::RightThigh)    thR = i;
        else if (roles[i] == HumanoidBoneRole::RightCalf)     clR = i;
        else if (roles[i] == HumanoidBoneRole::RightFoot)     ftR = i;
        else if (roles[i] == HumanoidBoneRole::LeftUpperArm)  uaL = i;
        else if (roles[i] == HumanoidBoneRole::RightUpperArm) uaR = i;
        else if (std::strcmp(nbuf, "NPC L Clavicle [LClv]") == 0) clvL = i;
        else if (std::strcmp(nbuf, "NPC R Clavicle [RClv]") == 0) clvR = i;
        else if (std::strcmp(nbuf, "NPC L Hand [LHnd]") == 0)     handL = i;
        else if (std::strcmp(nbuf, "NPC R Hand [RHnd]") == 0)     handR = i;
        else if (std::strcmp(nbuf, "WEAPON") == 0)                weapIdx = i;
    }

    if (allLocalsValid) {
        // Reconstruct exact, drift-free Havok world pose directly from unmutated entry.local!
        for (int32_t i = 0; i < numBones; ++i) {
            const int16_t p = parents[i];
            const float* pR = (p >= 0 && p < i) ? pc.havokR[p] : rootR;
            const float* pT = (p >= 0 && p < i) ? pc.havokT[p] : rootT;
            const float  pS = (p >= 0 && p < i) ? pc.havokS[p] : rootS;
            Mat3Mul(pR, relR[i], pc.havokR[i]);
            for (int r = 0; r < 3; ++r)
                pc.havokT[i][r] = pT[r] + (pR[r*3+0]*relT[i][0] + pR[r*3+1]*relT[i][1] + pR[r*3+2]*relT[i][2]) * pS;
            pc.havokS[i] = pS * relS[i];
        }
    } else {
        ComputeHavokParentRelatives(pc, numBones, parents, rootR, rootT, rootS, relR, relT, relS);
    }

    float limbDelta = 0.0f;
    if (pc.hasPrevRel && thL >= 0 && uaR >= 0) {
        for (int k = 0; k < 9; ++k) limbDelta += std::fabs(relR[thL][k] - pc.prevRelThighL[k]) + std::fabs(relR[uaR][k] - pc.prevRelArmR[k]);
    }
    if (thL >= 0) std::memcpy(pc.prevRelThighL, relR[thL], 36);
    if (uaR >= 0) std::memcpy(pc.prevRelArmR,   relR[uaR], 36);
    pc.hasPrevRel = true;

    const bool rawTPose = (handL >= 0 && handR >= 0 && uaL >= 0 && uaR >= 0 && limbDelta < 0.003f &&
                           std::fabs(pc.havokT[handL][2] - pc.havokT[uaL][2]) < 8.5f &&
                           std::hypot(pc.havokT[handL][0] - pc.havokT[handR][0], pc.havokT[handL][1] - pc.havokT[handR][1]) > 78.0f);

#ifndef RAW_SIM_PURE_TEST
    const float animScale = (raw::v60::GlobalV60Director().hitstopRemSec.load(std::memory_order_relaxed) > 0.001f) ? 0.02f : 1.0f;
#else
    const float animScale = 1.0f;
#endif
    const float dtAnim = std::clamp(dtSec * animScale, 1.0e-4f, 0.05f);

    if (weapIdx >= 0 && (frameNo % 30u) == 1u)
        ProbeWeaponNodeMaterial(entries + size_t(weapIdx) * fbt17104::kEntryStride, sehRead, sehStr, pc.wcombat.material, pc.wcombat.weaponClass);
    if (dir.attackWaveEpoch > dir.actorAtkEpoch[effKey]) {
        dir.actorAtkEpoch[effKey] = dir.attackWaveEpoch;
        pc.wcombat.material = dir.attackMat; pc.wcombat.weaponClass = dir.attackCls;
        pc.wcombat.demoTimerSec = 0.0f; pc.wcombat.demoDurationSec = dir.attackDurSec; pc.wcombat.demoPeakOmega = dir.attackOmega;
    }

    const float* pelvH  = (pelvIdx >= 0)  ? pc.havokT[pelvIdx]  : rootT;
    const float* chestH = (chestIdx >= 0) ? pc.havokT[chestIdx] : rootT;
    const float* headH  = (headIdx >= 0)  ? pc.havokT[headIdx]  : rootT;
    const WeightedCombatKinematicsOutput wc = StepWeightedCombatKinematics(
        pc.wcombat, (uaR >= 0) ? pc.havokT[uaR] : chestH, (handR >= 0) ? pc.havokT[handR] : chestH, false, 0.72f, dtAnim);
    if (wc.strikeReleaseEdge) {
        FbtHitImpulseHub::Instance().BroadcastImpulse(fwdXY[0], fwdXY[1], std::clamp(wc.impactImpulseNs / 32.0f, 0.35f, 2.2f));
#ifndef RAW_SIM_PURE_TEST
        const WeaponPhysicalSpec sp = ComputeWeaponPhysicalSpec(pc.wcombat.material, pc.wcombat.weaponClass);
        const uint32_t lockH = raw::v50::GlobalLockOnDirector().lockedHandle.load(std::memory_order_relaxed);
        (void)raw::v60::ApplyWeaponPoiseStrikeV60(lockH, sp.massKg, std::max(wc.linearMomentumNs / std::max(sp.massKg, 0.4f), 6.5f), sp.massKg >= 2.8f, false);
        raw::v70::EnsureLiveWinMmAudioStreamV70();
        raw::v70::SpatialAudioEventV70 evS{}; evS.kind = raw::v70::CombatAudioEventKind::PoiseHeavyHit;
        evS.f1Hz = (sp.lengthM > 1.1f) ? 490.0f : 760.0f; evS.impactEnergy01 = std::clamp(wc.kineticEnergyJ / 120.0f, 0.45f, 1.3f);
        evS.posture01 = 1.0f - raw::v60::GlobalV60Director().lockedPoiseHealth01.load(); evS.distanceM = 1.9f; evS.vaultReverb01 = 0.42f;
        raw::v70::GlobalFdn8AudioV70().Trigger(evS);
#endif
    }

    const float windW[3] = {36.0f, 14.0f, 0.0f};
    const BiomechGaitAndTissueOutput bio = StepActorBiomechanics240(
        pc.bio, pelvH, chestH, headH, fwdXY, limbDelta, rawTPose, wc.coreBracing, windW, dtAnim, 0.0f);

    auto& ikEnt = actorIkMap[effKey];
    ActorIkPoseDelta ikD = StepActorHumanoidIk(
        ikEnt.state, rootT, fwdXY, (ftL >= 0) ? pc.havokT[ftL][2] : rootT[2], (ftR >= 0) ? pc.havokT[ftR][2] : rootT[2], pelvH[2], 0.0f, dtAnim, timeSec);
    // CRITICAL V5.1 FIX: Fade foot-planting leg IK strictly to 0 during active locomotion so swinging feet are NEVER mistaken for stairs!
    const float stanceOnlyW = std::clamp(1.0f - (ikEnt.state.smoothSpeedU - 14.0f) / 20.0f, 0.0f, 1.0f);
    ikD.pelvisDeltaZ      *= stanceOnlyW;
    ikD.leftThighPitchRad *= stanceOnlyW;  ikD.leftCalfPitchRad  *= stanceOnlyW;
    ikD.rightThighPitchRad*= stanceOnlyW;  ikD.rightCalfPitchRad *= stanceOnlyW;
    ikD.leftAnklePitchRad *= stanceOnlyW;  ikD.leftAnkleRollRad  *= stanceOnlyW;
    ikD.rightAnklePitchRad*= stanceOnlyW;  ikD.rightAnkleRollRad *= stanceOnlyW;

    const FbtHitImpulsePose hp = FbtHitImpulseHub::Instance().StepActor(effKey, fwdXY, dtAnim, frameNo);
    ikEnt.lastFrame = frameNo;

    DodgeKinematicsOverlay dg{};
#ifndef RAW_SIM_PURE_TEST
    if (modBase != nullptr && effKey == reinterpret_cast<uintptr_t>(*reinterpret_cast<void* const*>(modBase + ce17104::kRvaPlayerSingleton))) {
        auto& v51 = raw::v60::GlobalV60Director();
        dg.parryDeflect01 = std::clamp(v51.parryAnimRemSec.load(std::memory_order_relaxed) / 0.32f, 0.0f, 1.0f);
        dg.riposteCleave01 = std::clamp(v51.riposteAnimRemSec.load(std::memory_order_relaxed) / 0.52f, 0.0f, 1.0f);
        if (v51.dodgeActive.load(std::memory_order_relaxed)) {
            dg.active = true;
            dg.isRoll = v51.dodgeIsRoll.load(std::memory_order_relaxed);
            const float dur = std::max(v51.dodgeDurationSec.load(std::memory_order_relaxed), 0.15f);
            dg.phase01 = std::clamp(v51.dodgeElapsedSec.load(std::memory_order_relaxed) / dur, 0.0f, 1.0f);
            const float dx = v51.dodgeDirWorldX.load(std::memory_order_relaxed);
            const float dy = v51.dodgeDirWorldY.load(std::memory_order_relaxed);
            dg.fwdDot = dx * fwdXY[0] + dy * fwdXY[1];
            dg.rightDot = dx * fwdXY[1] - dy * fwdXY[0];
        }
    }
#endif

    const float rightAxisW[3] = {fwdXY[1], -fwdXY[0], 0.0f};
    const float fwdAxisW[3]   = {fwdXY[0],  fwdXY[1], 0.0f};

    float newR[128][9]{}, newT[128][3]{}, newS[128]{};
    for (int32_t i = 0; i < numBones; ++i) {
        const int16_t p = parents[i];
        const float* pR = (p >= 0 && p < i) ? newR[p] : rootR;
        const float* pT = (p >= 0 && p < i) ? newT[p] : rootT;
        const float  pS = (p >= 0 && p < i) ? newS[p] : rootS;
        float locR[9], locT[3] = {relT[i][0], relT[i][1], relT[i][2]};
        std::memcpy(locR, relR[i], 36);
        if (ikD.valid && roles[i] != HumanoidBoneRole::None) {
            ++outIk;
            ApplyHumanoidBonePhysicsDelta(roles[i], pR, pS, fwdXY, ikD, hp, bio, wc, dg, locR, locT);
        }
        if ((i == clvL || i == clvR) && pc.bio.tPoseFrames > 1.0e-3f)
            ApplyWorldAxisRodriguesToLocal(pR, fwdAxisW, (i == clvL ? -0.18f : 0.18f) * pc.bio.tPoseFrames, locR);

        // CRITICAL V5.1 FIX: Transform world-space soft-body/skirt/hair offsets into parent-local frame via pR^T & Rodrigues!
        if (isSoft[i] && p >= 0 && p < i) {
            auto& sb = softMap[reinterpret_cast<uintptr_t>(entries + size_t(i) * fbt17104::kEntryStride)];
            const float pw[3] = {pT[0], pT[1], pT[2] + hp.clothShockDisp};
            const SoftBoneOutput so = StepSoftBone(sb.state, pw, DefaultTissueProfile(softKinds[i]), dtSec, 0.0f, nullptr);
            sb.lastFrame = frameNo;
            const float maxDisp = (softKinds[i] == TissueKind::Cloak || softKinds[i] == TissueKind::Hair) ? 1.50f : 0.55f;
            const float softDeltaW[3] = {
                std::clamp(so.localOffset[0] * 0.25f, -maxDisp, maxDisp),
                std::clamp(so.localOffset[1] * 0.25f, -maxDisp, maxDisp),
                std::clamp(so.localOffset[2] * 0.25f, -maxDisp, maxDisp)
            };
            ApplyWorldDeltaToLocalTrans(pR, pS, softDeltaW, locT);
            ApplyWorldAxisRodriguesToLocal(pR, rightAxisW, std::clamp(so.localPitchRad * 0.45f, -0.14f, 0.14f), locR);
            ApplyWorldAxisRodriguesToLocal(pR, fwdAxisW,   std::clamp(so.localRollRad  * 0.45f, -0.14f, 0.14f), locR);
            ++outXpbd;
        }
        Mat3Mul(pR, locR, newR[i]);
        for (int r = 0; r < 3; ++r) newT[i][r] = pT[r] + (pR[r*3+0]*locT[0] + pR[r*3+1]*locT[1] + pR[r*3+2]*locT[2]) * pS;
        newS[i] = pS * relS[i];
        if (isSoft[i] && softKinds[i] == TissueKind::Cloak) {
            if (thL >= 0 && clL >= 0) PushClothPointOutOfCapsuleWorld(newT[i], newT[thL], newT[clL], 7.2f);
            if (thR >= 0 && clR >= 0) PushClothPointOutOfCapsuleWorld(newT[i], newT[thR], newT[clR], 7.2f);
        }
        uint8_t* ent = entries + size_t(i) * fbt17104::kEntryStride;
        sehWrite(ent + fbt17104::kOffWorldRot, newR[i], 36);
        sehWrite(ent + fbt17104::kOffWorldTrans, newT[i], 12);
        sehWrite(ent + fbt17104::kOffWorldScale, &newS[i], 4);
        uint8_t* att = nullptr;
        if (sehRead(ent + fbt17104::kOffAttachedNode, &att, 8) && reinterpret_cast<uintptr_t>(att) >= 0x10000ull && (reinterpret_cast<uintptr_t>(att) & 7ull) == 0ull) {
            sehWrite(att + ce17104::kOffNiWorldRotate, newR[i], 36);
            sehWrite(att + ce17104::kOffNiWorldTranslate, newT[i], 12);
            sehWrite(att + ce17104::kOffNiWorldScale, &newS[i], 4);
        }
    }
#ifndef RAW_SIM_PURE_TEST
    if (modBase != nullptr && effKey == reinterpret_cast<uintptr_t>(*reinterpret_cast<void* const*>(modBase + ce17104::kRvaPlayerSingleton))) {
        const int32_t bIdx = (weapIdx >= 0) ? weapIdx : handR;
        if (bIdx >= 0 && (wc.kineticEnergyJ > 8.0f || dg.parryDeflect01 > 0.05f || dg.riposteCleave01 > 0.05f)) {
            const float bDir[3] = {newR[bIdx][1], newR[bIdx][4], newR[bIdx][7]};
            const WeaponPhysicalSpec spW = ComputeWeaponPhysicalSpec(pc.wcombat.material, pc.wcombat.weaponClass);
            raw::v70::PushBladeSocketKnotV70(newT[bIdx], bDir, spW.lengthM * 70.0f, std::clamp(wc.kineticEnergyJ / 95.0f + dg.riposteCleave01, 0.30f, 1.0f));
        }
    }
#endif
    outUpd += static_cast<uint32_t>(numBones);
    FbtHitImpulseHub::Instance().RecordActorWorld(effKey, rootT, (pelvIdx >= 0) ? newT[pelvIdx] : rootT, (headIdx >= 0) ? newT[headIdx] : rootT, hp.magRad, static_cast<uint32_t>(numBones));
}

} // namespace raw::rt
