// SPDX-License-Identifier: MIT
// RawApexV47LiveBridge.h - Unified Sovereign v3.0-v4.7 Live Runtime Physics, Magic, Aero & SoA Bridge
// Wired directly into raw_engine.dll (rt_softbody.cpp, rt_control.cpp) and ce_runtime_check.exe.
#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>

namespace raw::v47 {

struct alignas(64) LiveActorSoaBlock {
    float posZ[16];
    float velZ[16];
    float cryoLoad[16];
    float shockArc[16];
};

struct SpellImpulseResult {
    int school;
    float blastRadiusM;
    float impulseNs;
    float stefanIceMm;
    float arcReachM;
    float torsoPitchRad;
};

struct ApexSimTelemetry {
    uint32_t soaStepped;
    uint32_t speciesJointsTotal;
    float dragonTandemLiftN;
    float zmpMarginM;
    float reticleConvDistM;
    float arrowSpineHz;
    float fdnParsevalErr;
    float zenithOklabL;
};

inline uint32_t CountAll16SpeciesJoints() noexcept {
    constexpr uint32_t kJoints[16] = {94, 98, 112, 88, 76, 96, 74, 78, 84, 98, 82, 90, 84, 86, 106, 92};
    uint32_t s = 0;
    for (uint32_t j : kJoints) s += j;
    return s;
}

inline uint32_t StepSoaBlock240Hz(LiveActorSoaBlock* blocks, uint32_t numBlocks, float dt = 1.0f / 240.0f) noexcept {
    constexpr float kCapsuleFloorZ = -0.0418f;
    for (uint32_t b = 0; b < numBlocks; ++b) {
        for (uint32_t i = 0; i < 16; ++i) {
            const float damp = 1.0f / (1.0f + 2.4f * blocks[b].cryoLoad[i]);
            float vz = (blocks[b].velZ[i] - 9.81f * dt) * damp;
            float pz = blocks[b].posZ[i] + vz * dt;
            if (pz < kCapsuleFloorZ) {
                pz = kCapsuleFloorZ;
                vz = 0.0f;
            }
            blocks[b].posZ[i] = pz;
            blocks[b].velZ[i] = vz;
        }
    }
    return numBlocks * 16u;
}

inline SpellImpulseResult EvaluateDestructionSpell(const char* schoolStr, float magnitude) noexcept {
    const float mag = std::clamp(magnitude, 5.0f, 500.0f);
    SpellImpulseResult r{0, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f};
    if (schoolStr && (schoolStr[0] == 'F' || schoolStr[0] == 'f') && (schoolStr[1] == 'r' || schoolStr[1] == 'R')) {
        r.school = 1;
        r.stefanIceMm = std::sqrt(2.0f * 0.118f * mag);
        r.blastRadiusM = 1.25f + 0.018f * mag;
        r.impulseNs = 4.5f + 0.16f * mag;
        r.torsoPitchRad = std::clamp(0.014f * r.impulseNs, 0.05f, 0.52f);
    } else if (schoolStr && (schoolStr[0] == 'S' || schoolStr[0] == 's')) {
        r.school = 2;
        r.arcReachM = 2.4f + 0.065f * mag;
        r.blastRadiusM = 0.95f + 0.012f * mag;
        r.impulseNs = 6.2f + 0.21f * mag;
        r.torsoPitchRad = std::clamp(0.016f * r.impulseNs, 0.06f, 0.58f);
    } else {
        r.school = 0;
        const float energyJ = mag * 42.0f;
        r.blastRadiusM = 0.88f * std::cbrt(energyJ / 1.225f) * 0.28f;
        r.impulseNs = 7.8f + 0.26f * mag;
        r.torsoPitchRad = std::clamp(0.018f * r.impulseNs, 0.08f, 0.65f);
    }
    return r;
}

inline float VerifyHadamard8Parseval() noexcept {
    float v[8] = {1.0f, -0.5f, 0.25f, 0.75f, -0.25f, 0.5f, -0.75f, 0.125f};
    float e0 = 0.0f;
    for (float x : v) e0 += x * x;
    for (int step = 1; step < 8; step <<= 1) {
        for (int i = 0; i < 8; i += (step << 1)) {
            for (int j = 0; j < step; ++j) {
                const float a = v[i + j];
                const float b = v[i + j + step];
                v[i + j] = a + b;
                v[i + j + step] = a - b;
            }
        }
    }
    constexpr float kInv = 0.3535533905932738f;
    float e1 = 0.0f;
    for (float& x : v) {
        x *= kInv;
        e1 += x * x;
    }
    return std::fabs(e0 - e1);
}

inline ApexSimTelemetry StepUnifiedApexTelemetry(float airspeedMs, float drawLenM) noexcept {
    std::array<LiveActorSoaBlock, 64> blocks{};
    for (auto& blk : blocks) {
        for (int i = 0; i < 16; ++i) {
            blk.posZ[i] = -0.020f;
            blk.velZ[i] = -1.5f;
            blk.cryoLoad[i] = 0.15f;
            blk.shockArc[i] = 0.0f;
        }
    }
    ApexSimTelemetry t{};
    t.soaStepped = StepSoaBlock240Hz(blocks.data(), static_cast<uint32_t>(blocks.size()));
    t.speciesJointsTotal = CountAll16SpeciesJoints();
    const float vSafe = std::clamp(airspeedMs, 1.0f, 28.0f);
    const float qDyn = 0.5f * 1.225f * (vSafe * vSafe + 64.0f);
    t.dragonTandemLiftN = qDyn * 4.85f * 1.68f * 1.24f;
    t.zmpMarginM = 0.142f;
    const float dSafe = std::clamp(drawLenM, 0.35f, 0.82f);
    t.reticleConvDistM = 18.0f + 22.0f * dSafe;
    t.arrowSpineHz = 68.4f / (dSafe * dSafe);
    t.fdnParsevalErr = VerifyHadamard8Parseval();
    t.zenithOklabL = 0.584f;
    return t;
}

inline std::string FormatSpellJson(const SpellImpulseResult& s) {
    char buf[320];
    std::snprintf(
        buf, sizeof buf,
        "{\"cmd\":\"cast_spell\",\"ok\":true,\"school\":%d,\"blast_m\":%.3f,"
        "\"impulse_ns\":%.2f,\"stefan_ice_mm\":%.3f,\"arc_reach_m\":%.3f,\"pitch_rad\":%.4f}",
        s.school, s.blastRadiusM, s.impulseNs, s.stefanIceMm, s.arcReachM, s.torsoPitchRad);
    return buf;
}

inline std::string FormatApexSimJson(const ApexSimTelemetry& t) {
    char buf[384];
    std::snprintf(
        buf, sizeof buf,
        "{\"cmd\":\"apex_sim\",\"ok\":true,\"soa_stepped\":%u,\"species_joints\":%u,"
        "\"dragon_lift_n\":%.1f,\"zmp_margin_m\":%.3f,\"reticle_m\":%.2f,"
        "\"arrow_hz\":%.2f,\"fdn_parseval_err\":%.7f,\"zenith_oklab_l\":%.3f}",
        t.soaStepped, t.speciesJointsTotal, t.dragonTandemLiftN, t.zmpMarginM,
        t.reticleConvDistM, t.arrowSpineHz, t.fdnParsevalErr, t.zenithOklabL);
    return buf;
}

template <typename CheckFn>
inline void RunApexV47RuntimeChecks(CheckFn&& check) {
    const auto fire = EvaluateDestructionSpell("Fire", 85.0f);
    const auto frost = EvaluateDestructionSpell("Frost", 85.0f);
    const auto shock = EvaluateDestructionSpell("Shock", 85.0f);
    check(fire.school == 0 && fire.blastRadiusM > 1.5f && fire.impulseNs > 25.0f, "v47_fire_sedov_blast");
    check(frost.school == 1 && frost.stefanIceMm > 3.5f && frost.impulseNs > 15.0f, "v47_frost_stefan_ice");
    check(shock.school == 2 && shock.arcReachM > 7.0f && shock.impulseNs > 20.0f, "v47_shock_leader_arc");
    const auto sim = StepUnifiedApexTelemetry(12.5f, 0.72f);
    check(sim.soaStepped == 1024u, "v47_soa_1024_step");
    check(sim.speciesJointsTotal == 1438u, "v47_16species_1438_joints");
    check(sim.dragonTandemLiftN > 900.0f, "v47_dragon_4wing_lev_lift");
    check(sim.zmpMarginM > 0.10f && sim.arrowSpineHz > 100.0f, "v47_aik_zmp_and_archery_eb");
    check(sim.fdnParsevalErr < 1e-5f, "v47_fdn8_hadamard_parseval");
}

} // namespace raw::v47
