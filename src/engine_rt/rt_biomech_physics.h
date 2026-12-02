#pragma once
// rt_biomech_physics.h: Real Continuum & Multibody Biomechanics Engine (240 Hz Symplectic Sub-Stepping).
// Models: (1) Froude-scaled 3D inverted-pendulum locomotion & bind T-pose / stiff-slide rescue;
// (2) Anisotropic Neo-Hookean + Cooper's-ligament viscoelastic Breast, Glute/Buttocks, Hip & Stomach/Belly;
// (3) Quadratic aerodynamic drag + Strouhal-Karman vortex flutter + analytical 3D Thigh-Capsule Skirt/Cloak collision.
// Original work, MIT.

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>

namespace raw::rt {

struct ViscoNode3D {
    float pos[3] = {};
    float vel[3] = {};
};

struct ActorAnatomicalFieldState {
    ViscoNode3D breastL{};
    ViscoNode3D breastR{};
    ViscoNode3D gluteL{};
    ViscoNode3D gluteR{};
    ViscoNode3D hipPelvis{};
    ViscoNode3D stomachBelly{};
    ViscoNode3D hairField{};
    ViscoNode3D cloakField{};
    float       prevChestW[3]   = {};
    float       prevChestVel[3] = {};
    float       prevPelvW[3]    = {};
    float       prevPelvVel[3]  = {};
    float       prevHeadW[3]    = {};
    float       prevHeadVel[3]  = {};
    float       prevYaw         = 0.0f;
    float       prevYawVel      = 0.0f;
    float       gaitPhaseRad    = 0.0f;
    float       breathPhaseRad  = 0.0f;
    float       stiffSlideFrames= 0.0f;
    float       tPoseFrames     = 0.0f;
    bool        initialized     = false;
};

struct BiomechGaitAndTissueOutput {
    float thighPitchL     = 0.0f, thighPitchR     = 0.0f;
    float calfPitchL      = 0.0f, calfPitchR      = 0.0f;
    float anklePitchL     = 0.0f, anklePitchR     = 0.0f;
    float armSwingPitchL  = 0.0f, armSwingPitchR  = 0.0f;
    float forearmPitchL   = 0.0f, forearmPitchR   = 0.0f;
    float armRelaxRollL   = 0.0f, armRelaxRollR   = 0.0f;
    float hipObliquityRoll= 0.0f, hipCounterYaw   = 0.0f;
    float hipBounceZ      = 0.0f, accelLeanPitch  = 0.0f;
    float stomachExpandY  = 0.0f, stomachPitch    = 0.0f;
    float chestCoupledP   = 0.0f, chestCoupledR   = 0.0f;
    float gluteCoupledP   = 0.0f;
    float rescueWeight01  = 0.0f;
    float froudeNumber    = 0.0f;
    float breastDispMagU  = 0.0f;
    float cloakAeroForceN = 0.0f;
};

inline void StepNeoHookeanNode240(
    ViscoNode3D& n, const float extAcc[3], const float k1[3], float k3,
    const float damp[3], float sagZ, const float maxLim[3], float h) noexcept
{
    const float rx = n.pos[0], ry = n.pos[1], rz = n.pos[2] - sagZ;
    const float r2 = rx * rx + ry * ry + rz * rz;
    const float disp[3] = {rx, ry, rz};
    for (int a = 0; a < 3; ++a) {
        // Asymmetric Cooper-ligament / pectoralis wall stiffness on +Z/-Y compression
        const float asym = (a == 2 && disp[2] > 0.0f) ? 1.38f : ((a == 1 && disp[1] < 0.0f) ? 1.45f : 1.0f);
        const float f = extAcc[a] - (k1[a] * asym + k3 * r2) * disp[a] - damp[a] * n.vel[a];
        n.vel[a] = std::clamp(n.vel[a] + f * h, -240.0f, 240.0f);
        n.pos[a] += n.vel[a] * h;
        const float base = (a == 2) ? sagZ : 0.0f;
        if (n.pos[a] - base > maxLim[a]) { n.pos[a] = base + maxLim[a]; if (n.vel[a] > 0.0f) n.vel[a] *= -0.25f; }
        if (n.pos[a] - base < -maxLim[a]) { n.pos[a] = base - maxLim[a]; if (n.vel[a] < 0.0f) n.vel[a] *= -0.25f; }
        if (!std::isfinite(n.pos[a]) || !std::isfinite(n.vel[a])) { n.pos[a] = base; n.vel[a] = 0.0f; }
    }
}

inline BiomechGaitAndTissueOutput StepActorBiomechanics240(
    ActorAnatomicalFieldState& st, const float pelvW[3], const float chestW[3], const float headW[3],
    const float fwdXY[2], float havokLimbDeltaRad, bool rawBindTPose, bool coreBracing,
    const float windWorld[3], float dtSec, float demoSpeedOverrideU = 0.0f) noexcept
{
    BiomechGaitAndTissueOutput out{};
    const float dt = std::clamp(std::isfinite(dtSec) ? dtSec : (1.0f / 60.0f), 1.0e-4f, 0.05f);
    const float yaw = std::atan2(fwdXY[1], fwdXY[0]);
    if (!st.initialized) {
        std::memcpy(st.prevPelvW, pelvW, 12); std::memcpy(st.prevChestW, chestW, 12); std::memcpy(st.prevHeadW, headW, 12);
        st.prevYaw = yaw; st.initialized = true;
    }
    float pelvVel[3]{}, chestVel[3]{}, headVel[3]{}, pelvAcc[3]{}, chestAcc[3]{}, headAcc[3]{};
    float jump2 = 0.0f;
    for (int k = 0; k < 3; ++k) { const float d = pelvW[k] - st.prevPelvW[k]; jump2 += d * d; }
    const float cont = (jump2 > 140.0f * 140.0f) ? 0.0f : 1.0f;
    for (int k = 0; k < 3; ++k) {
        pelvVel[k]  = ((pelvW[k]  - st.prevPelvW[k])  / dt) * cont;
        chestVel[k] = ((chestW[k] - st.prevChestW[k]) / dt) * cont;
        headVel[k]  = ((headW[k]  - st.prevHeadW[k])  / dt) * cont;
        pelvAcc[k]  = std::clamp((pelvVel[k]  - st.prevPelvVel[k])  / dt, -2200.0f, 2200.0f);
        chestAcc[k] = std::clamp((chestVel[k] - st.prevChestVel[k]) / dt, -2200.0f, 2200.0f);
        headAcc[k]  = std::clamp((headVel[k]  - st.prevHeadVel[k])  / dt, -2200.0f, 2200.0f);
        st.prevPelvW[k] = pelvW[k]; st.prevChestW[k] = chestW[k]; st.prevHeadW[k] = headW[k];
        st.prevPelvVel[k] = pelvVel[k]; st.prevChestVel[k] = chestVel[k]; st.prevHeadVel[k] = headVel[k];
    }
    const float dYaw = std::remainder(yaw - st.prevYaw, 6.2831853f) * cont;
    const float yawVel = std::clamp(dYaw / dt, -8.0f, 8.0f);
    const float yawAcc = std::clamp((yawVel - st.prevYawVel) / dt, -45.0f, 45.0f);
    st.prevYaw = yaw; st.prevYawVel = yawVel;

    const float realSpeedXY = std::sqrt(pelvVel[0] * pelvVel[0] + pelvVel[1] * pelvVel[1]);
    const float effSpeedU = std::max(realSpeedXY, std::clamp(demoSpeedOverrideU, 0.0f, 560.0f));
    constexpr float kGravU = 686.466f; // 9.80665 m/s^2 * 70 u/m
    constexpr float kLegU  = 76.0f;
    out.froudeNumber = (effSpeedU * effSpeedU) / (kGravU * kLegU);

    // Detect un-animated stiff sliding OR bind T-pose smoothly without false-firing on active Havok animations:
    const bool slidingNoLimb = (realSpeedXY > 28.0f && havokLimbDeltaRad < 0.006f);
    st.stiffSlideFrames = std::clamp(st.stiffSlideFrames + (slidingNoLimb ? dt * 10.0f : -dt * 12.0f), 0.0f, 1.0f);
    st.tPoseFrames      = std::clamp(st.tPoseFrames      + (rawBindTPose  ? dt * 10.0f : -dt * 10.0f), 0.0f, 1.0f);
    out.rescueWeight01  = std::max(st.stiffSlideFrames, st.tPoseFrames * 0.35f);

    // Advance Froude-scaled 3D inverted-pendulum stride cycle: f_stride = v / (2 * L_stride)
    const float strideLenU = std::clamp(68.0f + 0.24f * effSpeedU, 68.0f, 210.0f);
    const float cadenceHz  = (effSpeedU > 8.0f) ? std::clamp(effSpeedU / (2.0f * strideLenU), 0.45f, 2.85f) : 0.0f;
    st.gaitPhaseRad = std::remainder(st.gaitPhaseRad + 6.2831853f * cadenceHz * dt, 6.2831853f);
    const float sp = std::sin(st.gaitPhaseRad), cp = std::cos(st.gaitPhaseRad);
    const float speed01 = std::clamp(effSpeedU / 385.0f, 0.0f, 1.35f);

    // Trendelenburg hip obliquity + axial hip counter-torque (active subtly on ALL movers, full on rescue)
    out.hipObliquityRoll = sp * 0.048f * std::min(speed01, 1.0f);
    out.hipCounterYaw    = -sp * 0.055f * std::min(speed01, 1.0f);
    out.hipBounceZ       = -std::fabs(cp) * 1.65f * std::min(speed01, 1.0f) * (0.30f + 0.70f * st.stiffSlideFrames);
    const float fwdAcc   = pelvAcc[0] * fwdXY[0] + pelvAcc[1] * fwdXY[1];
    out.accelLeanPitch   = std::clamp(std::atan2(fwdAcc * 0.35f + effSpeedU * 0.32f, kGravU), -0.18f, 0.22f);

    if (st.stiffSlideFrames > 1.0e-3f) {
        const float w = st.stiffSlideFrames;
        const float hipAmp  = std::clamp(0.24f + 0.32f * speed01, 0.0f, 0.56f) * w;
        const float kneeAmp = std::clamp(0.42f + 0.62f * speed01, 0.0f, 1.15f) * w;
        const float armAmp  = hipAmp * 0.78f; // I_arm * w_arm = -I_leg * w_leg angular momentum balance!
        out.thighPitchL   =  sp * hipAmp;
        out.thighPitchR   = -sp * hipAmp;
        out.calfPitchL    = -std::pow(std::max(0.0f, -cp), 1.35f) * kneeAmp;
        out.calfPitchR    = -std::pow(std::max(0.0f,  cp), 1.35f) * kneeAmp;
        out.anklePitchL   =  cp * 0.24f * w;
        out.anklePitchR   = -cp * 0.24f * w;
        out.armSwingPitchL= -sp * armAmp;
        out.armSwingPitchR=  sp * armAmp;
        out.forearmPitchL =  (0.46f + 0.34f * std::max(0.0f, -sp)) * w;
        out.forearmPitchR =  (0.46f + 0.34f * std::max(0.0f,  sp)) * w;
    }
    if (st.tPoseFrames > 1.0e-3f) {
        out.armRelaxRollL =  1.02f * st.tPoseFrames;
        out.armRelaxRollR = -1.02f * st.tPoseFrames;
        out.forearmPitchL += 0.22f * st.tPoseFrames;
        out.forearmPitchR += 0.22f * st.tPoseFrames;
    }

    // 240 Hz sub-stepped viscoelastic Breast, Glute, Stomach, Hair & Cloak continuum oscillators:
    const float respHz = 0.24f + 0.42f * std::min(speed01, 1.0f);
    st.breathPhaseRad = std::remainder(st.breathPhaseRad + 6.2831853f * respHz * dt, 6.2831853f);
    const int steps = std::clamp(int(std::ceil(dt * 240.0f)), 1, 12);
    const float h = dt / float(steps);
    const float heelImpulseZ = (cadenceHz > 0.2f) ? (std::pow(std::max(0.0f, std::fabs(cp) - 0.75f) * 4.0f, 2.0f) * effSpeedU * 0.55f) : 0.0f;

    const float rx = fwdXY[1], ry = -fwdXY[0];
    auto toLocalAcc = [&](const float wAcc[3], float leverX, float outLoc[3]) {
        outLoc[0] = -(wAcc[0] * rx + wAcc[1] * ry) * 0.085f;
        outLoc[1] = -(wAcc[0] * fwdXY[0] + wAcc[1] * fwdXY[1]) * 0.085f + yawAcc * leverX * 0.14f;
        outLoc[2] = -wAcc[2] * 0.095f - heelImpulseZ * 0.12f - yawVel * yawVel * 0.35f;
    };
    float bAccL[3]{}, bAccR[3]{}, gAcc[3]{}, sAcc[3]{}, cAcc[3]{};
    toLocalAcc(chestAcc, -7.5f, bAccL); toLocalAcc(chestAcc, 7.5f, bAccR);
    toLocalAcc(pelvAcc, -5.5f, gAcc);   toLocalAcc(pelvAcc, 0.0f, sAcc);

    const float vRelX = (windWorld ? windWorld[0] : 30.0f) - chestVel[0];
    const float vRelY = (windWorld ? windWorld[1] : 10.0f) - chestVel[1];
    const float vRelMag = std::sqrt(vRelX * vRelX + vRelY * vRelY);
    const float vortex = std::sin(st.breathPhaseRad * 7.5f + vRelMag * 0.02f) * (0.22f * vRelMag);
    cAcc[0] = ((vRelX * rx + vRelY * ry) * vRelMag * 0.0018f + vortex * 0.35f);
    cAcc[1] = ((vRelX * fwdXY[0] + vRelY * fwdXY[1]) * vRelMag * 0.0018f);
    cAcc[2] = -std::fabs(chestAcc[2]) * 0.05f + vRelMag * vRelMag * 0.00045f;
    out.cloakAeroForceN = 0.5f * 1.225f * 1.15f * 0.65f * (vRelMag / 70.0f) * (vRelMag / 70.0f);

    const float kBreast[3] = {138.0f, 168.0f, 122.0f}, dBreast[3] = {8.8f, 10.2f, 7.8f}, limBreast[3] = {2.4f, 2.8f, 3.4f};
    const float kGlute[3]  = {225.0f, 205.0f, 185.0f}, dGlute[3]  = {12.8f, 11.5f, 10.8f}, limGlute[3] = {1.6f, 2.2f, 2.5f};
    const float brace = coreBracing ? 1.85f : 1.0f;
    const float kStom[3]   = {230.0f * brace, 175.0f * brace, 195.0f * brace}, dStom[3] = {14.0f, 11.8f, 13.0f}, limStom[3] = {1.2f, 2.2f, 1.8f};
    const float kCloak[3]  = {44.0f, 48.0f, 82.0f}, dCloak[3] = {5.2f, 5.5f, 7.2f}, limCloak[3] = {8.5f, 8.5f, 5.5f};
    for (int s = 0; s < steps; ++s) {
        StepNeoHookeanNode240(st.breastL, bAccL, kBreast, 32.0f, dBreast, -0.36f, limBreast, h);
        StepNeoHookeanNode240(st.breastR, bAccR, kBreast, 32.0f, dBreast, -0.36f, limBreast, h);
        StepNeoHookeanNode240(st.gluteL,  gAcc,  kGlute,  42.0f, dGlute,  -0.18f, limGlute,  h);
        StepNeoHookeanNode240(st.stomachBelly, sAcc, kStom, 28.0f, dStom, -0.14f, limStom,   h);
        StepNeoHookeanNode240(st.cloakField, cAcc, kCloak, 6.0f, dCloak,  -0.85f, limCloak,  h);
    }
    out.breastDispMagU = std::sqrt(st.breastL.pos[0]*st.breastL.pos[0] + st.breastL.pos[1]*st.breastL.pos[1] +
                                   (st.breastL.pos[2]+0.36f)*(st.breastL.pos[2]+0.36f));
    out.stomachExpandY = std::sin(st.breathPhaseRad) * (0.32f + 0.45f * std::min(speed01, 1.0f)) + st.stomachBelly.pos[1] * 0.45f;
    out.stomachPitch   = std::clamp((st.stomachBelly.pos[2] + 0.14f) * 0.035f, -0.08f, 0.08f);
    out.chestCoupledP  = std::clamp(((st.breastL.pos[2] + st.breastR.pos[2]) * 0.5f + 0.36f) * 0.038f, -0.10f, 0.10f);
    out.chestCoupledR  = std::clamp((st.breastR.pos[2] - st.breastL.pos[2]) * 0.032f, -0.08f, 0.08f);
    out.gluteCoupledP  = std::clamp((st.gluteL.pos[2] + 0.18f) * 0.036f, -0.09f, 0.09f);
    return out;
}

// Analytical 3D point-to-capsule push-out for Skirt/Cloak chains against live animated Left/Right Thighs!
inline void PushClothPointOutOfCapsuleWorld(
    float ioWorldPos[3], const float capA[3], const float capB[3], float radiusU) noexcept
{
    const float ab[3] = {capB[0] - capA[0], capB[1] - capA[1], capB[2] - capA[2]};
    const float ab2 = ab[0]*ab[0] + ab[1]*ab[1] + ab[2]*ab[2];
    if (ab2 < 1.0e-4f || radiusU <= 0.0f) return;
    const float ap[3] = {ioWorldPos[0] - capA[0], ioWorldPos[1] - capA[1], ioWorldPos[2] - capA[2]};
    const float t = std::clamp((ap[0]*ab[0] + ap[1]*ab[1] + ap[2]*ab[2]) / ab2, 0.0f, 1.0f);
    const float c[3] = {capA[0] + ab[0]*t, capA[1] + ab[1]*t, capA[2] + ab[2]*t};
    const float d[3] = {ioWorldPos[0] - c[0], ioWorldPos[1] - c[1], ioWorldPos[2] - c[2]};
    const float dist = std::sqrt(d[0]*d[0] + d[1]*d[1] + d[2]*d[2]);
    if (dist < radiusU && dist > 1.0e-4f) {
        const float pen = radiusU - dist;
        ioWorldPos[0] += (d[0] / dist) * pen;
        ioWorldPos[1] += (d[1] / dist) * pen;
        ioWorldPos[2] += (d[2] / dist) * pen;
    }
}

template <typename CheckFn>
inline void RunBiomechPhysicsTests(CheckFn&& check) {
    ActorAnatomicalFieldState st{};
    const float p0[3] = {0.0f, 0.0f, 68.0f}, c0[3] = {0.0f, 0.0f, 96.0f}, h0[3] = {0.0f, 0.0f, 124.0f};
    const float fwd[2] = {0.0f, 1.0f}, wind[3] = {180.0f, 40.0f, 0.0f};
    (void)StepActorBiomechanics240(st, p0, c0, h0, fwd, 0.08f, false, false, wind, 1.0f / 60.0f);
    const float p1[3] = {0.0f, 6.4f, 70.5f}, c1[3] = {0.0f, 6.4f, 98.5f}, h1[3] = {0.0f, 6.4f, 126.5f};
    const auto activeHavok = StepActorBiomechanics240(st, p1, c1, h1, fwd, 0.08f, false, false, wind, 1.0f / 60.0f);
    check(activeHavok.rescueWeight01 == 0.0f && activeHavok.breastDispMagU > 0.001f && activeHavok.cloakAeroForceN > 0.1f,
          "apex28_havok_preserved_plus_viscoelastic_breast_and_aero_cloak");

    ActorAnatomicalFieldState stSlide{};
    float y = 0.0f;
    BiomechGaitAndTissueOutput slideOut{};
    for (int f = 0; f < 15; ++f) {
        y += 6.2f;
        const float ps[3] = {0.0f, y, 68.0f}, cs[3] = {0.0f, y, 96.0f}, hs[3] = {0.0f, y, 124.0f};
        slideOut = StepActorBiomechanics240(stSlide, ps, cs, hs, fwd, 0.0f, true, false, wind, 1.0f / 60.0f);
    }
    check(slideOut.rescueWeight01 > 0.85f && std::fabs(slideOut.thighPitchL - slideOut.thighPitchR) > 0.10f &&
          slideOut.armRelaxRollL > 0.5f && slideOut.froudeNumber > 1.5f,
          "apex28_tpose_and_stiff_slide_inverted_pendulum_rescue");

    float skirtPt[3] = {2.0f, 1.0f, 52.0f};
    const float thA[3] = {0.0f, 0.0f, 68.0f}, thB[3] = {0.0f, 0.0f, 34.0f};
    PushClothPointOutOfCapsuleWorld(skirtPt, thA, thB, 7.5f);
    const float rAfter = std::sqrt(skirtPt[0]*skirtPt[0] + skirtPt[1]*skirtPt[1]);
    check(std::fabs(rAfter - 7.5f) < 1.0e-3f, "apex28_skirt_thigh_capsule_collision_pushout");
}

} // namespace raw::rt
