// BridgeHook, lighting form: the engine lights the frame at the end of the opaque pass
// (docs/LIGHTING.md). Keys of [Lighting] in d3d11_proxy.ini:
//   Mode=1              0 the game's lighting, 1 ours matched to the game, 2 ours improved; F10 cycles
//   SoftShadows=1 GgxSpecular=1 VolumetricFog=1 ContactShadows=1 Ao=1   the improvements (Mode=2)
//   Cascades=1          the sun's shadow from the decoded cascades (0: the game's shadow mask)
//   View=0              1 world normals, 2 sun shadow, 3 ambient, 8 weather (wet, puddles, snow), 9 test control: the top-left quarter only
//   FogDensity FogAnisotropy FogLightScale FogSunScale FogMaxDistance SoftRange ContactLength AoStrength
//   ShadowMapSize=4096  one cascade's side (the game's iShadowMapResolution)
//   CaptureAfter=0      world frames before the capture set: each step holds Hold frames, then its
//   Hold=45             backbuffer and the match statistics go to CaptureDir (Scene names the files)
// Needs [D3D12Bridge] Enabled=1 Pass=lighting and [GBuffer] Enabled=1. Original work, MIT.
#include "BridgeHookState.h"
#include <dxgi.h>
#include "GBufferComplete.h"
#include "ProxyAPI.h"
#include "ProxyLog.h"
#include "SceneLights.h"
#include "GameComposite.h"
#include "HotReload.h"
#include "SceneGeometry.h"
#include "TxMode.h"
#include "Translate.h"
#include "Overlay.h"
#include "StreamlineHost.h"
#include "OcclusionCuller.h"
#include "WeatherDrive.h"
#include "Tonemap.h"
#include "../ui/RawStudioUi.h"
#include "../d3d12_bridge/HardwareProfile.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <direct.h>
#include <vector>

