// rt_gui_bridge.cpp: Live Creation Engine & raw_engine.dll C ABI bridge for RAW Studio GUI.
// Original work, MIT.
#include "rt_gui_bridge.h"

#include "rt_profile_presets.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <mutex>

#ifndef RAW_SIM_PURE_TEST
#include "rt_control.h"
#include "rt_view.h"
#endif

namespace raw::rt {
namespace {

std::mutex                 g_guiMu;
RawGuiEngineVars           g_shadowVars{};
const Image*               g_boundImg = nullptr;
const std::vector<RefTarget>* g_boundRefs = nullptr;
std::string                g_engineIniPath;

struct VarRange { float lo; float hi; };

constexpr VarRange RangeForVar(GuiEngineVar id) noexcept {
    switch (id) {
    case GuiEngineVar::GameHour:               return {0.0f, 23.99f};
    case GuiEngineVar::TimeScale:              return {0.0f, 120.0f};
    case GuiEngineVar::WorldFov:               return {50.0f, 125.0f};
    case GuiEngineVar::FirstPersonFov:         return {50.0f, 125.0f};
    case GuiEngineVar::ShadowDistance:         return {1500.0f, 16000.0f};
    case GuiEngineVar::InteriorShadowDistance: return {1500.0f, 8000.0f};
    case GuiEngineVar::ShadowBiasScale:        return {0.05f, 1.00f};
    case GuiEngineVar::NearDistance:           return {5.0f, 25.0f};
    case GuiEngineVar::GrassFadeDistance:      return {2000.0f, 18000.0f};
    case GuiEngineVar::LodFadeObjects:         return {4.0f, 30.0f};
    case GuiEngineVar::LodFadeActors:          return {4.0f, 30.0f};
    case GuiEngineVar::LightLodStartFade:      return {3500.0f, 28000.0f};
    case GuiEngineVar::MaxSkinnedTrees:        return {16.0f, 512.0f};
    case GuiEngineVar::MaxParticles:           return {500.0f, 8192.0f};
    case GuiEngineVar::TargetFps:              return {30.0f, 240.0f};
    case GuiEngineVar::ParryWindowMs:          return {60.0f, 450.0f};
    case GuiEngineVar::DodgeIFrameMs:          return {80.0f, 500.0f};
    case GuiEngineVar::DodgeStaminaCost:       return {0.0f, 60.0f};
    case GuiEngineVar::CoyoteTimeMs:           return {0.0f, 300.0f};
    case GuiEngineVar::JumpBufferMs:           return {0.0f, 250.0f};
    case GuiEngineVar::HitstopScale:           return {0.0f, 2.0f};
    case GuiEngineVar::XpbdWindScale:          return {0.0f, 3.0f};
    case GuiEngineVar::FovBreathScale:         return {0.0f, 2.5f};
    case GuiEngineVar::LiveAudioGain:          return {0.0f, 0.50f};
    default:                                   return {0.0f, 1.0f};
    }
}

void SyncVarsFromLiveConfig(const LiveEngineConfig& c, RawGuiEngineVars& v) noexcept {
    v.dynamicGovernor        = c.dynamicGovernorEnabled ? 1u : 0u;
    v.targetFps              = c.targetFps;
    v.parryWindowMs          = c.parryWindowMs;
    v.dodgeEnabled           = c.dodgeIFramesEnabled ? 1u : 0u;
    v.dodgeIFrameMs          = c.dodgeIFrameMs;
    v.dodgeStaminaCost       = c.dodgeStaminaCost;
    v.coyoteTimeMs           = c.coyoteTimeMs;
    v.jumpBufferMs           = c.jumpBufferMs;
    v.hitstopEnabled         = c.hitstopEnabled ? 1u : 0u;
    v.hitstopScale           = c.hitstopScale;
    v.tacticalSquadAi        = c.tacticalSquadAi ? 1u : 0u;
    v.skeletonXpbdEnabled    = c.skeletonXpbdEnabled ? 1u : 0u;
    v.xpbdWindScale          = c.xpbdWindScale;
    v.fovBreathEnabled       = c.fovBreathEnabled ? 1u : 0u;
    v.fovBreathScale         = c.fovBreathScale;
    v.livingEconomyEnabled   = c.livingEconomyEnabled ? 1u : 0u;
    v.weatherStealthEnabled  = c.weatherStealthEnabled ? 1u : 0u;
    v.thermalSurvivalEnabled = c.thermalSurvivalEnabled ? 1u : 0u;
    v.liveAudioAmbience      = c.liveAudioAmbience ? 1u : 0u;
    v.liveAudioGain          = c.liveAudioGain;
}

#ifndef RAW_SIM_PURE_TEST
void WriteCeFloat(const char* name, float val, const char* fmt = "%.3f") {
    if (!g_boundImg || !g_boundImg->base || !g_boundRefs) return;
    char buf[48]{};
    std::snprintf(buf, sizeof buf, fmt, val);
    SetSetting(*g_boundImg, *g_boundRefs, name, buf);
}

void ReadLiveCeIntoVars(RawGuiEngineVars& v) {
    if (!g_boundImg || !g_boundImg->base || !g_boundRefs) return;
    v.engineAttached = 1u;
    EngineView ev{};
    RAW_EngineView(&ev);
    if (ev.ok & 8u) { v.gameHour = ev.gameHour; v.timeScale = ev.timeScale; }
    if (ev.ok & 2u) { v.worldFov = ev.fov; v.firstPersonFov = ev.fovFirstPerson; }
    GetSettingFloat(*g_boundImg, *g_boundRefs, "fShadowDistance:Display", v.shadowDistance);
    GetSettingFloat(*g_boundImg, *g_boundRefs, "fInteriorShadowDistance:Display", v.interiorShadowDistance);
    GetSettingFloat(*g_boundImg, *g_boundRefs, "fShadowBiasScale:Display", v.shadowBiasScale);
    GetSettingFloat(*g_boundImg, *g_boundRefs, "fNearDistance:Display", v.nearDistance);
    GetSettingFloat(*g_boundImg, *g_boundRefs, "fGrassStartFadeDistance:Grass", v.grassFadeDistance);
    GetSettingFloat(*g_boundImg, *g_boundRefs, "fLODFadeOutMultObjects:LOD", v.lodFadeObjects);
    GetSettingFloat(*g_boundImg, *g_boundRefs, "fLODFadeOutMultActors:LOD", v.lodFadeActors);
    GetSettingFloat(*g_boundImg, *g_boundRefs, "fLightLODStartFade:Display", v.lightLodStartFade);
    if (!GetSettingFloat(*g_boundImg, *g_boundRefs, "uMaxSkinnedTreesToRender:Trees", v.maxSkinnedTrees)) {
        GetSettingFloat(*g_boundImg, *g_boundRefs, "uiMaxSkinnedTreesToRender:Trees", v.maxSkinnedTrees);
    }
    GetSettingFloat(*g_boundImg, *g_boundRefs, "iMaxDesired:Particles", v.maxParticles);
}

void PushCeVarToGame(GuiEngineVar id, const RawGuiEngineVars& v) {
    switch (id) {
    case GuiEngineVar::GameHour:               SetGameHour(v.gameHour); break;
    case GuiEngineVar::TimeScale:              SetTimeScale(v.timeScale); break;
    case GuiEngineVar::WorldFov:               SetCameraFov(v.worldFov, -1.0f); WriteCeFloat("fDefaultWorldFOV:Display", v.worldFov); break;
    case GuiEngineVar::FirstPersonFov:         SetCameraFov(-1.0f, v.firstPersonFov); WriteCeFloat("fDefault1stPersonFOV:Display", v.firstPersonFov); break;
    case GuiEngineVar::ShadowDistance:         WriteCeFloat("fShadowDistance:Display", v.shadowDistance, "%.1f"); break;
    case GuiEngineVar::InteriorShadowDistance: WriteCeFloat("fInteriorShadowDistance:Display", v.interiorShadowDistance, "%.1f"); break;
    case GuiEngineVar::ShadowBiasScale:        WriteCeFloat("fShadowBiasScale:Display", v.shadowBiasScale, "%.3f"); break;
    case GuiEngineVar::NearDistance:           WriteCeFloat("fNearDistance:Display", v.nearDistance, "%.2f"); break;
    case GuiEngineVar::GrassFadeDistance:      WriteCeFloat("fGrassStartFadeDistance:Grass", v.grassFadeDistance, "%.1f");
                                               WriteCeFloat("fGrassMaxStartFadeDistance:Grass", v.grassFadeDistance + 2500.0f, "%.1f"); break;
    case GuiEngineVar::LodFadeObjects:         WriteCeFloat("fLODFadeOutMultObjects:LOD", v.lodFadeObjects, "%.2f");
                                               WriteCeFloat("fLODFadeOutMultItems:LOD", v.lodFadeObjects, "%.2f"); break;
    case GuiEngineVar::LodFadeActors:          WriteCeFloat("fLODFadeOutMultActors:LOD", v.lodFadeActors, "%.2f"); break;
    case GuiEngineVar::LightLodStartFade:      WriteCeFloat("fLightLODStartFade:Display", v.lightLodStartFade, "%.1f");
                                               WriteCeFloat("fFlickeringLightDistance:Display", v.lightLodStartFade, "%.1f"); break;
    case GuiEngineVar::MaxSkinnedTrees:        WriteCeFloat("uMaxSkinnedTreesToRender:Trees", v.maxSkinnedTrees, "%.0f");
                                               WriteCeFloat("uiMaxSkinnedTreesToRender:Trees", v.maxSkinnedTrees, "%.0f"); break;
    case GuiEngineVar::MaxParticles:           WriteCeFloat("iMaxDesired:Particles", v.maxParticles, "%.0f"); break;
    default: break;
    }
}
#endif

}  // namespace

bool ClampGuiEngineVar(GuiEngineVar id, float inVal, float& outClamped) noexcept {
    if (static_cast<uint32_t>(id) >= static_cast<uint32_t>(GuiEngineVar::Count) || !std::isfinite(inVal)) {
        return false;
    }
    const VarRange r = RangeForVar(id);
    if (r.hi <= 1.0f && r.lo == 0.0f && id != GuiEngineVar::ShadowBiasScale && id != GuiEngineVar::LiveAudioGain) {
        outClamped = (inVal >= 0.5f) ? 1.0f : 0.0f;
        return true;
    }
    outClamped = std::clamp(inVal, r.lo, r.hi);
    return true;
}

bool ApplyGuiVarToState(GuiEngineVar id, float inVal, RawGuiEngineVars& v, LiveEngineConfig& c) noexcept {
    float x = 0.0f;
    if (!ClampGuiEngineVar(id, inVal, x)) return false;
    const bool b = (x >= 0.5f);
    switch (id) {
    case GuiEngineVar::GameHour:               v.gameHour = x; break;
    case GuiEngineVar::TimeScale:              v.timeScale = x; break;
    case GuiEngineVar::WorldFov:               v.worldFov = x; break;
    case GuiEngineVar::FirstPersonFov:         v.firstPersonFov = x; break;
    case GuiEngineVar::ShadowDistance:         v.shadowDistance = x; break;
    case GuiEngineVar::InteriorShadowDistance: v.interiorShadowDistance = x; break;
    case GuiEngineVar::ShadowBiasScale:        v.shadowBiasScale = x; break;
    case GuiEngineVar::NearDistance:           v.nearDistance = x; break;
    case GuiEngineVar::GrassFadeDistance:      v.grassFadeDistance = x; break;
    case GuiEngineVar::LodFadeObjects:         v.lodFadeObjects = x; break;
    case GuiEngineVar::LodFadeActors:          v.lodFadeActors = x; break;
    case GuiEngineVar::LightLodStartFade:      v.lightLodStartFade = x; break;
    case GuiEngineVar::MaxSkinnedTrees:        v.maxSkinnedTrees = std::round(x); break;
    case GuiEngineVar::MaxParticles:           v.maxParticles = std::round(x); break;
    case GuiEngineVar::DynamicGovernor:        c.dynamicGovernorEnabled = b; break;
    case GuiEngineVar::TargetFps:              c.targetFps = x; break;
    case GuiEngineVar::ParryWindowMs:          c.parryWindowMs = x; break;
    case GuiEngineVar::DodgeEnabled:           c.dodgeIFramesEnabled = b; break;
    case GuiEngineVar::DodgeIFrameMs:          c.dodgeIFrameMs = x; break;
    case GuiEngineVar::DodgeStaminaCost:       c.dodgeStaminaCost = x; break;
    case GuiEngineVar::CoyoteTimeMs:           c.coyoteTimeMs = x; break;
    case GuiEngineVar::JumpBufferMs:           c.jumpBufferMs = x; break;
    case GuiEngineVar::HitstopEnabled:         c.hitstopEnabled = b; break;
    case GuiEngineVar::HitstopScale:           c.hitstopScale = x; break;
    case GuiEngineVar::TacticalSquadAi:        c.tacticalSquadAi = b; break;
    case GuiEngineVar::SkeletonXpbdEnabled:    c.skeletonXpbdEnabled = b; break;
    case GuiEngineVar::XpbdWindScale:          c.xpbdWindScale = x; break;
    case GuiEngineVar::FovBreathEnabled:       c.fovBreathEnabled = b; break;
    case GuiEngineVar::FovBreathScale:         c.fovBreathScale = x; break;
    case GuiEngineVar::LivingEconomyEnabled:   c.livingEconomyEnabled = b; break;
    case GuiEngineVar::WeatherStealthEnabled:  c.weatherStealthEnabled = b; break;
    case GuiEngineVar::ThermalSurvivalEnabled: c.thermalSurvivalEnabled = b; break;
    case GuiEngineVar::LiveAudioAmbience:      c.liveAudioAmbience = b; break;
    case GuiEngineVar::LiveAudioGain:          c.liveAudioGain = x; break;
    default: return false;
    }
    ClampLiveEngineConfig(c);
    SyncVarsFromLiveConfig(c, v);
    return true;
}

void ApplyStudioTierToState(int studioTier, RawGuiEngineVars& v, LiveEngineConfig& c) noexcept {
    const int t = std::clamp(studioTier, 0, 4);
    v.activeStudioTier = static_cast<uint8_t>(t);
    const QualityPreset qp = (t == 0) ? QualityPreset::SafeMode
                           : (t == 1) ? QualityPreset::Competitive
                           : (t == 2) ? QualityPreset::Balanced
                                      : QualityPreset::Ultra;
    c = ApplyPresetToLiveConfig(qp, c);
    if (t == 0) {
        v.shadowDistance = 3000.0f; v.grassFadeDistance = 4800.0f; v.lodFadeObjects = 9.5f; v.lodFadeActors = 12.0f;
        v.maxSkinnedTrees = 40.0f; v.maxParticles = 1500.0f;
    } else if (t == 1) {
        v.shadowDistance = 4000.0f; v.grassFadeDistance = 7000.0f; v.lodFadeObjects = 12.0f; v.lodFadeActors = 14.0f;
        v.maxSkinnedTrees = 128.0f; v.maxParticles = 2048.0f;
    } else if (t == 2) {
        v.shadowDistance = 6000.0f; v.grassFadeDistance = 9500.0f; v.lodFadeObjects = 15.0f; v.lodFadeActors = 15.0f;
        v.maxSkinnedTrees = 192.0f; v.maxParticles = 3072.0f;
    } else if (t == 3) {
        v.shadowDistance = 8000.0f; v.grassFadeDistance = 12000.0f; v.lodFadeObjects = 18.0f; v.lodFadeActors = 18.0f;
        v.maxSkinnedTrees = 256.0f; v.maxParticles = 4096.0f;
    } else {
        v.shadowDistance = 10000.0f; v.grassFadeDistance = 14500.0f; v.lodFadeObjects = 22.0f; v.lodFadeActors = 22.0f;
        v.maxSkinnedTrees = 384.0f; v.maxParticles = 6144.0f;
    }
    ClampLiveEngineConfig(c);
    SyncVarsFromLiveConfig(c, v);
}

void GuiBridgeBind(const Image* img, const std::vector<RefTarget>* refs, const std::string& iniPath) {
    std::lock_guard<std::mutex> lk(g_guiMu);
    g_boundImg = img;
    g_boundRefs = refs;
    g_engineIniPath = iniPath;
    SyncVarsFromLiveConfig(GetLiveConfig(), g_shadowVars);
}

}  // namespace raw::rt

