#pragma once
// rt_euphoria_swarm.h: RAGE Euphoria-Class Reactive Counterbalance + Swarm Distance-Tiered
// Skeletal Instance Decoupler (aligned with raw_euphoria_swarm_ik.bld). Original work, MIT.
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace raw::rt {

enum class SwarmRigTier : uint8_t {
    FullHeroRig240Hz = 0, // < 2200u: Full 16-bone IK + Euphoria balance + 240 Hz XPBD
    MidCoreRig120Hz  = 1, // 2200..5200u: Core spine/leg IK + 120 Hz XPBD
    FarCrowdDecoupled = 2 // >= 5200u: Zero-CPU skeletal solve (GPU instanced pose)
};

inline SwarmRigTier SelectSwarmRigTier(const float camPos[3], const float actorPos[3], uint32_t rank) noexcept {
    if (rank == 0u) return SwarmRigTier::FullHeroRig240Hz;
    const float dx = actorPos[0] - camPos[0];
    const float dy = actorPos[1] - camPos[1];
    const float dz = actorPos[2] - camPos[2];
    const float d2 = dx * dx + dy * dy + dz * dz;
    if (!std::isfinite(d2) || d2 < 2200.0f * 2200.0f) return SwarmRigTier::FullHeroRig240Hz;
    if (d2 < 5200.0f * 5200.0f && rank <= 28u) return SwarmRigTier::MidCoreRig120Hz;
    return SwarmRigTier::FarCrowdDecoupled;
}

inline float EvalEuphoriaCounterbalanceRoll(float turnVelRadS, float speedU) noexcept {
    const float spd01 = std::clamp(speedU / 340.0f, 0.0f, 1.0f);
    return std::clamp(-turnVelRadS * (0.045f + 0.095f * spd01), -0.18f, 0.18f);
}

} // namespace raw::rt
