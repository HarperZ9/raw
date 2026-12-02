// RawSkeletonAnimEngine.cpp: Clean-Room Procedural 24-Bone Character Skeleton Animation,
// Analytic 2-Bone / FABRIK IK, Live Terrain Foot-IK & XPBD Attachment Anchor Solver.
// Original work, MIT. Zero Windows / D3D12 / proprietary SDK dependencies.

#include "RawSkeletonAnimEngine.h"
#include "RawSkeletonFastMath.h"

namespace raw::worldgen {
namespace {
using namespace detail;

std::array<BoneDef, kHumanoidBoneCount> BuildHumanoidRigTable() {
    std::array<BoneDef, kHumanoidBoneCount> rig = {{
        {BoneId::Pelvis, -1, "Pelvis", {0.0f, 0.0f, 68.0f}, 0.0f},
        {BoneId::Spine1, 0, "Spine1", {0.0f, 0.0f, 12.0f}, 0.0f},
        {BoneId::Spine2, 1, "Spine2", {0.0f, 0.0f, 14.0f}, 0.0f},
        {BoneId::Spine3, 2, "Spine3", {0.0f, 0.0f, 14.0f}, 0.0f},
        {BoneId::Neck, 3, "Neck", {0.0f, 0.0f, 8.0f}, 0.0f},
        {BoneId::Head, 4, "Head", {0.0f, 0.0f, 10.0f}, 0.0f},
        {BoneId::ClavicleL, 3, "ClavicleL", {-6.0f, 0.0f, 5.0f}, 0.0f},
        {BoneId::UpperArmL, 6, "UpperArmL", {-8.0f, 0.0f, -2.0f}, 0.0f},
        {BoneId::ForearmL, 7, "ForearmL", {0.0f, 0.0f, -20.0f}, 0.0f},
        {BoneId::HandL, 8, "HandL", {0.0f, 0.0f, -18.0f}, 0.0f},
        {BoneId::ClavicleR, 3, "ClavicleR", {6.0f, 0.0f, 5.0f}, 0.0f},
        {BoneId::UpperArmR, 10, "UpperArmR", {8.0f, 0.0f, -2.0f}, 0.0f},
        {BoneId::ForearmR, 11, "ForearmR", {0.0f, 0.0f, -20.0f}, 0.0f},
        {BoneId::HandR, 12, "HandR", {0.0f, 0.0f, -18.0f}, 0.0f},
        {BoneId::ThighL, 0, "ThighL", {-8.0f, 0.0f, -4.0f}, 0.0f},
        {BoneId::CalfL, 14, "CalfL", {0.0f, 0.0f, -30.0f}, 0.0f},
        {BoneId::FootL, 15, "FootL", {0.0f, 0.0f, -28.0f}, 0.0f},
        {BoneId::ToeL, 16, "ToeL", {0.0f, 10.0f, -6.0f}, 0.0f},
        {BoneId::ThighR, 0, "ThighR", {8.0f, 0.0f, -4.0f}, 0.0f},
        {BoneId::CalfR, 18, "CalfR", {0.0f, 0.0f, -30.0f}, 0.0f},
        {BoneId::FootR, 19, "FootR", {0.0f, 0.0f, -28.0f}, 0.0f},
        {BoneId::ToeR, 20, "ToeR", {0.0f, 10.0f, -6.0f}, 0.0f},
        {BoneId::HairRootAnchor, 5, "HairRootAnchor", {0.0f, -4.0f, 8.0f}, 0.0f},
        {BoneId::CapeClaspAnchor, 3, "CapeClaspAnchor", {0.0f, -7.0f, 6.0f}, 0.0f},
    }};
    for (BoneDef& b : rig) b.restLength = (b.parentIndex >= 0) ? Length(b.restLocalOffset) : 0.0f;
    return rig;
}

void ApplySolvedLegToPose(SkeletonPose& pose, uint32_t thighIdx, uint32_t calfIdx,
                          uint32_t footIdx, uint32_t toeIdx, Vec3 targetAnklePos, Vec3 polePos, Vec3 groundNormal) {
    const auto& rig = RawSkeletonAnimEngine::HumanoidRig();
    const Vec3 oldHip = pose.world[thighIdx].pos, oldKnee = pose.world[calfIdx].pos, oldAnkle = pose.world[footIdx].pos;
    const TwoBoneIkResult ik = RawSkeletonAnimEngine::SolveTwoBoneIK(oldHip, oldKnee, oldAnkle, targetAnklePos, polePos);
    const Quat dqThigh = QuatFromToRotation(Normalize(oldKnee - oldHip), Normalize(ik.midPos - oldHip));
    pose.world[thighIdx].rot = FastMulUnit(dqThigh, pose.world[thighIdx].rot);
    const Quat dqCalf = QuatFromToRotation(FastRotUnit(dqThigh, Normalize(oldAnkle - oldKnee)), Normalize(ik.endPos - ik.midPos));
    pose.world[calfIdx].pos = ik.midPos;
    pose.world[calfIdx].rot = FastMulUnit(dqCalf, FastMulUnit(dqThigh, pose.world[calfIdx].rot));
    const Vec3 safeN = SafeVec3(groundNormal, {0.0f, 0.0f, 1.0f});
    const Vec3 clampedN = Normalize({Clamp(safeN.x, -0.707f, 0.707f), Clamp(safeN.y, -0.707f, 0.707f), (std::max)(0.707f, safeN.z)});
    pose.world[footIdx].pos = ik.endPos;
    pose.world[footIdx].rot = FastMulUnit(QuatFromToRotation({0.0f, 0.0f, 1.0f}, clampedN), pose.world[footIdx].rot);
    pose.world[toeIdx].pos  = pose.world[footIdx].pos + FastRotUnit(pose.world[footIdx].rot, rig[toeIdx].restLocalOffset);
    pose.world[toeIdx].rot  = pose.world[footIdx].rot;
}

} // namespace

Quat  QuatIdentity() noexcept { return {0.0f, 0.0f, 0.0f, 1.0f}; }
float QuatNorm(Quat q) noexcept { return std::sqrt(q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w); }
Quat  QuatConjugate(Quat q) noexcept { return {-q.x, -q.y, -q.z, q.w}; }

Quat QuatNormalize(Quat q) noexcept {
    if (!std::isfinite(q.x) || !std::isfinite(q.y) || !std::isfinite(q.z) || !std::isfinite(q.w)) return QuatIdentity();
    const float n = QuatNorm(q);
    return (n < 1.0e-7f) ? QuatIdentity() : Quat{q.x / n, q.y / n, q.z / n, q.w / n};
}

Quat QuatMul(Quat a, Quat b) noexcept {
    if (!std::isfinite(a.x) || !std::isfinite(a.y) || !std::isfinite(a.z) || !std::isfinite(a.w) ||
        !std::isfinite(b.x) || !std::isfinite(b.y) || !std::isfinite(b.z) || !std::isfinite(b.w)) return QuatIdentity();
    return {a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y, a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x,
            a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w, a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z};
}

Vec3 QuatRotateVec(Quat q, Vec3 v) noexcept {
    if (!IsFinite3(v)) return {};
    const float n2 = q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w;
    return FastRotUnit((std::isfinite(n2) && std::fabs(n2 - 1.0f) <= 1.0e-3f) ? q : QuatNormalize(q), v);
}

Quat QuatFromAxisAngle(Vec3 axis, float rad) noexcept {
    if (!IsFinite3(axis) || !std::isfinite(rad)) return QuatIdentity();
    const float len = Length(axis);
    if (len < 1.0e-6f) return QuatIdentity();
    const Vec3 a = axis / len;
    float s, c; FastSinCos(0.5f * rad, s, c);
    return FastQuatNormUnit({a.x * s, a.y * s, a.z * s, c});
}

Quat QuatFromEulerXYZ(float rx, float ry, float rz) noexcept {
    return RotXYZDeg(SafeFloat(rx) * (180.0f / kPi), SafeFloat(ry) * (180.0f / kPi), SafeFloat(rz) * (180.0f / kPi));
}

Quat QuatFromToRotation(Vec3 fromDir, Vec3 toDir) noexcept {
    const Vec3 sf = SafeVec3(fromDir, {0.0f, 0.0f, 1.0f}), st = SafeVec3(toDir, {0.0f, 0.0f, 1.0f});
    const float lf2 = Dot(sf, sf), lt2 = Dot(st, st);
    if (lf2 < 1.0e-12f || lt2 < 1.0e-12f) return QuatIdentity();
    const Vec3 f = sf * (1.0f / std::sqrt(lf2)), t = st * (1.0f / std::sqrt(lt2));
    const float d = Clamp(Dot(f, t), -1.0f, 1.0f);
    if (d > 0.99999f) return QuatIdentity();
    if (d < -0.99999f) {
        Vec3 ortho = Cross({1.0f, 0.0f, 0.0f}, f);
        if (Dot(ortho, ortho) < 1.0e-8f) ortho = Cross({0.0f, 1.0f, 0.0f}, f);
        return QuatFromAxisAngle(Normalize(ortho), kPi);
    }
    const Vec3 axis = Cross(f, t);
    return FastQuatNormUnit({axis.x, axis.y, axis.z, 1.0f + d});
}

Quat QuatSlerp(Quat a, Quat b, float t) noexcept {
    const float u = Clamp01(SafeFloat(t, 0.0f));
    const float n2a = a.x * a.x + a.y * a.y + a.z * a.z + a.w * a.w;
    const float n2b = b.x * b.x + b.y * b.y + b.z * b.z + b.w * b.w;
    const Quat qa = (std::isfinite(n2a) && std::fabs(n2a - 1.0f) <= 1.0e-4f) ? a : QuatNormalize(a);
    const Quat qb = (std::isfinite(n2b) && std::fabs(n2b - 1.0f) <= 1.0e-4f) ? b : QuatNormalize(b);
    return FastUnitSlerp(qa, qb, u);
}

Quat QuatDamp(Quat current, Quat target, float lambdaPerSec, float dtSec) noexcept {
    const float lam = Clamp(SafeFloat(lambdaPerSec, 0.0f), 0.0f, 120.0f);
    const float dt  = Clamp(SafeFloat(dtSec, 0.0f), 0.0f, 0.25f);
    return (lam <= 0.0f || dt <= 0.0f) ? QuatNormalize(current) : QuatSlerp(current, target, 1.0f - std::exp(-lam * dt));
}

const std::array<BoneDef, kHumanoidBoneCount>& RawSkeletonAnimEngine::HumanoidRig() {
    static const std::array<BoneDef, kHumanoidBoneCount> kRig = BuildHumanoidRigTable();
    return kRig;
}
const BoneDef* RawSkeletonAnimEngine::GetBoneDef(BoneId id) {
    const size_t idx = static_cast<size_t>(id);
    return (idx < kHumanoidBoneCount) ? &HumanoidRig()[idx] : nullptr;
}
const char* RawSkeletonAnimEngine::GetClipName(AnimClipId clip) {
    static constexpr const char* kNames[] = {"Idle", "Walk", "Run", "Crouch", "MeleeSwing", "BowDraw"};
    const uint8_t idx = static_cast<uint8_t>(clip);
    return (idx < 6u) ? kNames[idx] : "UnknownClip";
}

void RawSkeletonAnimEngine::EvaluateProceduralClip(AnimClipId clip, float phaseSec,
                                                   std::array<BoneTransform, kHumanoidBoneCount>& outLocal) {
    EvalClipFast(clip, phaseSec, outLocal);
}
void RawSkeletonAnimEngine::EvaluateBlendTree(const AnimBlendParams& params,
                                              std::array<BoneTransform, kHumanoidBoneCount>& outLocal) {
    EvalBlendFast(params, outLocal);
}

void RawSkeletonAnimEngine::ComputeForwardKinematics(Vec3 rootPos, float rootYawRad,
                                                     const std::array<BoneTransform, kHumanoidBoneCount>& local,
                                                     SkeletonPose& outPose) {
    const auto& rig = HumanoidRig();
    const Vec3 safeRoot = SafeVec3(rootPos);
    float sy, cy; FastSinCos(0.5f * SafeFloat(rootYawRad, 0.0f), sy, cy);
    const Quat rootQ{0.0f, 0.0f, sy, cy};
    outPose.local = local; outPose.pelvisDropZ = 0.0f;
    outPose.leftFootPlanted = false; outPose.rightFootPlanted = false;
    outPose.leftFootGroundNormal = {0.0f, 0.0f, 1.0f}; outPose.rightFootGroundNormal = {0.0f, 0.0f, 1.0f};
    for (size_t i = 0u; i < kHumanoidBoneCount; ++i) {
        const int32_t pIdx = rig[i].parentIndex;
        const Quat locR = QuatNormalize(local[i].rot);
        if (pIdx < 0) {
            outPose.world[i].pos = safeRoot + FastRotUnit(rootQ, local[i].pos);
            outPose.world[i].rot = FastMulUnit(rootQ, locR);
        } else {
            const BoneTransform& parent = outPose.world[static_cast<size_t>(pIdx)];
            outPose.world[i].pos = parent.pos + FastRotUnit(parent.rot, local[i].pos);
            outPose.world[i].rot = FastMulUnit(parent.rot, locR);
        }
    }
}

TwoBoneIkResult RawSkeletonAnimEngine::SolveTwoBoneIK(Vec3 rootPos, Vec3 midPos, Vec3 endPos,
                                                      Vec3 targetPos, Vec3 poleWorldPos) {
    TwoBoneIkResult res{};
    const Vec3 A = SafeVec3(rootPos), B = SafeVec3(midPos), C = SafeVec3(endPos);
    const Vec3 T = SafeVec3(targetPos, C), P = SafeVec3(poleWorldPos, B);
    const float L1 = (std::max)(1.0e-4f, Length(B - A)), L2 = (std::max)(1.0e-4f, Length(C - B));
    const Vec3 toTarget = T - A;
    const float rawDist = Length(toTarget);
    const float minReach = std::fabs(L1 - L2) + 1.0e-3f, maxReach = (L1 + L2) * 0.9995f;
    const float clampedDist = Clamp(rawDist, minReach, maxReach);
    res.clampedToReach = (rawDist > maxReach || rawDist < minReach);
    const Vec3 eX = (rawDist > 1.0e-6f) ? (toTarget * (1.0f / rawDist)) : Normalize(C - A);
    const Vec3 toPole = P - A;
    Vec3 poleProj = toPole - eX * Dot(toPole, eX);
    if (Dot(poleProj, poleProj) < 1.0e-10f) {
        poleProj = Cross(eX, {1.0f, 0.0f, 0.0f});
        if (Dot(poleProj, poleProj) < 1.0e-10f) poleProj = Cross(eX, {0.0f, 1.0f, 0.0f});
    }
    const Vec3 eY = Normalize(poleProj);
    const float cosA = Clamp((L1 * L1 + clampedDist * clampedDist - L2 * L2) / (2.0f * L1 * clampedDist), -1.0f, 1.0f);
    const float sinA = std::sqrt((std::max)(0.0f, 1.0f - cosA * cosA));
    res.midPos = A + eX * (L1 * cosA) + eY * (L1 * sinA);
    res.endPos = A + eX * clampedDist;
    res.reachError = std::fabs(rawDist - clampedDist);
    return res;
}

float RawSkeletonAnimEngine::SolveFabrikChain(std::vector<Vec3>& joints, Vec3 targetPos,
                                              uint32_t maxIterations, float tolerance) {
    if (joints.size() < 2u || !IsFinite3(targetPos)) return 0.0f;
    const size_t n = joints.size();
    for (size_t i = 0u; i < n; ++i) if (!IsFinite3(joints[i])) return 0.0f;
    const uint32_t safeMax = (std::min)(maxIterations, 64u);
    const float safeTol = (std::max)(SafeFloat(tolerance, 1.0e-4f), 1.0e-6f);
    std::vector<float> lengths(n - 1u, 0.0f);
    float totalLen = 0.0f;
    for (size_t i = 0u; i + 1u < n; ++i) { lengths[i] = (std::max)(1.0e-4f, Length(joints[i + 1u] - joints[i])); totalLen += lengths[i]; }
    auto safeDir = [](Vec3 d, Vec3 fb) noexcept -> Vec3 { const float l = Length(d); return (std::isfinite(l) && l > 1.0e-6f) ? (d / l) : fb; };
    const Vec3 rootA = joints[0];
    if (Length(targetPos - rootA) >= totalLen * 0.9995f) {
        const Vec3 dir = safeDir(targetPos - rootA, {0.0f, 0.0f, -1.0f});
        for (size_t i = 0u; i + 1u < n; ++i) joints[i + 1u] = joints[i] + dir * lengths[i];
        return Length(joints.back() - targetPos);
    }
    for (uint32_t it = 0u; it < safeMax && Length(joints.back() - targetPos) > safeTol; ++it) {
        joints.back() = targetPos;
        for (size_t i = n - 1u; i-- > 0u; ) joints[i] = joints[i + 1u] + safeDir(joints[i] - joints[i + 1u], {0.0f, 0.0f, 1.0f}) * lengths[i];
        joints[0] = rootA;
        for (size_t i = 0u; i + 1u < n; ++i) joints[i + 1u] = joints[i] + safeDir(joints[i + 1u] - joints[i], {0.0f, 0.0f, -1.0f}) * lengths[i];
    }
    return Length(joints.back() - targetPos);
}

void RawSkeletonAnimEngine::ApplyTerrainFootIK(Vec3 rootPos, float rootYawRad,
                                               const RawWorldPhysics& physics, SkeletonPose& ioPose) {
    constexpr uint32_t kTL = 14u, kCL = 15u, kFL = 16u, kToeL = 17u, kTR = 18u, kCR = 19u, kFR = 20u, kToeR = 21u;
    const bool hasBvh = (physics.GetStats().bvhCellCount > 0u);
    auto probe = [&](Vec3 fw, float& gz, Vec3& gn) -> bool {
        if (hasBvh) {
            const RayHit hit = physics.RayCast({fw.x, fw.y, fw.z + 64.0f}, {0.0f, 0.0f, -1.0f}, 160.0f);
            if (hit.hit) { gz = hit.point[2]; gn = Normalize({hit.normal[0], hit.normal[1], hit.normal[2]}); return true; }
        }
        return physics.SampleTerrainHeight(fw.x, fw.y, &gz, &gn);
    };
    float gzL = 0.0f, gzR = 0.0f;
    Vec3 nL{0.0f, 0.0f, 1.0f}, nR{0.0f, 0.0f, 1.0f};
    const bool hitL = probe(ioPose.world[kFL].pos, gzL, nL), hitR = probe(ioPose.world[kFR].pos, gzR, nR);
    if (!hitL && !hitR) return;
    constexpr float kMaxReach = 58.0f * 0.96f;
    float reqDrop = 0.0f;
    if (hitL) { const float dL = ioPose.world[kTL].pos.z - (gzL + 6.0f); if (dL > kMaxReach) reqDrop = (std::min)(reqDrop, kMaxReach - dL); reqDrop = (std::min)(reqDrop, gzL - rootPos.z); }
    if (hitR) { const float dR = ioPose.world[kTR].pos.z - (gzR + 6.0f); if (dR > kMaxReach) reqDrop = (std::min)(reqDrop, kMaxReach - dR); reqDrop = (std::min)(reqDrop, gzR - rootPos.z); }
    ioPose.pelvisDropZ = Clamp(reqDrop, -36.0f, 0.0f);
    if (ioPose.pelvisDropZ < -1.0e-4f) for (BoneTransform& bt : ioPose.world) bt.pos.z += ioPose.pelvisDropZ;
    float sy, cy; FastSinCos(SafeFloat(rootYawRad, 0.0f), sy, cy);
    const Vec3 fwd{-sy, cy, 0.0f};
    if (hitL) { ApplySolvedLegToPose(ioPose, kTL, kCL, kFL, kToeL, {ioPose.world[kFL].pos.x, ioPose.world[kFL].pos.y, gzL + 6.0f}, ioPose.world[kCL].pos + fwd * 40.0f, nL); ioPose.leftFootPlanted = true; ioPose.leftFootGroundNormal = nL; }
    if (hitR) { ApplySolvedLegToPose(ioPose, kTR, kCR, kFR, kToeR, {ioPose.world[kFR].pos.x, ioPose.world[kFR].pos.y, gzR + 6.0f}, ioPose.world[kCR].pos + fwd * 40.0f, nR); ioPose.rightFootPlanted = true; ioPose.rightFootGroundNormal = nR; }
}

XpbdAttachmentAnchors RawSkeletonAnimEngine::ExtractXpbdAnchors(const SkeletonPose& pose) {
    const auto& w = pose.world;
    const BoneTransform &cL = w[6], &cR = w[10], &pv = w[0];
    return {w[22].pos, cL.pos + FastRotUnit(cL.rot, {-6.0f, -6.0f, 2.0f}), cR.pos + FastRotUnit(cR.rot, {6.0f, -6.0f, 2.0f}),
            w[23].pos, pv.pos + FastRotUnit(pv.rot, {-10.0f, 0.0f, 2.0f}), pv.pos + FastRotUnit(pv.rot, {10.0f, 0.0f, 2.0f}),
            pv.pos + FastRotUnit(pv.rot, {0.0f, -9.0f, 2.0f}), pv.pos, w[3].pos, w[5].pos};
}

void RawSkeletonAnimEngine::EvaluateCharacterRig(Vec3 rootPos, float rootYawRad, const AnimBlendParams& params,
                                                 const RawWorldPhysics* physicsOpt, SkeletonPose& outPose,
                                                 XpbdAttachmentAnchors* outAnchorsOpt) {
    const auto& rig = HumanoidRig();
    const uint32_t rotMask = EvalBlendFast(params, outPose.local);
    const Vec3 safeRoot = SafeVec3(rootPos);
    float sy, cy; FastSinCos(0.5f * SafeFloat(rootYawRad, 0.0f), sy, cy);
    const Quat rootQ{0.0f, 0.0f, sy, cy};
    outPose.pelvisDropZ = 0.0f; outPose.leftFootPlanted = false; outPose.rightFootPlanted = false;
    outPose.leftFootGroundNormal = {0.0f, 0.0f, 1.0f}; outPose.rightFootGroundNormal = {0.0f, 0.0f, 1.0f};
    outPose.world[0].pos = safeRoot + FastRotUnit(rootQ, outPose.local[0].pos);
    outPose.world[0].rot = (rotMask & 1u) ? FastMulUnit(rootQ, outPose.local[0].rot) : rootQ;
    for (uint32_t i = 1u; i < kHumanoidBoneCount; ++i) {
        const BoneTransform& parent = outPose.world[static_cast<uint32_t>(rig[i].parentIndex)];
        outPose.world[i].pos = parent.pos + FastRotUnit(parent.rot, outPose.local[i].pos);
        outPose.world[i].rot = ((rotMask >> i) & 1u) ? FastMulUnit(parent.rot, outPose.local[i].rot) : parent.rot;
    }
    if (physicsOpt != nullptr) ApplyTerrainFootIK(safeRoot, rootYawRad, *physicsOpt, outPose);
    if (outAnchorsOpt != nullptr) *outAnchorsOpt = ExtractXpbdAnchors(outPose);
}

} // namespace raw::worldgen