extern "C" __declspec(dllexport) int RAW_GuiGetEngineVars(raw::rt::RawGuiEngineVars* out) {
    if (!out) return 0;
    std::lock_guard<std::mutex> lk(raw::rt::g_guiMu);
    raw::rt::SyncVarsFromLiveConfig(raw::rt::GetLiveConfig(), raw::rt::g_shadowVars);
#ifndef RAW_SIM_PURE_TEST
    raw::rt::ReadLiveCeIntoVars(raw::rt::g_shadowVars);
#endif
    *out = raw::rt::g_shadowVars;
    return 1;
}

extern "C" __declspec(dllexport) int RAW_GuiSetEngineVar(uint32_t varId, float value) {
    if (varId >= static_cast<uint32_t>(raw::rt::GuiEngineVar::Count)) return 0;
    const auto id = static_cast<raw::rt::GuiEngineVar>(varId);
    std::lock_guard<std::mutex> lk(raw::rt::g_guiMu);
    raw::rt::LiveEngineConfig cfg = raw::rt::GetLiveConfig();
    if (!raw::rt::ApplyGuiVarToState(id, value, raw::rt::g_shadowVars, cfg)) return 0;
    raw::rt::SetLiveConfigSnapshot(cfg);
#ifndef RAW_SIM_PURE_TEST
    raw::rt::PushCeVarToGame(id, raw::rt::g_shadowVars);
#endif
    return 1;
}