namespace SB::Proxy::hook
{
using raw::bridge::LightingTuning;
using raw::bridge::Shared;

namespace
{
int s_failures = 0;
UINT s_shadowSide = 4096;
bool s_handoverFlush = true;
bool s_weatherDriven = true;

// The surfaces the weather has built up, into the pass's tuning each frame (WeatherDrive.h; a copy of
// the tuning, so an ini reload in between is not lost).
void DriveWeather()
{
    static LARGE_INTEGER last{}, freq{};
    LARGE_INTEGER now;
    QueryPerformanceCounter(&now);
    if (!freq.QuadPart) QueryPerformanceFrequency(&freq);
    const double dt = last.QuadPart ? double(now.QuadPart - last.QuadPart) / double(freq.QuadPart) : 0.0;
    last = now;
    static float lastPos[3] = {};
    static bool hasLastPos = false;
    const auto& sf = SceneLights_Frame();
    if (sf.hasCamera) {
        if (hasLastPos) {
            const float dx = sf.posAdjust[0] - lastPos[0], dy = sf.posAdjust[1] - lastPos[1], dz = sf.posAdjust[2] - lastPos[2];
            if (dx*dx + dy*dy + dz*dz > 2500.0f * 2500.0f) WeatherDrive_OnTeleport();
        }
        lastPos[0] = sf.posAdjust[0]; lastPos[1] = sf.posAdjust[1]; lastPos[2] = sf.posAdjust[2];
        hasLastPos = true;
    }
    WeatherSurfaces w;
    if (!s_weatherDriven || !WeatherDrive_Step(dt, w) || !Bridge()) return;
    LightingTuning t = Cfg().light;
    t.wetness = w.wetness; t.puddles = w.puddles; t.snow = w.snow; t.rain = w.rain; t.weatherCloud = w.cloud;
    if (w.hasExt) { t.cloudWindX = w.windX; t.cloudWindY = w.windY; t.gameHour = w.gameHour; t.lightning = w.lightning; }
    raw::bridge::LightingPassTune(Bridge()->ActivePass(), t);
    static uint32_t logged = 0;
    if (logged++ % 240 == 0) Log("[Weather] surfaces: wetness %.3f, puddles %.3f, snow %.3f", w.wetness, w.puddles, w.snow);
}

} // namespace

void LightingApplyTuning()
{
    const LightingTuning& t = Cfg().light;
    if (Bridge()) raw::bridge::LightingPassTune(Bridge()->ActivePass(), t);
    if (Bridge()) {
        raw::bridge::RtTuning rt;
        rt.enabled = t.mode == 2 && t.rtShadows && TxMode_Get() == 1;
        rt.alpha = t.rtAlpha;
        rt.alphaRef = t.rtAlphaRef;
        rt.termDist = t.rtTermDist;
        rt.sky = t.rtSky;
        rt.skyLength = t.rtSkyLength;
        rt.reflect = t.rtReflect;
        rt.rest = t.rtRest;
        rt.restReuse = t.rtRestReuse;
        rt.farLod = t.rtFar;
        rt.debug = t.rtDebug != 0;
        rt.debugView = t.rtDebug;
        rt.omm = t.rtOmm;
        rt.materials = t.rtMaterials;
        rt.matSide = uint32_t(t.rtMatSide);
        rt.cache = t.rtCache;
        rt.cacheCell = t.rtCacheCell;
        rt.skin = t.rtSkin;
        rt.skinCull = t.rtSkinCull; rt.skinRatio = t.rtSkinRatio; rt.skinMin = t.rtSkinMin;
        rt.incremental = t.rtIncremental;
        rt.camSteps = t.rtCamSteps;
        rt.hwTier = t.hwTier;
        Bridge()->TuneRt(rt);
    }
    g_sceneGeometryActive = Cfg().enabled && t.rtShadows && TxMode_Get() == 1;
    SceneGeometry_SetAlpha(t.rtAlpha);
    SceneGeometry_SetMaterials(t.rtMaterials);
    SceneGeometry_SetSkin(t.rtSkin, t.rtSkinBones);
    SceneGeometry_SetActors(t.rtActors);
    SceneGeometry_SetActorView(t.rtActorView);
    SceneGeometry_SetSkinFilter(t.rtSkinFilter);
    SceneGeometry_SetAlphaFollow(t.rtAlphaFollow);
    SceneGeometry_SetSkinAlpha(t.rtSkinAlpha);
    const bool anyDebugView = (t.view != 0 || t.waterView != 0);
    GameComposite_Set({
        anyDebugView || (t.mode == 2 && t.ao),
        anyDebugView || (t.mode == 2 && t.volumetricFog && t.fogReplacesGame)
    });
}

void LoadLightingConfig(const std::string& ini)
{
    LightingTuning& t = Cfg().light;
    auto i = [&](const char* k, int d) { return GetPrivateProfileIntA("Lighting", k, d, ini.c_str()); };
    auto f = [&](const char* k, float d) {
        char buf[64]{};
        GetPrivateProfileStringA("Lighting", k, "", buf, sizeof(buf), ini.c_str());
        return buf[0] ? std::strtof(buf, nullptr) : d;
    };
    // Architectural Hardware Profiler (RTX 3060-5090, RDNA2-4, Arc):
    // Quality=-1 auto-detects from GPU architecture/VRAM; HwTier=-1 auto-selects adaptive ray/cloud tier (0..4).
    const raw::bridge::HardwareProfile hw = raw::bridge::DetectHardwareProfile();
    int quality = i("Quality", -1);
    if (quality < 0) {
        quality = hw.recommendedQuality;
    }
    const int hwTierIni = i("HwTier", -1);
    t.hwTier = (hwTierIni >= 0 && hwTierIni <= 4) ? hwTierIni : hw.tier;
    Log("[Lighting] GPU profile: '%s' (%u MB VRAM, %u cores) -> HwTier=%d, Quality=%d (recommended tx Workers=%u)",
        hw.gpuName.empty() ? "unknown" : hw.gpuName.c_str(), hw.vramMB, hw.logicalCores, t.hwTier, quality, hw.recommendedTxWorkers);
    int defRt = 1, defRtSky = 1, defRtRefl = 1, defRtFar = 1, defRtSkin = 1, defClouds = 1, defFog = 1;
    if (quality == 0) {
        defRt = 0; defRtSky = 0; defRtRefl = 0; defRtFar = 0; defRtSkin = 0; defClouds = 0; defFog = 0;
    } else if (quality == 1) {
        defRt = 1; defRtSky = 1; defRtRefl = 0; defRtFar = 0; defRtSkin = 0; t.rtSkyLength = 450.0f; t.rtBounce = 0.5f;
    } else if (quality == 2) {
        defRt = 1; defRtSky = 1; defRtRefl = 1; defRtFar = 0; defRtSkin = 1; t.rtSkyLength = 900.0f; t.rtBounce = 0.85f;
    } else if (quality == 3) {
        defRt = 1; defRtSky = 1; defRtRefl = 1; defRtFar = 1; defRtSkin = 1; t.rtSkyLength = 1400.0f; t.rtBounce = 1.0f; t.rtBounceInterior = 1.0f;
    } else if (quality >= 4) {
        defRt = 1; defRtSky = 1; defRtRefl = 1; defRtFar = 1; defRtSkin = 1; t.rtSkyLength = 2400.0f; t.rtBounce = 1.2f; t.rtBounceInterior = 1.15f; t.rtSkyStrength = 1.0f;
    }
    t.mode = i("Mode", 2);
    t.softShadows = i("SoftShadows", 0) != 0; t.ggxSpecular = i("GgxSpecular", 1) != 0;
    t.volumetricFog = i("VolumetricFog", defFog) != 0; t.contactShadows = i("ContactShadows", 0) != 0;
    t.rtShadows = i("RtShadows", defRt) != 0;   // on raw::tx only (docs/RAYTRACING.md)
    t.rtAlpha = i("RtAlpha", defRt) != 0;
    t.rtAlphaRef = f("RtAlphaRef", t.rtAlphaRef);
    t.rtTermDist = f("RtTermDist", t.rtTermDist);
    t.rtSky = i("RtSky", defRtSky) != 0;
    t.rtSkyStrength = f("RtSkyStrength", t.rtSkyStrength);
    t.rtSkyLength = f("RtSkyLength", t.rtSkyLength);
    t.rtBounce = f("RtBounce", t.rtBounce);
    t.rtBounceInterior = f("RtBounceInterior", t.rtBounceInterior);
    t.rtReflect = i("RtReflect", defRtRefl) != 0;
    t.rtRest = i("RtRest", defRt) != 0;
    t.rtRestReuse = i("RtRestReuse", defRt) != 0;
    t.rtFar = i("RtFar", defRtFar) != 0;
    t.rtDebug = i("RtDebug", 0);
    t.rtOmm = i("RtOmm", defRt) != 0;
    t.rtMaterials = i("RtMaterials", defRt) != 0;
    t.rtMatSide = i("RtMatSide", t.rtMatSide);
    t.rtCache = i("RtCache", defRt) != 0;
    t.rtCacheCell = f("RtCacheCell", t.rtCacheCell);
    t.rtSkin = i("RtSkin", defRtSkin) != 0;
    t.rtSkinCull = i("RtSkinCull", 1); t.rtSkinRatio = f("RtSkinRatio", t.rtSkinRatio); t.rtSkinMin = f("RtSkinMin", t.rtSkinMin);
    t.wetness = f("Wetness", t.wetness);
    t.snow = f("Snow", t.snow);
    // The game's weather drives Wetness, Puddles and Snow once the engine module reports it
    // (WeatherDrive.h); WeatherRain and WeatherSnow stand in for that report in tests.
    s_weatherDriven = i("WeatherDrive", 1) != 0;
    SceneLights_SetEngineLights(i("EngineLights", 1) != 0);   // raw_engine.dll's light list (SceneLights.cpp)
    WeatherDrive_SetTest(f("WeatherRain", -1.0f), f("WeatherSnow", -1.0f));
    WeatherTimes wt;
    wt.soakSeconds = f("WeatherSoakSeconds", wt.soakSeconds); wt.drySeconds = f("WeatherDrySeconds", wt.drySeconds);
    wt.puddleSeconds = f("WeatherPuddleSeconds", wt.puddleSeconds); wt.snowSeconds = f("WeatherSnowSeconds", wt.snowSeconds);
    wt.meltSeconds = f("WeatherMeltSeconds", wt.meltSeconds); wt.drainSeconds = f("WeatherDrainSeconds", wt.drainSeconds);
    WeatherDrive_SetTimes(wt);
    t.puddles = f("Puddles", t.puddles);
    t.rain = f("Rain", t.rain);
    t.distantLod = i("DistantLod", 1) != 0;
    t.envMap = i("EnvMap", 1) != 0;
    t.charLight = i("CharLight", 1) != 0;
    t.clouds = i("Clouds", defClouds) != 0; t.cloudCover = f("CloudCover", t.cloudCover);
    t.cloudBase = f("CloudBase", t.cloudBase); t.cloudThickness = f("CloudThickness", t.cloudThickness);
    t.cloudShadow = f("CloudShadow", t.cloudShadow); t.cloudDensity = f("CloudDensity", t.cloudDensity);
    t.cloudWindX = f("CloudWindX", t.cloudWindX); t.cloudWindY = f("CloudWindY", t.cloudWindY);
    t.cloudHistory = f("CloudHistory", t.cloudHistory);
    {   // RAW's tone map and exposure (Tonemap.h); keys in [Lighting] so a live edit reaches them
        TonemapSettings tm;
        tm.enabled = i("Tonemap", 1) != 0; tm.mode = i("Exposure", tm.mode); tm.bias = f("ExposureBias", tm.bias);
        tm.minLum = f("ExposureMinLum", tm.minLum); tm.maxLum = f("ExposureMaxLum", tm.maxLum); tm.key = f("ExposureKey", tm.key);
        tm.curve = i("ToneCurve", tm.curve); tm.white = f("ToneWhite", tm.white); tm.view = i("ToneView", 0);
        tm.adapt = f("ExposureAdapt", tm.adapt); tm.ref = f("ExposureRef", tm.ref);
        for (int k = 0; k < 6; ++k) { const std::string n = "ToneX" + std::to_string(k); tm.x[k] = f(n.c_str(), tm.x[k]); }
        tm.lutIndex = i("LutIndex", tm.lutIndex);
        tm.lutStrength = f("LutStrength", tm.lutStrength);
        tm.overlayMask = static_cast<uint32_t>(i("OverlayMask", static_cast<int>(tm.overlayMask)));
        tm.bloomScale = f("BloomScale", tm.bloomScale); tm.sharpenStr = f("SharpenStr", tm.sharpenStr);
        tm.grainStr = f("GrainStr", tm.grainStr); tm.vignetteStr = f("VignetteStr", tm.vignetteStr);
        tm.caStr = f("CaStr", tm.caStr); tm.radialBlurStr = f("RadialBlurStr", tm.radialBlurStr);
        tm.headbobStr = f("HeadbobStr", tm.headbobStr); tm.lensStr = f("LensStr", tm.lensStr);
        tm.colorTempK = f("ColorTempK", tm.colorTempK); tm.oklabSat = f("OklabSat", tm.oklabSat);
        tm.shadowLift = f("ShadowLift", tm.shadowLift); tm.highlightKnee = f("HighlightKnee", tm.highlightKnee);
        tm.aspectMode = std::clamp(int(i("AspectMode", tm.aspectMode)), 0, 7);
        Tonemap_Set(tm);
        {
            auto& sim = raw::ui::GetWorldSimTuning();
            auto wsI = [&](const char* k, int d) { return int(GetPrivateProfileIntA("WorldSim", k, d, ini.c_str())); };
            auto wsF = [&](const char* k, float d) { char b[64]{}; GetPrivateProfileStringA("WorldSim", k, "", b, sizeof b, ini.c_str()); return b[0] ? std::strtof(b, nullptr) : d; };
            sim.highPolyBodies = wsI("HighPolyBodies", sim.highPolyBodies ? 1 : 0) != 0;
            sim.nudityEnabled = wsI("NudityEnabled", sim.nudityEnabled ? 1 : 0) != 0;
            sim.gaitStyleMode = std::clamp(wsI("GaitStyleMode", sim.gaitStyleMode), 0, 3);
            sim.breastStiffness = std::clamp(wsF("BreastStiffness", sim.breastStiffness), 0.4f, 2.0f);
            sim.gluteStiffness = std::clamp(wsF("GluteStiffness", sim.gluteStiffness), 0.4f, 2.0f);
            sim.softBodyGravity = std::clamp(wsF("SoftBodyGravity", sim.softBodyGravity), 0.0f, 2.0f);
            sim.particleElementMode = std::clamp(wsI("ParticleElementMode", sim.particleElementMode), 0, 8);
            sim.windFlowFlora = wsI("WindFlowFlora", sim.windFlowFlora ? 1 : 0) != 0;
            sim.destructionActive = wsI("DestructionActive", sim.destructionActive ? 1 : 0) != 0;
            sim.havokHighFpsClamp = wsI("HavokHighFpsClamp", sim.havokHighFpsClamp ? 1 : 0) != 0;
        }
        t.rawlss5 = i("Rawlss5", t.rawlss5 ? 1 : 0) != 0;
        t.dof = i("Dof", t.dof ? 1 : 0) != 0; t.dofMaxDist = f("DofMaxDist", t.dofMaxDist);
        t.dofRadius = f("DofRadius", t.dofRadius); t.dofOrbBoost = f("DofOrbBoost", t.dofOrbBoost);
        t.dofSensor = i("DofSensor", t.dofSensor); t.dofFocalMm = f("DofFocalMm", t.dofFocalMm);
        t.dofFStop = f("DofFStop", t.dofFStop); t.dofBokehShape = i("DofBokehShape", t.dofBokehShape);
        t.cameraMode = i("CameraMode", t.cameraMode);
        t.dofNearScale = f("DofNearScale", t.dofNearScale); t.dofFarScale = f("DofFarScale", t.dofFarScale);
        t.dofNearBleed = f("DofNearBleed", t.dofNearBleed); t.dofFocusSpeed = f("DofFocusSpeed", t.dofFocusSpeed);
        t.weatherLens = i("WeatherLens", t.weatherLens ? 1 : 0) != 0;
        raw::bridge::StreamlineHost::Get().SetMode(i("DlssMode", raw::bridge::StreamlineHost::Get().GetMode()));
        raw::bridge::StreamlineHost::Get().SetReflex(i("Reflex", 1) != 0);
        raw::bridge::StreamlineHost::Get().SetDeepDvc(i("DeepDvc", 0) != 0);
        raw::bridge::StreamlineHost::Get().SetHiZCallback([](const float* mip0, uint32_t w, uint32_t h, const float w2c[16], const float cam[3]) {
            OcclusionCuller::Get().UpdateHiZFromGpu(mip0, w, h, w2c, cam);
        });
    }
    t.water = i("Water", 1) != 0; t.waterReflect = f("WaterReflect", t.waterReflect); t.waterCaustics = f("WaterCaustics", t.waterCaustics);
    t.waterAbsorb = f("WaterAbsorb", t.waterAbsorb); t.waterGlint = f("WaterGlint", t.waterGlint);
    t.waterCausticCell = f("WaterCausticCell", t.waterCausticCell); t.waterView = i("WaterView", 0);
    t.waterRefract = f("WaterRefract", t.waterRefract); t.waterBed = i("WaterBed", 1) != 0;
    t.sss = f("Sss", t.sss); t.sssWidth = f("SssWidth", t.sssWidth);
    t.season = i("Season", t.season);
    t.rtSkinBones = i("RtSkinBones", 10);
    t.rtActors = i("RtActors", 1) != 0;
    t.rtActorView = i("RtActorView", 1) != 0;
    t.rtIncremental = i("RtIncremental", 1) != 0;
    t.rtSkinFilter = i("RtSkinFilter", 0);
    t.rtAlphaFollow = i("RtAlphaFollow", 1) != 0;
    t.rtSkinAlpha = i("RtSkinAlpha", 1) != 0;
    t.rtCamSteps = i("RtCamSteps", 0) != 0;
    raw::bridge::g_deterministic = i("Deterministic", 0) != 0;   // test switch: pinned noise seeds (D3D12Bridge.h)
    if (raw::bridge::g_deterministic) Log("[Lighting] Deterministic=1: the bridge's noise seeds are pinned (a test setting)");
    t.ao = i("Ao", 1) != 0; t.fogReplacesGame = i("FogReplacesGame", 1) != 0; t.cascades = i("Cascades", 0) != 0; t.view = i("View", 0);
    // Cascades=0: the sun's shadow is the game's own filtered mask (match dE76 2.23 against 2.53 with
    // our cascade lookup, which also drew hard twig streaks on the ground).
    t.fogDensity = f("FogDensity", t.fogDensity); t.fogAnisotropy = f("FogAnisotropy", t.fogAnisotropy);
    t.fogLightScale = f("FogLightScale", t.fogLightScale); t.fogSunScale = f("FogSunScale", t.fogSunScale);
    t.fogMaxDistance = f("FogMaxDistance", t.fogMaxDistance); t.softRange = f("SoftRange", t.softRange);
    t.contactLength = f("ContactLength", t.contactLength); t.aoStrength = f("AoStrength", t.aoStrength);
    Cfg().lightCaptureAfter = i("CaptureAfter", 0);
    Cfg().lightHold = i("Hold", 45);
    s_shadowSide = static_cast<UINT>(i("ShadowMapSize", 4096));
    s_handoverFlush = i("HandoverFlush", 1) != 0;   // docs/LIGHTING.md: the indoor cost
    Cfg().lightDump = i("Dump", 0) != 0;
    Cfg().harness = i("Harness", 0) != 0;
    char text[MAX_PATH]{};
    GetPrivateProfileStringA("Lighting", "CaptureDir", "", text, MAX_PATH, ini.c_str());
    Cfg().lightCaptureDir = text;
    GetPrivateProfileStringA("Lighting", "Scene", "scene", text, MAX_PATH, ini.c_str());
    Cfg().lightScene = text;
    g_sceneLightsActive = Cfg().enabled;
    LightingMakeSteps();
    Log("[Lighting] config: mode %d, soft %d ggx %d fog %d contact %d ao %d cascades %d, capture after %d", t.mode, t.softShadows,
        t.ggxSpecular, t.volumetricFog, t.contactShadows, t.ao, t.cascades, Cfg().lightCaptureAfter);
}

bool LightingEnsure()
{
    raw::bridge::D3D12Bridge* b = Bridge();
    if (!b || Cfg().light.mode <= 0) return false;
    auto* pi = PG_GetProxyInterface();
    ID3D11Texture2D* bb = nullptr;
    if (!pi || !pi->device || !pi->context || !pi->swapChain || FAILED(pi->swapChain->GetBuffer(0, IID_PPV_ARGS(&bb))) || !bb) return false;
    D3D11_TEXTURE2D_DESC d{};
    bb->GetDesc(&d);
    bb->Release();
    if (b->Ready()) {
        if (b->Config().width == d.Width && b->Config().height == d.Height) return b->Config().lightingPass;
        // The swap chain was resized: every shared target is the old size, so the bridge is made again.
        Log("[Lighting] backbuffer now %ux%u (bridge %ux%u): making the bridge again", d.Width, d.Height, b->Config().width, b->Config().height);
        b->Shutdown();
    }
    if (s_failures >= 3 || !GBuffer_Textures().albedo) return false;
    LightingLogGeometry(pi->swapChain, d);
    raw::bridge::BridgeConfig c;
    c.width = d.Width; c.height = d.Height;
    c.colorFormat = DXGI_FORMAT_R16G16B16A16_FLOAT;
    c.normalFormat = DXGI_FORMAT_R8G8B8A8_UNORM;
    c.motionFormat = DXGI_FORMAT_R16G16_FLOAT;
    c.debugLayer = Cfg().debugLayer;
    c.passRetireMs = static_cast<DWORD>(Cfg().retireTimeoutMs);
    c.lightingPass = true;
    c.shadowMapSize = s_shadowSide;
    c.handoverFlush = s_handoverFlush;
    if (TxMode_Get() == 1) {
        // The game runs on raw::tx: the passes run on the layer's own device and queue.
        void* d12 = nullptr;
        void* q12 = nullptr;
        raw::tx::GetNative(pi->device, &d12, &q12);
        c.layer.device = static_cast<ID3D12Device*>(d12);
        c.layer.queue = static_cast<ID3D12CommandQueue*>(q12);
        c.layer.native = &raw::tx::NativeResource;
        c.layer.prepare = &raw::tx::PrepareForHost;
    }
    if (!b->Initialize(pi->device, pi->context, c, &Log)) { ++s_failures; return false; }
    LightingApplyTuning();
    return true;
}

bool LightingAtOpaque(ID3D11DeviceContext* real, ID3D11Resource* sceneHdr)
{
    raw::bridge::D3D12Bridge* b = Bridge();
    if (!b || !b->Ready() || !sceneHdr) return false;
    SceneLights_SetCamera(real);
    const GBufferTextures g = GBuffer_Textures();
    ID3D11Texture2D* mask = SceneLights_ShadowMask();
    b->CaptureSurface(g.albedo, g.specular, mask ? mask : g.albedo, g.emissive);
    if (ID3D11Texture2D* cascades = SceneLights_Cascades()) b->CaptureShadows(cascades);
    raw::bridge::SceneLighting l = SceneLights_Frame();
    if (!mask)
        for (uint32_t k = 0; k < l.lightCount; ++k) l.lights[k].shadowChannel = -1;
    b->SetLighting(l);
    if (TxMode_Get() == 1) {
        if (auto* pi = PG_GetProxyInterface(); pi && pi->device) {
            const auto& sim = raw::ui::GetWorldSimTuning();
            if (sim.geomSubdivLevel > 0) {
                const float curv = sim.geomCurvature;
                const float disp = sim.geomDisplaceScale * 0.08f;
                // Keep static vertex snow-lift at 0.0u so Z-prepass, Havok doors, and adjacent cell borders stay
                // bit-exact (3D sastrugi snowdrift relief & overhang rims run in Lighting.hlsl without shifting mesh vertices).
                raw::tx::SetSubdivParams(pi->device, curv, 0.0f, disp);
            }
            // Wave 35: Push live planetary time, gravity, Nirn dual-moon tides & Beaufort sea state into raw::tx
            // so Skyrim's water geometry physically tessellates (1->16 / 1->4) and rolls in real 3D!
            struct WorldSimWaterPod {
                uint32_t simTicks, actorsTracked, navMeshesLoaded, navVertsLoaded, navTrisLoaded;
                uint8_t  activeDirective, tacticalAction, attackTokensUsed, navReady;
                float    expectedPayoff, strideDampMult, snowDepthU, windSpeed;
                float    ambientTempC, coreWarmth, shiverIntensity, staminaRegenMult;
                float    physicsSubstepMs, acousticRt60Sec, acousticLowPassHz;
                uint8_t  physicsSubsteps, acousticEnvClass, freezingRisk, marketTier;
                float    economyBuyMult, lockOnFovDeg, largestSaveMb;
                uint32_t totalSavesFound;
                uint8_t  camLockedOn, saveBloatWarn, squadMstComps, squadMstRounds;
                float    squadSpanLengthU;
                float    synopticHpa, adaptiveQuality, synopticCloud, synopticRain, synopticSnow, synopticLightning;
                float    gravityMps2, tideHeightU, tideVelocityMs, springTide01, beaufortScale, swellDirX, swellDirY, simClockSec;
            };
            using WaterTelFn = int (*)(WorldSimWaterPod*);
            static HMODULE s_wMod = nullptr;
            static WaterTelFn s_wFn = nullptr;
            if (!s_wFn) {
                if (!s_wMod) s_wMod = GetModuleHandleA("raw_engine.dll");
                if (s_wMod) s_wFn = reinterpret_cast<WaterTelFn>(GetProcAddress(s_wMod, "RAW_GetWorldSimTelemetry"));
            }
            static LARGE_INTEGER s_wFreq{}, s_wStart{};
            if (!s_wFreq.QuadPart) { QueryPerformanceFrequency(&s_wFreq); QueryPerformanceCounter(&s_wStart); }
            LARGE_INTEGER wNow{};
            QueryPerformanceCounter(&wNow);
            float wTime = (s_wFreq.QuadPart > 0) ? float(double(wNow.QuadPart - s_wStart.QuadPart) / double(s_wFreq.QuadPart)) : 0.0f;
            const bool isCoastalSea = !l.isInterior && std::abs(l.waterHeight - (-14000.0f)) < 350.0f;
            float wGrav = 9.80665f, wTide = 0.0f, wBeauf = isCoastalSea ? 2.2f : 0.45f, wSx = 0.866f, wSy = 0.500f;
            WorldSimWaterPod wp{};
            if (s_wFn && s_wFn(&wp) && wp.simTicks > 0u) {
                if (wp.simClockSec > 0.0f) wTime = wp.simClockSec;
                if (wp.gravityMps2 > 1.0f) wGrav = wp.gravityMps2;
                // Apply ocean tides & heavy Beaufort swell geometry strictly on coastal sea-level water (Z ~ -14000u).
                // Inland Whiterun stone basins & Riverwood streams stay gently rippled so pools never empty or flood masonry!
                wTide  = isCoastalSea ? std::clamp(wp.tideHeightU * 0.25f, -6.0f, 6.0f) : 0.0f;
                wBeauf = l.isInterior ? 0.25f : (isCoastalSea ? wp.beaufortScale : std::min(wp.beaufortScale, 0.55f));
                wSx    = wp.swellDirX;
                wSy    = wp.swellDirY;
            } else if (l.isInterior) {
                wBeauf = 0.25f;
            }
            raw::tx::SetWaterWaveState(pi->device, wTime, wGrav, wTide, wBeauf, wSx, wSy);
            // The shallow-water field drives water geometry in world space (TxSubdiv) from the next water draw on.
            static const int s_waterField = GetPrivateProfileIntA("RAW", "WaterFieldGeometry", 1, "d3d11_proxy.ini");
            const auto& camF = SceneLights_Frame();
            void* fieldBuf = nullptr;
            float fx = 0.0f, fy = 0.0f, fspan = 0.0f;
            if (s_waterField != 0 && camF.hasCamera && b && b->WaterField(&fieldBuf, &fx, &fy, &fspan)) {
                raw::tx::SetWaterSimField(pi->device, fieldBuf, fx, fy, fspan,
                                          camF.posAdjust[0], camF.posAdjust[1], camF.posAdjust[2]);
            } else {
                raw::tx::SetWaterSimField(pi->device, nullptr, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f);
            }
        }
    }
    b->SetRtDraws(SceneGeometry_Take());
    raw::bridge::PassConstants k = Cfg().k;
    return b->Execute(sceneHdr, sceneHdr, k);
}

void LightingCaptureBed(ID3D11Resource* depth)
{
    raw::bridge::D3D12Bridge* b = Bridge();
    const LightingTuning& t = Cfg().light;
    if (b && b->Ready() && t.mode == 2 && t.water && t.rtShadows && t.waterBed) b->CaptureBedDepth(depth);
}

void LightingCapturePreWater(ID3D11Resource* sceneHdr)
{
    raw::bridge::D3D12Bridge* b = Bridge();
    const LightingTuning& t = Cfg().light;
    if (b && b->Ready() && t.mode == 2 && t.water && t.rtShadows && t.waterRefract > 0.0f) b->CapturePreWater(sceneHdr);
}

bool LightingAtWater(ID3D11DeviceContext* real, ID3D11Resource* sceneHdr, bool water)
{
    raw::bridge::D3D12Bridge* b = Bridge();
    const LightingTuning& t = Cfg().light;
    // Never let RtWater overwrite Lighting Debug Views (1..36, e.g. view_motion_outline=35, view_normals=1)
    // on streams/lakes; skip skin SSS on all Lighting/Water debug views as well.
    if (t.view != 0 && t.waterView == 0) water = false;
    water = water && t.water;
    const float sssAmt = (t.view != 0 || t.waterView != 0) ? 0.0f : t.sss;
    if (!b || !b->Ready() || !sceneHdr || t.mode != 2 || !t.rtShadows || (!water && sssAmt <= 0.0f)) return false;
    ID3D11Texture2D* layer = GBuffer_Textures().layer;
    if (!layer) return false;
    // The composite's targets are still bound; the game binds its next ones right after this.
    real->OMSetRenderTargets(0, nullptr, nullptr);
    const bool ran = b->ExecuteWater(sceneHdr, layer, water, t.sssWidth, sssAmt);
    static uint32_t runs = 0, misses = 0;
    (ran ? runs : misses)++;
    if ((runs + misses) % 600 == 1) Log("[RT] after water (water %d, skin scattering %.2f): ran %u frames, did not run %u", water ? 1 : 0, t.sss, runs, misses);
    return ran;
}

void LightingOnPresent(bool worldFrame)
{
    if ((GetAsyncKeyState(VK_CONTROL) & 0x8000) != 0 && (GetAsyncKeyState(VK_F10) & 1) != 0) {
        Cfg().light.mode = (Cfg().light.mode + 1) % 3;
        LightingApplyTuning();
        Log("[Lighting] Ctrl+F10: mode %d", Cfg().light.mode);
    }
    HotReload_OnPresent();
    DriveWeather();
    Overlay_Draw();
    SceneGeometry_Drop();   // draws of a frame that never reached the bridge (it was off, or not yet made)
    LightingScheduleOnPresent(worldFrame);
}

} // namespace SB::Proxy::hook
