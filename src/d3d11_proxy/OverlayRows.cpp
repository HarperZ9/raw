// OverlayRows.cpp: 11-Domain Studio Row Builder, Preset Switcher, and Live Creation Engine C-ABI Client.
// Original work, MIT.
#include "OverlayRows.h"

#include "BridgeHookState.h"
#include "HotReload.h"
#include "ProxyAPI.h"
#include "StreamlineHost.h"
#include "Tonemap.h"
#include "Translate.h"
#include "TxMode.h"

#include <windows.h>
#include <algorithm>
#include <cmath>
#include <cstdio>

namespace SB::Proxy {
namespace {

static const char* const kLivePasses[8] = {
    "Lighting", "LightFog", "Clouds", "RtShadow", "RtWater", "FroxelPass", "Rawlss5Pass", "DofPass"
};
static const char* const kTierNames[5] = {
    "0: Safe / Vanilla Bypass", "1: Competitive (144 Hz)", "2: Balanced", "3: Ultra DXR", "4: Supreme 2027"
};

struct EngineBridgeApi {
    using GetVarsFn   = int (*)(raw::rt::RawGuiEngineVars*);
    using SetVarFn    = int (*)(uint32_t, float);
    using ApplyTierFn = int (*)(int);
    using SaveIniFn   = int (*)();
    GetVarsFn getVars = nullptr; SetVarFn setVar = nullptr;
    ApplyTierFn applyTier = nullptr; SaveIniFn saveIni = nullptr;
    bool probed = false;

