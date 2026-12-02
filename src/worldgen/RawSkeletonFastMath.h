#pragma once
// RawSkeletonFastMath.h: Fast Unit-Quaternion, Minimax Sin/Cos & Procedural Clip Math (`raw::worldgen`).
// Pure portable C++23, zero external dependencies, <= 50 LOC per function.

#include "RawSkeletonAnimEngine.h"

#include <algorithm>
#include <bit>
#include <cmath>

namespace raw::worldgen::detail {

inline constexpr float    kPi            = 3.14159265358979323846f;
inline constexpr float    kTwoPi         = 6.28318530717958647692f;
inline constexpr float    kInvTwoPi      = 0.15915494309189533577f;
inline constexpr float    kHalfPi        = 1.57079632679489661923f;
inline constexpr float    kDegToHalfRad  = 0.5f * (kPi / 180.0f);
inline constexpr uint32_t kUpperBodyMask = 0x00C03FFEu;

inline bool  IsFinite3(Vec3 v) noexcept { return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z); }
inline float SafeFloat(float v, float fb = 0.0f) noexcept { return std::isfinite(v) ? v : fb; }
inline Vec3  SafeVec3(Vec3 v, Vec3 fb = {}) noexcept { return IsFinite3(v) ? v : fb; }

inline void FastSinCos(float x, float& s, float& c) noexcept {
    float u = (std::fabs(x) <= 8192.0f) ? (x - std::nearbyint(x * kInvTwoPi) * kTwoPi) : std::fmod(x, kTwoPi);
    if (u > kPi) u -= kTwoPi;
    else if (u < -kPi) u += kTwoPi;
    float sc = 1.0f;
    if (u > kHalfPi)       { u = kPi - u;  sc = -1.0f; }
    else if (u < -kHalfPi) { u = -kPi - u; sc = -1.0f; }
    const float u2 = u * u;
    s = u * (1.0f + u2 * (-0.166666667f + u2 * (0.0083333333f + u2 * (-0.00019841270f + u2 * 2.7557319e-6f))));
    c = sc * (1.0f + u2 * (-0.5f + u2 * (0.041666667f + u2 * (-0.0013888889f + u2 * (2.4801587e-5f - u2 * 2.7557319e-7f)))));
}

inline Quat FastQuatNormUnit(Quat q) noexcept {
    const float n2  = q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w;
    const float inv = (std::fabs(n2 - 1.0f) < 2.0e-3f)
        ? (1.5f - 0.5f * n2)
        : (1.0f / std::sqrt((std::max)(1.0e-14f, n2)));
    return {q.x * inv, q.y * inv, q.z * inv, q.w * inv};
}

inline Quat FastMulUnit(Quat a, Quat b) noexcept {
    return FastQuatNormUnit({
        a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y,
        a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x,
        a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w,
        a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z});
}

inline Vec3 FastRotUnit(Quat q, Vec3 v) noexcept {
    const Vec3 u{q.x, q.y, q.z};
    const Vec3 t = Cross(u, v) * 2.0f;
    return v + t * q.w + Cross(u, t);
}

inline Quat RotXDeg(float deg) noexcept {
    float s, c; FastSinCos(deg * kDegToHalfRad, s, c); return {s, 0.0f, 0.0f, c};
}
inline Quat RotZDeg(float deg) noexcept {
    float s, c; FastSinCos(deg * kDegToHalfRad, s, c); return {0.0f, 0.0f, s, c};
}

inline Quat RotXYZDeg(float rx, float ry, float rz) noexcept {
    if (ry == 0.0f && rz == 0.0f) return RotXDeg(rx);
    if (rx == 0.0f && ry == 0.0f) return RotZDeg(rz);
    float sx, cx, sy, cy, sz, cz;
    FastSinCos(rx * kDegToHalfRad, sx, cx);
    FastSinCos(ry * kDegToHalfRad, sy, cy);
    FastSinCos(rz * kDegToHalfRad, sz, cz);
    return FastQuatNormUnit({
        sx * cy * cz - cx * sy * sz, cx * sy * cz + sx * cy * sz,
        cx * cy * sz - sx * sy * cz, cx * cy * cz + sx * sy * sz});
}

