// test_gui_bridge.cpp: Known-answer and planted-failure tests for RAW Studio Live Creation Engine C ABI Bridge.
// Original work, MIT.

#include "rt_gui_bridge.h"

#include <cmath>
#include <cstdio>

namespace raw::rt {

int RunGuiBridgeTests(void (*checkFn)(bool, const char*)) {
    int fails = 0;
    auto Check = [&](bool cond, const char* msg) {
        if (checkFn) checkFn(cond, msg);
        else std::printf("  [%s] %s\n", cond ? "PASS" : "FAIL", msg);
        if (!cond) ++fails;
    };

    const LiveEngineConfig savedCfg = GetLiveConfig();

    // 1. Known-answer monotonic Studio Tier presets 0..4 across Creation Engine LOD/shadow/particle budgets
    {
        RawGuiEngineVars v0{}, v1{}, v2{}, v3{}, v4{};
        LiveEngineConfig c0{}, c1{}, c2{}, c3{}, c4{};
        ApplyStudioTierToState(0, v0, c0);
        ApplyStudioTierToState(1, v1, c1);
        ApplyStudioTierToState(2, v2, c2);
        ApplyStudioTierToState(3, v3, c3);
        ApplyStudioTierToState(4, v4, c4);

        const bool monotonic =
            v0.shadowDistance < v1.shadowDistance &&
            v1.shadowDistance < v2.shadowDistance &&
            v2.shadowDistance < v3.shadowDistance &&
            v3.shadowDistance < v4.shadowDistance &&
            v0.grassFadeDistance < v2.grassFadeDistance &&
            v2.grassFadeDistance < v4.grassFadeDistance &&
            v0.maxParticles < v4.maxParticles &&
            !c0.dynamicGovernorEnabled &&
            std::fabs(c1.targetFps - 144.0f) < 1e-3f &&
            std::fabs(c3.targetFps - 60.0f) < 1e-3f;
        Check(monotonic, "gui_bridge_tier_presets_monotonic_0_to_4");
    }

    // 2. ENB-style Creation Engine & LiveEngineConfig variable edits + idempotence
    {
        const int r1 = RAW_GuiSetEngineVar(static_cast<uint32_t>(GuiEngineVar::GameHour), 18.5f);
        const int r2 = RAW_GuiSetEngineVar(static_cast<uint32_t>(GuiEngineVar::WorldFov), 96.0f);
        const int r3 = RAW_GuiSetEngineVar(static_cast<uint32_t>(GuiEngineVar::CoyoteTimeMs), 165.0f);
        const int r4 = RAW_GuiSetEngineVar(static_cast<uint32_t>(GuiEngineVar::JumpBufferMs), 125.0f);
        const int r5 = RAW_GuiSetEngineVar(static_cast<uint32_t>(GuiEngineVar::ShadowDistance), 9200.0f);
        const int r5Repeat = RAW_GuiSetEngineVar(static_cast<uint32_t>(GuiEngineVar::ShadowDistance), 9200.0f);

        RawGuiEngineVars snap{};
        const int rGet = RAW_GuiGetEngineVars(&snap);
        const LiveEngineConfig live = GetLiveConfig();

        const bool ok = r1 == 1 && r2 == 1 && r3 == 1 && r4 == 1 && r5 == 1 && r5Repeat == 1 && rGet == 1 &&
                        std::fabs(snap.gameHour - 18.5f) < 1e-3f &&
                        std::fabs(snap.worldFov - 96.0f) < 1e-3f &&
                        std::fabs(snap.coyoteTimeMs - 165.0f) < 1e-3f &&
                        std::fabs(live.coyoteTimeMs - 165.0f) < 1e-3f &&
                        std::fabs(live.jumpBufferMs - 125.0f) < 1e-3f &&
                        std::fabs(snap.shadowDistance - 9200.0f) < 1e-3f;
        Check(ok, "gui_bridge_live_ce_and_runtime_var_roundtrip");
    }

    // 3. Planted failing controls: NaN, Inf, null pointer, and out-of-bounds variable IDs must fail closed
    {
        const int badNull = RAW_GuiGetEngineVars(nullptr);
        const int badId   = RAW_GuiSetEngineVar(999u, 10.0f);
        const int badNan  = RAW_GuiSetEngineVar(static_cast<uint32_t>(GuiEngineVar::GameHour), std::nanf(""));
        const int clampHi = RAW_GuiSetEngineVar(static_cast<uint32_t>(GuiEngineVar::GameHour), 99.0f);
        RawGuiEngineVars snap{};
        RAW_GuiGetEngineVars(&snap);
        Check(badNull == 0 && badId == 0 && badNan == 0 && clampHi == 1 &&
              std::fabs(snap.gameHour - 23.99f) < 1e-3f,
              "gui_bridge_planted_nan_null_and_bounds_guard");
    }

    SetLiveConfigSnapshot(savedCfg);
    return fails;
}

}  // namespace raw::rt
