#pragma once
// rt_gui_bridge.h: Live Creation Engine & raw_engine.dll C ABI bridge for the in-game RAW Studio GUI.
// Enables ENB-style real-time editing of Skyrim's INISettings, Calendar GameHour/TimeScale, PlayerCamera FOV,
// and all live raw_engine.dll gameplay, physics, survival, audio, and PI frame-governor parameters.
// Original work, MIT.

#include "rt_live_config.h"

#include <cstdint>
#include <string>
#include <vector>

namespace raw::rt {

struct Image;
struct RefTarget;

enum class GuiEngineVar : uint32_t {
    GameHour               = 0u,
    TimeScale              = 1u,
    WorldFov               = 2u,
    FirstPersonFov         = 3u,
    ShadowDistance         = 4u,
    InteriorShadowDistance = 5u,
    ShadowBiasScale        = 6u,
    NearDistance           = 7u,
    GrassFadeDistance      = 8u,
    LodFadeObjects         = 9u,
    LodFadeActors          = 10u,
    LightLodStartFade      = 11u,
    MaxSkinnedTrees        = 12u,
    MaxParticles           = 13u,
    DynamicGovernor        = 14u,
    TargetFps              = 15u,
    ParryWindowMs          = 16u,
    DodgeEnabled           = 17u,
    DodgeIFrameMs          = 18u,
    DodgeStaminaCost       = 19u,
    CoyoteTimeMs           = 20u,
    JumpBufferMs           = 21u,
    HitstopEnabled         = 22u,
    HitstopScale           = 23u,
    TacticalSquadAi        = 24u,
    SkeletonXpbdEnabled    = 25u,
    XpbdWindScale          = 26u,
    FovBreathEnabled       = 27u,
    FovBreathScale         = 28u,
    LivingEconomyEnabled   = 29u,
    WeatherStealthEnabled  = 30u,
    ThermalSurvivalEnabled = 31u,
    LiveAudioAmbience      = 32u,
    LiveAudioGain          = 33u,
    Count                  = 34u,
};

struct RawGuiEngineVars {
    float    gameHour               = 12.0f;
    float    timeScale              = 20.0f;
    float    worldFov               = 85.0f;
    float    firstPersonFov         = 85.0f;
    float    shadowDistance         = 6000.0f;
    float    interiorShadowDistance = 4500.0f;
    float    shadowBiasScale        = 0.18f;
    float    nearDistance           = 15.0f;
    float    grassFadeDistance      = 11000.0f;
    float    lodFadeObjects         = 15.0f;
    float    lodFadeActors          = 15.0f;
    float    lightLodStartFade      = 18000.0f;
    float    maxSkinnedTrees        = 256.0f;
    float    maxParticles           = 4096.0f;
    float    targetFps              = 60.0f;
    float    parryWindowMs          = 220.0f;
    float    dodgeIFrameMs          = 260.0f;
    float    dodgeStaminaCost       = 18.0f;
    float    coyoteTimeMs           = 135.0f;
    float    jumpBufferMs           = 110.0f;
    float    hitstopScale           = 1.0f;
    float    xpbdWindScale          = 1.0f;
    float    fovBreathScale         = 1.0f;
    float    liveAudioGain          = 0.22f;
    uint8_t  dynamicGovernor        = 1u;
    uint8_t  dodgeEnabled           = 1u;
    uint8_t  hitstopEnabled         = 1u;
    uint8_t  tacticalSquadAi        = 1u;
    uint8_t  skeletonXpbdEnabled    = 1u;
    uint8_t  fovBreathEnabled       = 1u;
    uint8_t  livingEconomyEnabled   = 1u;
    uint8_t  weatherStealthEnabled  = 1u;
    uint8_t  thermalSurvivalEnabled = 1u;
    uint8_t  liveAudioAmbience      = 0u;
    uint8_t  activeStudioTier       = 3u;
    uint8_t  engineAttached         = 0u;
};

// Pure deterministic helpers (compiled in BOTH raw_engine.dll and ce_runtime_check).
bool ClampGuiEngineVar(GuiEngineVar id, float inVal, float& outClamped) noexcept;
bool ApplyGuiVarToState(GuiEngineVar id, float inVal, RawGuiEngineVars& ioVars, LiveEngineConfig& ioCfg) noexcept;
void ApplyStudioTierToState(int studioTier, RawGuiEngineVars& ioVars, LiveEngineConfig& ioCfg) noexcept;

void GuiBridgeBind(const Image* img, const std::vector<RefTarget>* refs, const std::string& iniPath);
int  RunGuiBridgeTests(void (*checkFn)(bool, const char*) = nullptr);

}  // namespace raw::rt

extern "C" __declspec(dllexport) int RAW_GuiGetEngineVars(raw::rt::RawGuiEngineVars* out);
extern "C" __declspec(dllexport) int RAW_GuiSetEngineVar(uint32_t varId, float value);
extern "C" __declspec(dllexport) int RAW_GuiApplyTierPreset(int studioTier);
extern "C" __declspec(dllexport) int RAW_GuiSaveEngineIni();