extern "C" __declspec(dllexport) int RAW_GuiApplyTierPreset(int studioTier) {
    std::lock_guard<std::mutex> lk(raw::rt::g_guiMu);
    raw::rt::LiveEngineConfig cfg = raw::rt::GetLiveConfig();
    const int t = std::clamp(studioTier, 0, 4);
    const auto qp = (t == 0) ? raw::rt::QualityPreset::SafeMode
                  : (t == 1) ? raw::rt::QualityPreset::Competitive
                  : (t == 2) ? raw::rt::QualityPreset::Balanced
                             : raw::rt::QualityPreset::Ultra;
    raw::rt::ApplyActiveQualityPreset(qp);
    cfg = raw::rt::GetLiveConfig();
    raw::rt::ApplyStudioTierToState(t, raw::rt::g_shadowVars, cfg);
    raw::rt::SetLiveConfigSnapshot(cfg);
#ifndef RAW_SIM_PURE_TEST
    raw::rt::PushCeVarToGame(raw::rt::GuiEngineVar::ShadowDistance, raw::rt::g_shadowVars);
    raw::rt::PushCeVarToGame(raw::rt::GuiEngineVar::GrassFadeDistance, raw::rt::g_shadowVars);
    raw::rt::PushCeVarToGame(raw::rt::GuiEngineVar::LodFadeObjects, raw::rt::g_shadowVars);
    raw::rt::PushCeVarToGame(raw::rt::GuiEngineVar::LodFadeActors, raw::rt::g_shadowVars);
    raw::rt::PushCeVarToGame(raw::rt::GuiEngineVar::MaxSkinnedTrees, raw::rt::g_shadowVars);
    raw::rt::PushCeVarToGame(raw::rt::GuiEngineVar::MaxParticles, raw::rt::g_shadowVars);
#endif
    return 1;
}

extern "C" __declspec(dllexport) int RAW_GuiSaveEngineIni() {
    std::string path;
    {
        std::lock_guard<std::mutex> lk(raw::rt::g_guiMu);
        path = raw::rt::g_engineIniPath;
    }
    if (path.empty()) return 0;
    const std::string text = raw::rt::FormatDefaultLiveConfigIni(raw::rt::GetLiveConfig());
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out) return 0;
    out.write(text.data(), static_cast<std::streamsize>(text.size()));
    out.flush();
    return out.good() ? 1 : 0;
}
