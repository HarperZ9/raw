#pragma once
// rt_havok_step.h: Single-source-of-truth deterministic Havok physics step governor
// preventing >60 FPS cell-entry clutter explosions on Creation Engine 1.
// Shared between raw_engine.dll (rt_settings.cpp) and ce_runtime_check.
// Original work, MIT.

#include <cstdint>

namespace raw::rt {

constexpr uint32_t kCellStabilizeFrames = 120u;
constexpr double   kMinHavokDt          = 1.0 / 360.0;  // 0.002778s (360 FPS floor)
constexpr double   kMaxHavokDt          = 1.0 / 60.0;   // 0.016667s strict 60 Hz ceiling
constexpr double   kStabilizeMaxDt      = 1.0 / 120.0;  // 0.008333s cell-entry / post-load stabilization cap

inline void ComputeHavokPhysicsStep(double rawDt, double& emaDt, uint32_t& stabilizeFrames,
                                    float& outMaxTime, float& outMaxTimeComplex,
                                    uint32_t& outMaxSteps, uint32_t& outMaxStepsComplex) {
    // Loading pauses, alt-tab stalls, or cell-load hitches (>160ms) trigger a fresh stabilization window
    // so newly spawned overlapping clutter cannot accumulate stacked Baumgarte penetration impulses.
    if (rawDt > 0.16) {
        stabilizeFrames = kCellStabilizeFrames;
        emaDt = kStabilizeMaxDt;
    } else if (rawDt > 0.0004) {
        const double clampedDt = rawDt < kMinHavokDt ? kMinHavokDt : (rawDt > kMaxHavokDt ? kMaxHavokDt : rawDt);
        // Asymmetric EMA: drop fast when framerate climbs (prevents overshooting fMaxTime at >60 FPS),
        // rise gently when framerate dips so one hitch never launches loose clutter across a room.
        const double alpha = (clampedDt < emaDt) ? 0.55 : 0.15;
        emaDt = emaDt * (1.0 - alpha) + clampedDt * alpha;
    }

    if (emaDt < kMinHavokDt) emaDt = kMinHavokDt;
    if (emaDt > kMaxHavokDt) emaDt = kMaxHavokDt;

    if (stabilizeFrames > 0u) {
        --stabilizeFrames;
        const double mt = emaDt < kStabilizeMaxDt ? emaDt : kStabilizeMaxDt;
        outMaxTime = static_cast<float>(mt);
        const double mtc = mt * 1.5;
        outMaxTimeComplex = static_cast<float>(mtc > kMaxHavokDt ? kMaxHavokDt : mtc);
        outMaxSteps = 1u;
        outMaxStepsComplex = 1u;
        return;
    }

    outMaxTime = static_cast<float>(emaDt);
    const double mtc = emaDt * 1.5;
    outMaxTimeComplex = static_cast<float>(mtc < 0.005556 ? 0.005556 : (mtc > 0.025 ? 0.025 : mtc));
    outMaxSteps = 4u;
    outMaxStepsComplex = 4u;
}

}  // namespace raw::rt