inline Quat FastUnitSlerp(Quat qa, Quat qb, float u) noexcept {
    float dot = qa.x * qb.x + qa.y * qb.y + qa.z * qb.z + qa.w * qb.w;
    if (dot < 0.0f) { qb = {-qb.x, -qb.y, -qb.z, -qb.w}; dot = -dot; }
    if (dot > 0.9995f) {
        return FastQuatNormUnit({Lerp(qa.x, qb.x, u), Lerp(qa.y, qb.y, u), Lerp(qa.z, qb.z, u), Lerp(qa.w, qb.w, u)});
    }
    const float th = std::acos(Clamp(dot, 0.0f, 1.0f));
    float s0, c0, s1, c1, sAll, cAll;
    FastSinCos((1.0f - u) * th, s0, c0);
    FastSinCos(u * th, s1, c1);
    FastSinCos(th, sAll, cAll);
    const float invS = 1.0f / (std::max)(1.0e-6f, sAll);
    const float w0 = s0 * invS, w1 = s1 * invS;
    return FastQuatNormUnit({w0 * qa.x + w1 * qb.x, w0 * qa.y + w1 * qb.y, w0 * qa.z + w1 * qb.z, w0 * qa.w + w1 * qb.w});
}

inline uint32_t EvalLocoClipFast(AnimClipId clip, float t, std::array<BoneTransform, kHumanoidBoneCount>& out) noexcept {
    uint32_t mask = 0u;
    auto sr = [&](BoneId id, Quat q) noexcept { const uint32_t idx = static_cast<uint32_t>(id); out[idx].rot = q; mask |= (1u << idx); };
    float s = 0.0f, c = 1.0f, sh = 0.0f, ch = 1.0f;
    if (clip == AnimClipId::Idle) {
        static const Quat kUaL = RotXYZDeg(0.0f, -6.0f, 0.0f), kUaR = RotXYZDeg(0.0f, 6.0f, 0.0f), kFa = RotXDeg(8.0f);
        FastSinCos(t * 2.1f, s, c); FastSinCos(t * 0.7f, sh, ch);
        out[0].pos.z += s * 0.8f;
        sr(BoneId::Spine2, RotXDeg(s * 1.5f)); sr(BoneId::Head, RotXYZDeg(-s, 0.0f, sh * 3.0f));
        sr(BoneId::UpperArmL, kUaL); sr(BoneId::UpperArmR, kUaR); sr(BoneId::ForearmL, kFa); sr(BoneId::ForearmR, kFa);
    } else if (clip == AnimClipId::Walk) {
        FastSinCos(t * 5.2f, s, c);
        out[0].pos.z += std::fabs(s) * 2.2f - 1.0f;
        sr(BoneId::Pelvis, RotXYZDeg(2.0f, s * 2.5f, s * 5.0f)); sr(BoneId::Spine2, RotXYZDeg(3.0f, 0.0f, -s * 6.0f));
        sr(BoneId::ThighL, RotXDeg(s * 26.0f));                  sr(BoneId::CalfL, RotXDeg((std::max)(0.0f, -c) * -32.0f));
        sr(BoneId::ThighR, RotXDeg(-s * 26.0f));                 sr(BoneId::CalfR, RotXDeg((std::max)(0.0f, c) * -32.0f));
        sr(BoneId::UpperArmL, RotXYZDeg(-s * 20.0f, -5.0f, 0.0f)); sr(BoneId::ForearmL, RotXDeg(18.0f + (std::max)(0.0f, -s) * 14.0f));
        sr(BoneId::UpperArmR, RotXYZDeg(s * 20.0f, 5.0f, 0.0f));   sr(BoneId::ForearmR, RotXDeg(18.0f + (std::max)(0.0f, s) * 14.0f));
    } else if (clip == AnimClipId::Run) {
        static const Quat kHd = RotXDeg(14.0f), kFa = RotXDeg(55.0f);
        FastSinCos(t * 9.5f, s, c);
        out[0].pos.z += std::fabs(s) * 4.5f - 2.5f;
        sr(BoneId::Pelvis, RotXYZDeg(-10.0f, s * 4.0f, s * 9.0f)); sr(BoneId::Spine1, RotXYZDeg(-6.0f, 0.0f, -s * 5.0f));
        sr(BoneId::Spine2, RotXYZDeg(-6.0f, 0.0f, -s * 7.0f));     sr(BoneId::Head, kHd);
        sr(BoneId::ThighL, RotXDeg(s * 48.0f));                    sr(BoneId::CalfL, RotXDeg((std::max)(0.0f, -c) * -65.0f - 8.0f));
        sr(BoneId::ThighR, RotXDeg(-s * 48.0f));                   sr(BoneId::CalfR, RotXDeg((std::max)(0.0f, c) * -65.0f - 8.0f));
        sr(BoneId::UpperArmL, RotXYZDeg(-s * 42.0f, -8.0f, 0.0f)); sr(BoneId::ForearmL, kFa);
        sr(BoneId::UpperArmR, RotXYZDeg(s * 42.0f, 8.0f, 0.0f));   sr(BoneId::ForearmR, kFa);
    }
    return mask;
}

