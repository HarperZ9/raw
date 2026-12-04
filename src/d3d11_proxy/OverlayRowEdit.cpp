// OverlayRowEdit.cpp: Interactive Row Mutation Dispatcher for 11-Domain RAW Studio UI.
// Original work, MIT.
#include "OverlayRows.h"

#include "BridgeHookState.h"
#include "ProxyAPI.h"
#include "StreamlineHost.h"
#include "Tonemap.h"
#include "Translate.h"
#include "TxMode.h"
#include "WeatherDrive.h"

#include <algorithm>
#include <cmath>

namespace SB::Proxy {
namespace {

void EditEngineVar(raw::rt::GuiEngineVar id, float cur, float lo, float hi, float delta,
                   bool hasDirectNorm, float directNorm, float step) {
    const float next = hasDirectNorm ? std::clamp(lo + directNorm * (hi - lo), lo, hi)
                                     : std::clamp(cur + step * delta, lo, hi);
    OverlayPushEngineVar(id, next);
}

}  // namespace

void OverlayApplyRowEdit(int tab, int row, int dir, bool hasDirectNorm, float directNorm, float fineMult,
                         StudioUiState& st, const StudioRowCallbacks& cb, std::string& ioStatus, uint32_t& ioSavedFrames) {
    auto& l = hook::Cfg().light;
    auto tm = Tonemap_Get();
    auto& sim = raw::ui::GetWorldSimTuning();
    const auto ev = OverlayQueryEngineVars();
    bool tmDirty = false;
    const float step = float(dir) * fineMult;
    const int d = dir ? dir : 1;

    auto setF = [&](float& v, float lo, float hi, float delta) {
        v = hasDirectNorm ? std::clamp(lo + directNorm * (hi - lo), lo, hi)
                          : std::clamp(v + step * delta, lo, hi);
    };
    using V = raw::rt::GuiEngineVar;

    if (tab == 0) {
        switch (row) {
        case 0: OverlayApplyTierPreset((st.hwTier + 5 + d) % 5, st, ioStatus); ioSavedFrames = 180; return;
        case 1: l.mode = (l.mode + 3 + d) % 3; break;
        case 2: l.rtShadows = !l.rtShadows; break;
        case 3: l.rtSky = !l.rtSky; break;
        case 4: l.rtReflect = !l.rtReflect; break;
        case 5: l.rtOmm = !l.rtOmm; break;
        case 6: l.rtFar = !l.rtFar; break;
        case 7: l.rtSkin = !l.rtSkin; break;
        case 8: l.rtRest = !l.rtRest; break;
        case 9: setF(l.rtBounce, 0.0f, 3.0f, 0.10f); break;
        case 10: setF(l.rtBounceInterior, 0.0f, 3.0f, 0.10f); break;
        case 11: setF(l.rtSkyStrength, 0.0f, 2.0f, 0.05f); break;
        case 12: setF(l.rtSkyLength, 100.0f, 4000.0f, 150.0f); break;
        case 13: l.rawlss5 = !l.rawlss5; break;
        case 14: l.upscale4k = !l.upscale4k; break;
        case 15: {
            static const int kDbgVals[13] = {0, 40, 39, 38, 37, 1, 2, 12, 20, 21, 22, 23, 24};
            int di = 0; for (int k = 0; k < 13; ++k) if (kDbgVals[k] == l.view) { di = k; break; }
            l.view = kDbgVals[(di + 13 + d) % 13];
            break;
        }
        }
    } else if (tab == 1) {
        switch (row) {
        case 0: sim.geomSubdivLevel = (sim.geomSubdivLevel + 3 + d) % 3;
                if (TxMode_Get() == 1) {
                    if (auto* pi = PG_GetProxyInterface(); pi && pi->device)
                        raw::tx::SetSubdivEnabled(pi->device, sim.geomSubdivLevel > 0);
                }
                break;
        case 1: setF(sim.geomCurvature, 0.0f, 1.25f, 0.05f); break;
        case 2: setF(sim.geomDisplaceScale, 0.0f, 2.0f, 0.10f); break;
        case 3: l.distantLod = !l.distantLod; break;
        case 4: sim.geomWireframe = !sim.geomWireframe; l.view = sim.geomWireframe ? 22 : 0; break;
        case 5: l.envMap = !l.envMap; break;
        case 6: l.ggxSpecular = !l.ggxSpecular; break;
        case 7: l.charLight = !l.charLight; break;
        case 8: l.cascades = !l.cascades; break;
        }
    } else if (tab == 2) {
        switch (row) {
        case 0: l.clouds = !l.clouds; break;
        case 1: setF(l.cloudCover, 0.0f, 1.0f, 0.05f); break;
        case 2: setF(l.cloudDensity, 0.1f, 2.5f, 0.10f); break;
        case 3: setF(l.cloudShadow, 0.0f, 1.0f, 0.05f); break;
        case 4: setF(l.cloudBase, 20000.0f, 80000.0f, 2500.0f); break;
        case 5: setF(l.cloudThickness, 15000.0f, 70000.0f, 2500.0f); break;
        case 6: setF(l.cloudWindX, -600.0f, 600.0f, 40.0f); break;
        case 7: setF(l.cloudWindY, -600.0f, 600.0f, 40.0f); break;
        case 8: l.volumetricFog = !l.volumetricFog; break;
        case 9: l.fogReplacesGame = !l.fogReplacesGame; break;
        case 10: setF(l.fogDensity, 0.0f, 0.0005f, 0.00002f); break;
        case 11: setF(l.fogAnisotropy, 0.0f, 0.90f, 0.05f); break;
        case 12: setF(l.fogSunScale, 0.0f, 3.0f, 0.15f); break;
        case 13: setF(l.fogLightScale, 0.0f, 3.0f, 0.15f); break;
        case 14: setF(l.fogMaxDistance, 1500.0f, 18000.0f, 500.0f); break;
        }
    } else if (tab == 3) {
        switch (row) {
        case 0: l.season = (l.season + 5 + d) % 5; break;
        case 1: sim.snowVolumetric = !sim.snowVolumetric; break;
        case 2: setF(sim.snowMaxDepthU, 4.0f, 48.0f, 2.0f); break;
        case 3: setF(sim.snowAccumRate, 0.0f, 3.0f, 0.15f); break;
        case 4: setF(sim.snowAvalancheAng, 0.20f, 0.75f, 0.04f); break;
        case 5: st.menuSnow = st.menuSnow < 0.0f ? (d > 0 ? 0.5f : 1.0f) : (st.menuSnow + d * 0.25f < 0.0f ? -1.0f : std::min(1.0f, st.menuSnow + d * 0.25f));
                WeatherDrive_SetTest(st.menuRain, st.menuSnow); break;
        case 6: st.menuRain = st.menuRain < 0.0f ? (d > 0 ? 0.5f : 1.0f) : (st.menuRain + d * 0.25f < 0.0f ? -1.0f : std::min(1.0f, st.menuRain + d * 0.25f));
                WeatherDrive_SetTest(st.menuRain, st.menuSnow); break;
        case 7: setF(l.wetness, 0.0f, 1.0f, 0.08f); break;
        case 8: setF(l.puddles, 0.0f, 1.0f, 0.08f); break;
        case 9: setF(l.snow, 0.0f, 1.0f, 0.08f); break;
        case 10: setF(l.rain, 0.0f, 1.0f, 0.08f); break;
        }
    } else if (tab == 4) {
        switch (row) {
        case 0: l.water = !l.water; break;
        case 1: setF(l.waterReflect, 0.0f, 1.5f, 0.08f); break;
        case 2: setF(l.waterCaustics, 0.0f, 3.0f, 0.10f); break;
        case 3: setF(l.waterAbsorb, 0.001f, 0.04f, 0.002f); break;
        case 4: setF(l.waterGlint, 0.0f, 3.0f, 0.10f); break;
        case 5: setF(l.waterRefract, 0.0f, 1.0f, 0.05f); break;
        case 6: setF(l.waterCausticCell, 20.0f, 180.0f, 10.0f); break;
        case 7: l.waterBed = !l.waterBed; break;
        case 8: l.waterView = (l.waterView + 6 + d) % 6; break;
        }
    } else if (tab == 5) {
        switch (row) {
        case 0: setF(l.sss, 0.0f, 1.5f, 0.10f); break;
        case 1: setF(l.sssWidth, 0.1f, 2.0f, 0.10f); break;
        case 2: sim.ikFootEnabled = !sim.ikFootEnabled; break;
        case 3: sim.ikGazeEnabled = !sim.ikGazeEnabled; break;
        case 4: sim.softbodyEnabled = !ev.skeletonXpbdEnabled; OverlayPushEngineVar(V::SkeletonXpbdEnabled, sim.softbodyEnabled ? 1.0f : 0.0f); break;
        case 5: EditEngineVar(V::XpbdWindScale, ev.xpbdWindScale, 0.0f, 3.0f, 0.15f, hasDirectNorm, directNorm, step); break;
        case 6: setF(sim.physicsStiffness, 0.4f, 2.0f, 0.10f); break;
        case 7: l.ao = !l.ao; break;
        case 8: setF(l.aoStrength, 0.0f, 2.0f, 0.08f); break;
        case 9: l.contactShadows = !l.contactShadows; break;
        case 10: l.softShadows = !l.softShadows; break;
        }
    } else if (tab == 6) {
        switch (row) {
        case 0: sim.navCustomEnabled = !sim.navCustomEnabled; break;
        case 1: sim.combatAiEnabled = !ev.tacticalSquadAi; OverlayPushEngineVar(V::TacticalSquadAi, sim.combatAiEnabled ? 1.0f : 0.0f); break;
        case 2: sim.timedParryEnabled = !sim.timedParryEnabled; break;
        case 3: EditEngineVar(V::ParryWindowMs, ev.parryWindowMs, 60.0f, 450.0f, 10.0f, hasDirectNorm, directNorm, step); sim.parryWindowMs = OverlayQueryEngineVars().parryWindowMs; break;
        case 4: OverlayPushEngineVar(V::DodgeEnabled, ev.dodgeEnabled ? 0.0f : 1.0f); break;
        case 5: EditEngineVar(V::DodgeIFrameMs, ev.dodgeIFrameMs, 80.0f, 500.0f, 15.0f, hasDirectNorm, directNorm, step); break;
        case 6: EditEngineVar(V::DodgeStaminaCost, ev.dodgeStaminaCost, 0.0f, 60.0f, 2.0f, hasDirectNorm, directNorm, step); break;
        case 7: EditEngineVar(V::CoyoteTimeMs, ev.coyoteTimeMs, 0.0f, 300.0f, 10.0f, hasDirectNorm, directNorm, step); break;
        case 8: EditEngineVar(V::JumpBufferMs, ev.jumpBufferMs, 0.0f, 250.0f, 10.0f, hasDirectNorm, directNorm, step); break;
        case 9: OverlayPushEngineVar(V::HitstopEnabled, ev.hitstopEnabled ? 0.0f : 1.0f); break;
        case 10: EditEngineVar(V::HitstopScale, ev.hitstopScale, 0.0f, 2.0f, 0.10f, hasDirectNorm, directNorm, step); break;
        case 11: OverlayPushEngineVar(V::LivingEconomyEnabled, ev.livingEconomyEnabled ? 0.0f : 1.0f); break;
        case 12: OverlayPushEngineVar(V::WeatherStealthEnabled, ev.weatherStealthEnabled ? 0.0f : 1.0f); break;
        case 13: OverlayPushEngineVar(V::ThermalSurvivalEnabled, ev.thermalSurvivalEnabled ? 0.0f : 1.0f); break;
        }
    } else if (tab == 7) {
        const int lutN = int(Tonemap_LutCount()) + 1;
        switch (row) {
        case 0: tm.enabled = !tm.enabled; tmDirty = true; break;
        case 1: tm.curve = (tm.curve + 9 + d) % 9; tmDirty = true; break;
        case 2: tm.x[2] = float((std::clamp(int(tm.x[2] + 0.5f), 0, 15) + 16 + d) % 16); tmDirty = true; break;
        case 3: setF(tm.bias, -2.0f, 2.0f, 0.10f); tmDirty = true; break;
        case 4: setF(tm.key, 0.08f, 0.85f, 0.03f); tmDirty = true; break;
        case 5: setF(tm.bloomScale, 0.0f, 1.5f, 0.05f); tmDirty = true; break;
        case 6: setF(tm.colorTempK, 3500.0f, 9500.0f, 150.0f); tmDirty = true; break;
        case 7: setF(tm.oklabSat, 0.0f, 2.0f, 0.05f); tmDirty = true; break;
        case 8: setF(tm.shadowLift, -0.15f, 0.15f, 0.01f); tmDirty = true; break;
        case 9: setF(tm.highlightKnee, 0.35f, 1.40f, 0.04f); tmDirty = true; break;
        case 10: setF(tm.sharpenStr, 0.0f, 2.0f, 0.08f); tmDirty = true; break;
        case 11: tm.lutIndex = (tm.lutIndex + lutN + d) % lutN; tmDirty = true; break;
        case 12: setF(tm.lutStrength, 0.0f, 1.0f, 0.05f); tmDirty = true; break;
        case 13: tm.overlayMask ^= 1u; tmDirty = true; break;
        case 14: tm.overlayMask ^= 2u; tmDirty = true; break;
        case 15: tm.overlayMask ^= 4u; tmDirty = true; break;
        case 16: tm.overlayMask ^= 32u; tmDirty = true; break;
        case 17: tm.overlayMask ^= 64u; tmDirty = true; break;
        case 18: tm.overlayMask ^= 256u; tmDirty = true; break;
        }
    } else if (tab == 8) {
        switch (row) {
        case 0: l.dof = !l.dof; break;
        case 1: l.dofSensor = (l.dofSensor + 4 + d) % 4; break;
        case 2: setF(l.dofFocalMm, 24.0f, 200.0f, 5.0f); break;
        case 3: setF(l.dofFStop, 1.4f, 16.0f, 0.2f); break;
        case 4: l.dofBokehShape = (l.dofBokehShape + 7 + d) % 7; break;
        case 5: setF(l.dofRadius, 2.0f, 18.0f, 0.5f); break;
        case 6: setF(l.dofOrbBoost, 0.0f, 4.0f, 0.15f); break;
        case 7: setF(l.dofFarScale, 0.0f, 1.5f, 0.08f); break;
        case 8: setF(l.dofNearScale, 0.0f, 1.5f, 0.08f); break;
        case 9: setF(l.dofFocusSpeed, 0.02f, 0.30f, 0.02f); break;
        case 10: l.cameraMode = (l.cameraMode + 6 + d) % 6; break;
        case 11: OverlayPushEngineVar(V::FovBreathEnabled, ev.fovBreathEnabled ? 0.0f : 1.0f); break;
        case 12: EditEngineVar(V::FovBreathScale, ev.fovBreathScale, 0.0f, 2.5f, 0.10f, hasDirectNorm, directNorm, step); break;
        case 13: l.weatherLens = !l.weatherLens; break;
        }
    } else if (tab == 9) {
        switch (row) {
        case 0: EditEngineVar(V::GameHour, ev.gameHour, 0.0f, 23.99f, 0.50f, hasDirectNorm, directNorm, step); l.gameHour = OverlayQueryEngineVars().gameHour; break;
        case 1: EditEngineVar(V::TimeScale, ev.timeScale, 0.0f, 60.0f, 2.0f, hasDirectNorm, directNorm, step); break;
        case 2: EditEngineVar(V::WorldFov, ev.worldFov, 50.0f, 125.0f, 2.0f, hasDirectNorm, directNorm, step); break;
        case 3: EditEngineVar(V::FirstPersonFov, ev.firstPersonFov, 50.0f, 125.0f, 2.0f, hasDirectNorm, directNorm, step); break;
        case 4: EditEngineVar(V::ShadowDistance, ev.shadowDistance, 1500.0f, 16000.0f, 500.0f, hasDirectNorm, directNorm, step); break;
        case 5: EditEngineVar(V::InteriorShadowDistance, ev.interiorShadowDistance, 1500.0f, 8000.0f, 250.0f, hasDirectNorm, directNorm, step); break;
        case 6: EditEngineVar(V::ShadowBiasScale, ev.shadowBiasScale, 0.05f, 1.00f, 0.03f, hasDirectNorm, directNorm, step); break;
        case 7: EditEngineVar(V::NearDistance, ev.nearDistance, 5.0f, 25.0f, 1.0f, hasDirectNorm, directNorm, step); break;
        case 8: EditEngineVar(V::GrassFadeDistance, ev.grassFadeDistance, 2000.0f, 18000.0f, 500.0f, hasDirectNorm, directNorm, step); break;
        case 9: EditEngineVar(V::LodFadeObjects, ev.lodFadeObjects, 4.0f, 30.0f, 1.0f, hasDirectNorm, directNorm, step); break;
        case 10: EditEngineVar(V::LodFadeActors, ev.lodFadeActors, 4.0f, 30.0f, 1.0f, hasDirectNorm, directNorm, step); break;
        case 11: EditEngineVar(V::LightLodStartFade, ev.lightLodStartFade, 3500.0f, 28000.0f, 1000.0f, hasDirectNorm, directNorm, step); break;
        case 12: EditEngineVar(V::MaxSkinnedTrees, ev.maxSkinnedTrees, 16.0f, 512.0f, 16.0f, hasDirectNorm, directNorm, step); break;
        case 13: EditEngineVar(V::MaxParticles, ev.maxParticles, 500.0f, 8192.0f, 256.0f, hasDirectNorm, directNorm, step); break;
        case 14: OverlayPushEngineVar(V::DynamicGovernor, ev.dynamicGovernor ? 0.0f : 1.0f); break;
        case 15: EditEngineVar(V::TargetFps, ev.targetFps, 30.0f, 240.0f, 10.0f, hasDirectNorm, directNorm, step); break;
        case 16: OverlayPushEngineVar(V::LiveAudioAmbience, ev.liveAudioAmbience ? 0.0f : 1.0f); break;
        case 17: EditEngineVar(V::LiveAudioGain, ev.liveAudioGain, 0.0f, 0.50f, 0.02f, hasDirectNorm, directNorm, step); break;
        }
    } else {
        switch (row) {
        case 0: OverlayApplyTierPreset((st.hwTier + 5 + d) % 5, st, ioStatus); ioSavedFrames = 180; return;
        case 1: raw::bridge::StreamlineHost::Get().SetMode((raw::bridge::StreamlineHost::Get().GetMode() + 6 + d) % 6); break;
        case 2: raw::bridge::StreamlineHost::Get().SetReflex(!raw::bridge::StreamlineHost::Get().GetReflex()); break;
        case 3: raw::bridge::StreamlineHost::Get().SetDeepDvc(!raw::bridge::StreamlineHost::Get().GetDeepDvc()); break;
        case 4: st.presetSlot = ((st.presetSlot - 1 + 5 + d) % 5) + 1; break;
        case 5: if (cb.saveCurrent) cb.saveCurrent(); return;
        case 6: if (cb.loadSlot) cb.loadSlot(st.presetSlot); return;
        case 7: if (cb.forceReload) cb.forceReload(); return;
        case 8: sim.darkTheme = !sim.darkTheme; break;
        case 9: sim.reducedMotion = !sim.reducedMotion; break;
        case 10: st.liveShaderPass = (st.liveShaderPass + 8 + d) % 8; break;
        case 11: st.liveShaderGlsl = !st.liveShaderGlsl; break;
        case 12: if (cb.compileClipboard) cb.compileClipboard(); return;
        }
    }
    if (tmDirty) Tonemap_Set(tm);
    hook::LightingApplyTuning();
}

}  // namespace SB::Proxy