    void Ensure() {
        if (probed) return;
        HMODULE m = GetModuleHandleA("raw_engine.dll");
        if (!m) return;
        probed    = true;
        getVars   = reinterpret_cast<GetVarsFn>(GetProcAddress(m, "RAW_GuiGetEngineVars"));
        setVar    = reinterpret_cast<SetVarFn>(GetProcAddress(m, "RAW_GuiSetEngineVar"));
        applyTier = reinterpret_cast<ApplyTierFn>(GetProcAddress(m, "RAW_GuiApplyTierPreset"));
        saveIni   = reinterpret_cast<SaveIniFn>(GetProcAddress(m, "RAW_GuiSaveEngineIni"));
    }
} g_engApi;

raw::rt::RawGuiEngineVars g_localVars{};

std::string Fmt(const char* f, float v) { char b[64]; std::snprintf(b, sizeof b, f, v); return b; }
std::string FmtI(const char* f, int v) { char b[64]; std::snprintf(b, sizeof b, f, v); return b; }

void AddToggle(std::vector<raw::ui::StudioRow>& out, const char* lbl, bool v) {
    raw::ui::StudioRow r; r.label = lbl; r.kind = raw::ui::RowKind::Toggle; r.boolVal = v;
    r.glyph = v ? raw::ui::VerdictGlyph::FilledDisc : raw::ui::VerdictGlyph::HollowRing;
    out.push_back(std::move(r));
}
void AddSlider(std::vector<raw::ui::StudioRow>& out, const char* lbl, float v, float lo, float hi, const char* fmt) {
    raw::ui::StudioRow r; r.label = lbl; r.kind = raw::ui::RowKind::Slider; r.valueText = Fmt(fmt, v);
    r.normVal = (hi > lo) ? std::clamp((v - lo) / (hi - lo), 0.0f, 1.0f) : 0.0f;
    out.push_back(std::move(r));
}
void AddCycle(std::vector<raw::ui::StudioRow>& out, const char* lbl, const std::string& val, bool accent = false) {
    raw::ui::StudioRow r; r.label = lbl; r.kind = raw::ui::RowKind::Cycle; r.valueText = val;
    r.glyph = accent ? raw::ui::VerdictGlyph::HalfDisc : raw::ui::VerdictGlyph::FilledDisc;
    r.activeAccent = accent;
    out.push_back(std::move(r));
}

}  // namespace

raw::rt::RawGuiEngineVars OverlayQueryEngineVars() {
    g_engApi.Ensure();
    if (g_engApi.getVars && g_engApi.getVars(&g_localVars)) return g_localVars;
    return g_localVars;
}
void OverlayPushEngineVar(raw::rt::GuiEngineVar id, float val) {
    g_engApi.Ensure();
    if (g_engApi.setVar) g_engApi.setVar(static_cast<uint32_t>(id), val);
}
void OverlaySyncInitialTier(StudioUiState& st) {
    if (st.syncedInitial) return;
    st.syncedInitial = true;
    const auto& l = hook::Cfg().light;
    st.hwTier = (l.mode <= 0) ? 0 : std::clamp(l.hwTier, 1, 4);
}
void OverlaySaveEngineIniIfLoaded() {
    g_engApi.Ensure();
    if (g_engApi.saveIni) g_engApi.saveIni();
}

void OverlayApplyTierPreset(int tier, StudioUiState& st, std::string& outStatus) {
    const int t = std::clamp(tier, 0, 4);
    st.hwTier = t;
    auto& l = hook::Cfg().light;
    auto tm = Tonemap_Get();
    auto& sim = raw::ui::GetWorldSimTuning();
    if (t == 0) {
        l.mode = 0; l.hwTier = 0; l.rtShadows = false; l.rtSky = false; l.rtReflect = false;
        l.clouds = false; l.volumetricFog = false; l.water = false; l.sss = 0.0f; l.dof = false;
        tm.enabled = false; sim.geomSubdivLevel = 0;
    } else {
        l.mode = 2; l.hwTier = t; l.rtShadows = true; l.rtSky = (t >= 2); l.rtReflect = (t >= 3);
        l.rtFar = (t >= 3); l.rtSkin = (t >= 2); l.rtActors = (t >= 3); l.rtRest = (t >= 2); l.rtOmm = (t >= 2);
        l.rtSkyLength = (t == 1) ? 450.0f : (t == 2) ? 900.0f : (t == 3) ? 1400.0f : 2400.0f;
        l.rtBounce = (t == 1) ? 0.5f : (t == 2) ? 0.85f : (t == 3) ? 1.15f : 1.35f;
        l.rtBounceInterior = (t <= 2) ? 0.85f : (t == 3) ? 1.10f : 1.25f;
        l.clouds = true; l.volumetricFog = true; l.water = true; l.ao = true; l.rawlss5 = true;
        l.upscale4k = (t >= 4); l.sss = (t == 1) ? 0.45f : (t == 2) ? 0.75f : (t == 3) ? 0.90f : 1.0f;
        if (t == 1) l.dof = false;
        tm.enabled = true; sim.geomSubdivLevel = (t >= 4) ? 1 : 0;
    }
    Tonemap_Set(tm);
    hook::LightingApplyTuning();
    if (TxMode_Get() == 1) {
        if (auto* pi = PG_GetProxyInterface(); pi && pi->device)
            raw::tx::SetSubdivEnabled(pi->device, sim.geomSubdivLevel > 0);
    }
    g_engApi.Ensure();
    if (g_engApi.applyTier) g_engApi.applyTier(t);
    outStatus = std::string("  [") + kTierNames[t] + "]";
}

std::vector<raw::ui::StudioRow> OverlayBuildRows(int tab, const StudioUiState& st, int* outNavCells, int* outAiActors) {
    std::vector<raw::ui::StudioRow> rows;
    const auto& l = hook::Cfg().light;
    const auto tm = Tonemap_Get();
    const auto& sim = raw::ui::GetWorldSimTuning();
    const auto ev = OverlayQueryEngineVars();
    if (outNavCells) *outNavCells = 0;
    if (outAiActors) *outAiActors = 0;

    if (tab == 0) {
        static const char* kModes[3] = {"0: Vanilla Skyrim", "1: Reference Match", "2: Full RAW DX12"};
        static const char* kDbgNames[] = {"Final", "Cluster-MS69", "E8-SER-GI", "E8-Clipmap", "E8-NRC-MLP", "Normals", "SunShadow", "MatClass", "4-Quad", "Heatmap", "BloomAudit", "WorldField", "Continuity"};
        static const int kDbgVals[] = {0, 40, 39, 38, 37, 1, 2, 12, 20, 21, 22, 23, 24};
        int di = 0; for (int k = 0; k < 13; ++k) if (kDbgVals[k] == l.view) { di = k; break; }
        AddCycle(rows, "Quality Preset (Click or F6)", kTierNames[std::clamp(st.hwTier, 0, 4)], true);
        AddCycle(rows, "Master Pipeline Mode", kModes[std::clamp(l.mode, 0, 2)], l.mode == 2);
        AddToggle(rows, "DXR 1.2 Ray-Traced Shadows", l.rtShadows);
        AddToggle(rows, "RT Sky Visibility & RTAO", l.rtSky);
        AddToggle(rows, "RT Glossy Reflections", l.rtReflect);
        AddToggle(rows, "DXR 1.2 Opacity Micromaps", l.rtOmm);
        AddToggle(rows, "RT Distant Terrain Far-Trace", l.rtFar);
        AddToggle(rows, "RT Skinned Actors BLAS", l.rtSkin);
        AddToggle(rows, "ReSTIR Visibility Reuse", l.rtRest);
        AddSlider(rows, "RT GI Bounce (Exterior)", l.rtBounce, 0.0f, 3.0f, "%.2f");
        AddSlider(rows, "RT GI Bounce (Interior)", l.rtBounceInterior, 0.0f, 3.0f, "%.2f");
        AddSlider(rows, "RT Sky Strength", l.rtSkyStrength, 0.0f, 2.0f, "%.2f");
        AddSlider(rows, "RT Sky Ray Length", l.rtSkyLength, 100.0f, 4000.0f, "%.0f u");
        AddToggle(rows, "RAWLSS Neural Reconstructor", l.rawlss5);
        AddToggle(rows, "RILSS 8.5 4K Super-Sample", l.upscale4k);
        AddCycle(rows, "Diagnostic View", kDbgNames[di], di != 0);
    } else if (tab == 1) {
        static const char* kSub[3] = {"Off (Stock)", "2x Curved PN-Tri (4x)", "Adaptive 4x->16x"};
        AddCycle(rows, "Runtime GPU Subdivision", kSub[std::clamp(sim.geomSubdivLevel, 0, 2)], sim.geomSubdivLevel > 0);
        AddSlider(rows, "PN-Triangle Curvature", sim.geomCurvature, 0.0f, 1.25f, "%.2f");
        AddSlider(rows, "World Micro-Displacement", sim.geomDisplaceScale, 0.0f, 2.0f, "%.2fx");
        AddToggle(rows, "Distant LOD Relighting", l.distantLod);
        AddToggle(rows, "Meshlet Wireframe Audit", sim.geomWireframe);
        AddToggle(rows, "EnvMap Conductor Split", l.envMap);
        AddToggle(rows, "GGX Energy-Conserving", l.ggxSpecular);
        AddToggle(rows, "Character Rim Fill Light", l.charLight);
        AddToggle(rows, "Decoded Sun Cascades", l.cascades);
        if (TxMode_Get() == 1) {
            if (auto* pi = PG_GetProxyInterface(); pi && pi->device) {
                const auto s = raw::tx::GetStats(pi->device);
                AddCycle(rows, "Live GPU Subdivision Stats", FmtI("%d meshes, ", int(s.subdivMeshes)) + FmtI("%d draws", int(s.subdivDraws)), s.subdivMeshes > 0);
            }
        }
    } else if (tab == 2) {
        AddToggle(rows, "3D Volumetric Clouds", l.clouds);
        AddSlider(rows, "Cloud Cover", l.cloudCover, 0.0f, 1.0f, "%.2f");
        AddSlider(rows, "Cloud Density", l.cloudDensity, 0.1f, 2.5f, "%.2f");
        AddSlider(rows, "Cloud Shadow Strength", l.cloudShadow, 0.0f, 1.0f, "%.2f");
        AddSlider(rows, "Cloud Base Altitude", l.cloudBase, 20000.0f, 80000.0f, "%.0f u");
        AddSlider(rows, "Cloud Layer Thickness", l.cloudThickness, 15000.0f, 70000.0f, "%.0f u");
        AddSlider(rows, "Jet-Stream Wind X", l.cloudWindX, -600.0f, 600.0f, "%.0f");
        AddSlider(rows, "Jet-Stream Wind Y", l.cloudWindY, -600.0f, 600.0f, "%.0f");
        AddToggle(rows, "3D Froxel Volumetric Fog", l.volumetricFog);
        AddToggle(rows, "Fog Replaces Vanilla", l.fogReplacesGame);
        AddSlider(rows, "Froxel Fog Density", l.fogDensity, 0.0f, 0.0005f, "%.5f");
        AddSlider(rows, "Mie Phase Anisotropy", l.fogAnisotropy, 0.0f, 0.90f, "%.2f");
        AddSlider(rows, "Volumetric Sun Shafts", l.fogSunScale, 0.0f, 3.0f, "%.2f");
        AddSlider(rows, "Point-Light Fog Gain", l.fogLightScale, 0.0f, 3.0f, "%.2f");
        AddSlider(rows, "Fog Max Distance", l.fogMaxDistance, 1500.0f, 18000.0f, "%.0f u");
    } else if (tab == 3) {
        static const char* kSeasons[5] = {"Auto", "Spring", "Summer", "Autumn", "Winter"};
        AddCycle(rows, "World Season", kSeasons[std::clamp(l.season, 0, 4)], l.season != 0);
        AddToggle(rows, "3D Volumetric Snowpack", sim.snowVolumetric);
        AddSlider(rows, "Snow Buildup Max Depth", sim.snowMaxDepthU, 4.0f, 48.0f, "%.0f u");
        AddSlider(rows, "Snow Accumulation Rate", sim.snowAccumRate, 0.0f, 3.0f, "%.2fx");
        AddSlider(rows, "Avalanche Repose Slope", sim.snowAvalancheAng, 0.20f, 0.75f, "%.2f");
        AddCycle(rows, "Force Snow Override", st.menuSnow < 0.0f ? "Auto" : Fmt("%.0f%%", st.menuSnow * 100.0f), st.menuSnow >= 0.0f);
        AddCycle(rows, "Force Rain Override", st.menuRain < 0.0f ? "Auto" : Fmt("%.0f%%", st.menuRain * 100.0f), st.menuRain >= 0.0f);
        AddSlider(rows, "Surface Wetness", l.wetness, 0.0f, 1.0f, "%.2f");
        AddSlider(rows, "Surface Puddles", l.puddles, 0.0f, 1.0f, "%.2f");
        AddSlider(rows, "Surface Snow Cover", l.snow, 0.0f, 1.0f, "%.2f");
        AddSlider(rows, "Active Rain Ripples", l.rain, 0.0f, 1.0f, "%.2f");
    } else if (tab == 4) {
        AddToggle(rows, "DXR 1.2 Physical Water", l.water);
        AddSlider(rows, "Water Reflections", l.waterReflect, 0.0f, 1.5f, "%.2f");
        AddSlider(rows, "Underwater Caustics", l.waterCaustics, 0.0f, 3.0f, "%.2f");
        AddSlider(rows, "Beer-Lambert Absorption", l.waterAbsorb, 0.001f, 0.04f, "%.4f");
        AddSlider(rows, "Wave Sun Glint", l.waterGlint, 0.0f, 3.0f, "%.2f");
        AddSlider(rows, "Snell Refraction Blend", l.waterRefract, 0.0f, 1.0f, "%.2f");
        AddSlider(rows, "Caustic Cell Size", l.waterCausticCell, 20.0f, 180.0f, "%.0f u");
        AddToggle(rows, "Capture Water Bed Depth", l.waterBed);
        AddCycle(rows, "Water Diagnostic View", FmtI("View %d", l.waterView), l.waterView != 0);
    } else if (tab == 5) {
        AddSlider(rows, "Skin Subsurface Scatter", l.sss, 0.0f, 1.5f, "%.2f");
        AddSlider(rows, "Skin SSS Radius", l.sssWidth, 0.1f, 2.0f, "%.2f");
        AddToggle(rows, "2-Bone Terrain Foot IK", sim.ikFootEnabled);
        AddToggle(rows, "Spine & Head Gaze IK", sim.ikGazeEnabled);
        AddToggle(rows, "240 Hz XPBD Cloth & Hair", ev.skeletonXpbdEnabled != 0);
        AddSlider(rows, "XPBD Wind Force Scale", ev.xpbdWindScale, 0.0f, 3.0f, "%.2fx");
        AddSlider(rows, "XPBD Spring Stiffness", sim.physicsStiffness, 0.4f, 2.0f, "%.2fx");
        AddToggle(rows, "Ambient Occlusion", l.ao);
        AddSlider(rows, "AO Strength", l.aoStrength, 0.0f, 2.0f, "%.2f");
        AddToggle(rows, "Screen Contact Shadows", l.contactShadows);
        AddToggle(rows, "Soft Point Shadows", l.softShadows);
    } else if (tab == 6) {
        AddToggle(rows, "Custom RawNavGraph Pathing", sim.navCustomEnabled);
        AddToggle(rows, "Squad Tactical Combat AI", ev.tacticalSquadAi != 0);
        AddToggle(rows, "Precision Timed Parry", sim.timedParryEnabled);
        AddSlider(rows, "Timed Parry Window", ev.parryWindowMs, 60.0f, 450.0f, "%.0f ms");
        AddToggle(rows, "Dodge-Step i-Frames", ev.dodgeEnabled != 0);
        AddSlider(rows, "Dodge i-Frame Duration", ev.dodgeIFrameMs, 80.0f, 500.0f, "%.0f ms");
        AddSlider(rows, "Dodge Stamina Cost", ev.dodgeStaminaCost, 0.0f, 60.0f, "%.0f");
        AddSlider(rows, "Ledge Coyote Time", ev.coyoteTimeMs, 0.0f, 300.0f, "%.0f ms");
        AddSlider(rows, "Jump Input Buffer", ev.jumpBufferMs, 0.0f, 250.0f, "%.0f ms");
        AddToggle(rows, "Tactile Melee Hitstop", ev.hitstopEnabled != 0);
        AddSlider(rows, "Hitstop Intensity Scale", ev.hitstopScale, 0.0f, 2.0f, "%.2fx");
        AddToggle(rows, "Living 9-Hold Economy", ev.livingEconomyEnabled != 0);
        AddToggle(rows, "Weather Acoustic Stealth", ev.weatherStealthEnabled != 0);
        AddToggle(rows, "Thermal Survival Exposure", ev.thermalSurvivalEnabled != 0);
    } else if (tab == 7) {
        static const char* kCurves[9] = {"Game", "ACES Fitted", "ReinhardW", "RAW Hybrid", "AgX WideGamut", "GranTurismo", "Lottes", "Hable", "ACES 2.0 CAM"};
        static const char* kLuts[16] = {"Neutral", "Nordic Film", "Kodak 2383", "Cinema", "Vision3 500T", "Fuji Velvia", "Tarkovsky", "LomoChrome", "Oil Impasto", "Ink Hatch", "Pixel Bayer", "Watercolor", "Sony PVM", "NTSC VHS", "Aerochrome IR", "Trichrome Plate"};
        AddToggle(rows, "RAW Tonemap & FXAA", tm.enabled);
        AddCycle(rows, "Display Transform", kCurves[std::clamp(tm.curve, 0, 8)], true);
        AddCycle(rows, "Film Stock Grade", kLuts[std::clamp(int(tm.x[2] + 0.5f), 0, 15)]);
        AddSlider(rows, "Exposure Bias (EV)", tm.bias, -2.0f, 2.0f, "%+.2f");
        AddSlider(rows, "Auto-Exposure Key", tm.key, 0.08f, 0.85f, "%.2f");
        AddSlider(rows, "HDR Bloom Scale", tm.bloomScale, 0.0f, 1.5f, "%.2f");
        AddSlider(rows, "White Balance (Kelvin)", tm.colorTempK, 3500.0f, 9500.0f, "%.0f K");
        AddSlider(rows, "Oklab Saturation", tm.oklabSat, 0.0f, 2.0f, "%.2fx");
        AddSlider(rows, "Shadow Lift", tm.shadowLift, -0.15f, 0.15f, "%+.3f");
        AddSlider(rows, "Highlight Knee", tm.highlightKnee, 0.35f, 1.40f, "%.2f");
        AddSlider(rows, "RCAS Sharpen Strength", tm.sharpenStr, 0.0f, 2.0f, "%.2f");
        AddCycle(rows, "3D PNG LUT", FmtI("%d of ", tm.lutIndex) + FmtI("%d ", int(Tonemap_LutCount())) + Tonemap_LutName(tm.lutIndex));
        AddSlider(rows, "3D LUT Strength", tm.lutStrength, 0.0f, 1.0f, "%.2f");
        AddToggle(rows, "Film Emulsion", (tm.overlayMask & 1u) != 0u);
        AddToggle(rows, "Halation & Streak", (tm.overlayMask & 2u) != 0u);
        AddToggle(rows, "Lens Ghosts", (tm.overlayMask & 4u) != 0u);
        AddToggle(rows, "Optical Vignette", (tm.overlayMask & 32u) != 0u);
        AddToggle(rows, "35mm Film Grain", (tm.overlayMask & 64u) != 0u);
        AddToggle(rows, "RCAS Sharpen Pass", (tm.overlayMask & 256u) != 0u);
    } else if (tab == 8) {
        static const char* kSensors[4] = {"APS-C 24mm", "35mm Full-Frame", "MF 645 44mm", "MF 6x7 70mm"};
        static const char* kShapes[7]  = {"5-Blade", "6-Blade", "7-Blade", "9-Blade", "Circular", "Anamorphic 2x", "Petzval"};
        static const char* kCamModes[6] = {"Cinema Prime", "Tilt-Shift", "ARPG Isometric", "Anamorphic 2.39", "Petzval Swirl", "Vertical Rise"};
        AddToggle(rows, "Physical Thin-Lens DoF", l.dof);
        AddCycle(rows, "Sensor Format", kSensors[std::clamp(l.dofSensor, 0, 3)]);
        AddSlider(rows, "Focal Length", l.dofFocalMm, 24.0f, 200.0f, "%.0f mm");
        AddSlider(rows, "Aperture f-Stop", l.dofFStop, 1.4f, 16.0f, "f/%.1f");
        AddCycle(rows, "Aperture Blade Shape", kShapes[std::clamp(l.dofBokehShape, 0, 6)]);
        AddSlider(rows, "Bokeh Max Radius", l.dofRadius, 2.0f, 18.0f, "%.1f px");
        AddSlider(rows, "Specular Bokeh Boost", l.dofOrbBoost, 0.0f, 4.0f, "%.2fx");
        AddSlider(rows, "Far-Plane Scale", l.dofFarScale, 0.0f, 1.5f, "%.2fx");
        AddSlider(rows, "Near-Plane Scale", l.dofNearScale, 0.0f, 1.5f, "%.2fx");
        AddSlider(rows, "Focus Pull Speed", l.dofFocusSpeed, 0.02f, 0.30f, "%.2f");
        AddCycle(rows, "Camera Perspective", kCamModes[std::clamp(l.cameraMode, 0, 5)], l.cameraMode != 0);
        AddToggle(rows, "Sprint & Combat FOV Breath", ev.fovBreathEnabled != 0);
        AddSlider(rows, "FOV Breath Scale", ev.fovBreathScale, 0.0f, 2.5f, "%.2fx");
        AddToggle(rows, "Weather Lens Optics", l.weatherLens);
    } else if (tab == 9) {
        AddSlider(rows, "Skyrim GameHour (Sun/Moon)", ev.gameHour, 0.0f, 23.99f, "%.2f h");
        AddSlider(rows, "Skyrim TimeScale", ev.timeScale, 0.0f, 60.0f, "%.1fx");
        AddSlider(rows, "3rd-Person World FOV", ev.worldFov, 50.0f, 125.0f, "%.1f deg");
        AddSlider(rows, "1st-Person View FOV", ev.firstPersonFov, 50.0f, 125.0f, "%.1f deg");
        AddSlider(rows, "fShadowDistance:Display", ev.shadowDistance, 1500.0f, 16000.0f, "%.0f u");
        AddSlider(rows, "fInteriorShadowDistance", ev.interiorShadowDistance, 1500.0f, 8000.0f, "%.0f u");
        AddSlider(rows, "fShadowBiasScale:Display", ev.shadowBiasScale, 0.05f, 1.00f, "%.2f");
        AddSlider(rows, "fNearDistance:Display", ev.nearDistance, 5.0f, 25.0f, "%.1f u");
        AddSlider(rows, "fGrassStartFadeDistance", ev.grassFadeDistance, 2000.0f, 18000.0f, "%.0f u");
        AddSlider(rows, "fLODFadeOutMultObjects", ev.lodFadeObjects, 4.0f, 30.0f, "%.1fx");
        AddSlider(rows, "fLODFadeOutMultActors", ev.lodFadeActors, 4.0f, 30.0f, "%.1fx");
        AddSlider(rows, "fLightLODStartFade", ev.lightLodStartFade, 3500.0f, 28000.0f, "%.0f u");
        AddSlider(rows, "uMaxSkinnedTreesToRender", ev.maxSkinnedTrees, 16.0f, 512.0f, "%.0f");
        AddSlider(rows, "iMaxDesired:Particles", ev.maxParticles, 500.0f, 8192.0f, "%.0f");
        AddToggle(rows, "Dynamic PI Frame Governor", ev.dynamicGovernor != 0);
        AddSlider(rows, "Governor Target FPS", ev.targetFps, 30.0f, 240.0f, "%.0f fps");
        AddToggle(rows, "48kHz WASAPI Ambience", ev.liveAudioAmbience != 0);
        AddSlider(rows, "Procedural Ambience Gain", ev.liveAudioGain, 0.0f, 0.50f, "%.2f");
    } else {
        static const char* kDlss[6] = {"Off (FXAA+CAS)", "DLAA Transformer", "DLSS RayRecon", "DLSS Quality", "DLSS Balanced", "DLSS Perf"};
        AddCycle(rows, "Quality Preset Tier", kTierNames[std::clamp(st.hwTier, 0, 4)], true);
        AddCycle(rows, "NVIDIA Streamline", kDlss[std::clamp(raw::bridge::StreamlineHost::Get().GetMode(), 0, 5)]);
        AddToggle(rows, "NVIDIA Reflex Low-Latency", raw::bridge::StreamlineHost::Get().GetReflex());
        AddToggle(rows, "RAW GPU Neural Vibrance", raw::bridge::StreamlineHost::Get().GetDeepDvc());
        AddCycle(rows, "User Preset Slot", FmtI("Slot %d (S=Save, L=Load)", st.presetSlot), true);
        AddCycle(rows, "Save Both INIs Now", "Click or Press S", true);
        AddCycle(rows, "Load Selected Preset Slot", "Click or Press L", true);
        AddCycle(rows, "Reload All Shaders & INIs", "Click or Press R", true);
        AddToggle(rows, "Studio Dark Ground", sim.darkTheme);
        AddToggle(rows, "Reduced Motion Mode", sim.reducedMotion);
        AddCycle(rows, "Live Shader Target", kLivePasses[std::clamp(st.liveShaderPass, 0, 7)], true);
        AddCycle(rows, "Live Shader Language", st.liveShaderGlsl ? "GLSL 450 (SPIR-V)" : "HLSL 2021 (SM 6.6+)", st.liveShaderGlsl);
        AddCycle(rows, "Compile Clipboard Shader", "Click or Press Enter", true);
        AddCycle(rows, "Live Shader Status", HotReload_LiveStatus(), true);
    }
    return rows;
}

}  // namespace SB::Proxy