inline uint32_t EvalActionClipFast(AnimClipId clip, float t, std::array<BoneTransform, kHumanoidBoneCount>& out) noexcept {
    uint32_t mask = 0u;
    auto sr = [&](BoneId id, Quat q) noexcept { const uint32_t idx = static_cast<uint32_t>(id); out[idx].rot = q; mask |= (1u << idx); };
    float s = 0.0f, c = 1.0f;
    if (clip == AnimClipId::Crouch) {
        static const Quat kPv = RotXDeg(-16.0f), kS2 = RotXDeg(-14.0f), kHd = RotXDeg(24.0f), kCf = RotXDeg(-78.0f);
        static const Quat kUaL = RotXYZDeg(18.0f, -12.0f, 0.0f), kUaR = RotXYZDeg(18.0f, 12.0f, 0.0f), kFa = RotXDeg(48.0f);
        FastSinCos(t * 3.6f, s, c);
        out[0].pos.z -= 18.0f;
        sr(BoneId::Pelvis, kPv); sr(BoneId::Spine2, kS2); sr(BoneId::Head, kHd);
        sr(BoneId::ThighL, RotXDeg(52.0f + s * 14.0f)); sr(BoneId::CalfL, kCf);
        sr(BoneId::ThighR, RotXDeg(52.0f - s * 14.0f)); sr(BoneId::CalfR, kCf);
        sr(BoneId::UpperArmL, kUaL); sr(BoneId::ForearmL, kFa); sr(BoneId::UpperArmR, kUaR); sr(BoneId::ForearmR, kFa);
    } else if (clip == AnimClipId::MeleeSwing) {
        static const Quat kUaL = RotXYZDeg(25.0f, -25.0f, 0.0f), kFaL = RotXDeg(65.0f);
        const float at = std::fabs(t);
        FastSinCos(Clamp01(at - std::floor(at)) * kPi, s, c);
        const float tw = -38.0f + s * 82.0f;
        sr(BoneId::Spine2, RotXYZDeg(-6.0f, 0.0f, tw * 0.45f)); sr(BoneId::Spine3, RotXYZDeg(-4.0f, 0.0f, tw * 0.55f));
        sr(BoneId::UpperArmR, RotXYZDeg(40.0f + s * 55.0f, 22.0f, tw * 0.6f)); sr(BoneId::ForearmR, RotXDeg(35.0f - s * 20.0f));
        sr(BoneId::UpperArmL, kUaL); sr(BoneId::ForearmL, kFaL);
    } else if (clip == AnimClipId::BowDraw) {
        const float d = Clamp01(t);
        sr(BoneId::Spine2, RotZDeg(-22.0f * d)); sr(BoneId::Spine3, RotZDeg(-18.0f * d)); sr(BoneId::Head, RotZDeg(35.0f * d));
        sr(BoneId::UpperArmL, RotXYZDeg(82.0f * d, -12.0f, 15.0f * d)); sr(BoneId::ForearmL, RotXDeg(8.0f * d));
        sr(BoneId::UpperArmR, RotXYZDeg(76.0f * d, 35.0f * d, -40.0f * d)); sr(BoneId::ForearmR, RotXDeg(98.0f * d));
    }
    return mask;
}

inline uint32_t EvalClipFast(AnimClipId clip, float phaseSec, std::array<BoneTransform, kHumanoidBoneCount>& out) noexcept {
    const auto& rig = RawSkeletonAnimEngine::HumanoidRig();
    const float t = SafeFloat(phaseSec, 0.0f);
    for (size_t i = 0u; i < kHumanoidBoneCount; ++i) { out[i].pos = rig[i].restLocalOffset; out[i].rot = {0.0f, 0.0f, 0.0f, 1.0f}; }
    return (static_cast<uint8_t>(clip) <= 2u) ? EvalLocoClipFast(clip, t, out) : EvalActionClipFast(clip, t, out);
}

inline uint32_t EvalBlendFast(const AnimBlendParams& params, std::array<BoneTransform, kHumanoidBoneCount>& outLocal) noexcept {
    const float alpha = Clamp01(SafeFloat(params.blendAlpha, 0.0f));
    uint32_t mask = 0u;
    if (alpha <= 1.0e-5f) {
        mask = EvalClipFast(params.primaryClip, params.phaseSec, outLocal);
    } else if (alpha >= 1.0f - 1.0e-5f) {
        mask = EvalClipFast(params.secondaryClip, params.phaseSec, outLocal);
    } else {
        std::array<BoneTransform, kHumanoidBoneCount> poseB{};
        const uint32_t mA = EvalClipFast(params.primaryClip, params.phaseSec, outLocal);
        const uint32_t mB = EvalClipFast(params.secondaryClip, params.phaseSec, poseB);
        mask = mA | mB;
        outLocal[0].pos.z = Lerp(outLocal[0].pos.z, poseB[0].pos.z, alpha);
        for (uint32_t m = mask; m != 0u; m &= (m - 1u)) {
            const uint32_t i = static_cast<uint32_t>(std::countr_zero(m));
            outLocal[i].rot = FastUnitSlerp(outLocal[i].rot, poseB[i].rot, alpha);
        }
    }
    const float addW = Clamp01(SafeFloat(params.upperBodyAdditiveWeight, 0.0f));
    if (addW > 1.0e-4f) {
        struct OvCache { AnimClipId clip = AnimClipId::Count; float phase = -1.0e30f; float w = -1.0f; uint32_t m = 0u; std::array<Quat, kHumanoidBoneCount> dq{}; };
        thread_local OvCache tls;
        const float upPhase = SafeFloat(params.upperBodyPhaseSec, 0.0f);
        if (tls.clip != params.upperBodyClip || tls.phase != upPhase || tls.w != addW) {
            std::array<BoneTransform, kHumanoidBoneCount> ov{};
            tls.m = EvalClipFast(params.upperBodyClip, upPhase, ov) & kUpperBodyMask;
            tls.clip = params.upperBodyClip; tls.phase = upPhase; tls.w = addW;
            for (uint32_t m = tls.m; m != 0u; m &= (m - 1u)) {
                const uint32_t i = static_cast<uint32_t>(std::countr_zero(m));
                tls.dq[i] = FastUnitSlerp({0.0f, 0.0f, 0.0f, 1.0f}, ov[i].rot, addW);
            }
        }
        for (uint32_t m = tls.m; m != 0u; m &= (m - 1u)) {
            const uint32_t i = static_cast<uint32_t>(std::countr_zero(m));
            outLocal[i].rot = ((mask >> i) & 1u) ? FastMulUnit(outLocal[i].rot, tls.dq[i]) : tls.dq[i];
            mask |= (1u << i);
        }
    }
    return mask;
}

} // namespace raw::worldgen::detail
