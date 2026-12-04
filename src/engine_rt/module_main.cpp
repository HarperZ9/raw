// raw_engine.dll: the RAW engine runtime, loaded by the proxy from [Modules] Load. Original work, MIT.
//
// d3d11_proxy.ini, [EngineRT]:
//   CallGraph=1        decode the game's code once in a background thread (rt_callgraph.cpp)
//   VTrace=1           trace the vtables listed in engine_rt_vtrace.tsv (rt_vtrace.cpp)
//   GpuTiming=1       GPU timestamps per pass, reported by every measure (rt_passes.cpp)
//   Weather=1         Sky and TESWeather read each present, fed to the proxy's PG_SetWeatherState (rt_weather.cpp)
//   LiveState=1       lights, the view and the shader manager's state each present (rt_livestate.cpp, rt_view.cpp)
//   Emitters=1        glowing effect and particle draws join the light list (rt_emitters.cpp)
//   OutDir=raw_engine_out
// Inputs beside the game: raw_versions\skyrimse-<version>.tsv, the address table for each supported runtime
// (rt_version.h; data/versions in the repository), and engine_rt_vtrace.tsv (class, vtable rva, slot count) for VTrace.
// The running exe picks its table by file version, PE time stamp and image size; with no match nothing is hooked.
#include <windows.h>

#include <algorithm>
#include <cstdarg>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>
#include <thread>

#include "ProxyAPI.h"
#include "rt_adaptive_audio_director.h"
#include "rt_audio_bridge.h"
#include "rt_boot_selfcheck.h"
#include "rt_callgraph.h"
#include "rt_combat_ai.h"
#include "rt_combat_impact.h"
#include "rt_console_diag.h"
#include "rt_control.h"
#include "rt_core_fixes.h"
#include "rt_crash_forensics.h"
#include "rt_depth_topology.h"
#include "rt_economy_ledger.h"
#include "rt_engine_health.h"
#include "rt_forensics.h"
#include "rt_frame_governor.h"
#include "rt_gui_bridge.h"
#include "rt_hotkey_router.h"
#include "rt_live_config.h"
#include "rt_live_dashboard.h"
#include "rt_memory_guards.h"
#include "rt_mod_load_audit.h"
#include "rt_movement_combat.h"
#include "rt_npc_behavior.h"
#include "rt_profile_presets.h"
#include "rt_safe_recovery.h"
#include "rt_save_papyrus_guard.h"
#include "rt_sdk_bridge.h"
#include "rt_shader_hotreload.h"
#include "rt_softbody.h"
#include "rt_stealth_survival.h"
#include "rt_telemetry_recorder.h"
#include "rt_terrain_lod.h"
#include "rt_world_sim.h"
#include "rt_papyrus.h"
#include "rt_passes.h"
#include "rt_vtrace.h"
#include "rt_livestate.h"
#include "rt_view.h"
#include "rt_weather.h"
#include "rt_version.h"
#include "rt_patch.h"
#include "RawAnimGraph.h"
#include "RawScriptVm.h"
#include "RawOverrideRegistry.h"

namespace {

raw::rt::Image g_img;
std::string g_dir, g_out;
std::vector<raw::rt::RefTarget> g_refs;

std::string GameDir() {
    char p[MAX_PATH];
    GetModuleFileNameA(nullptr, p, MAX_PATH);
    std::string s(p);
    return s.substr(0, s.rfind('\\') + 1);
}

int IniInt(const char* key, int def) {
    return GetPrivateProfileIntA("EngineRT", key, def, (g_dir + "d3d11_proxy.ini").c_str());
}

void Log(const char* fmt, ...) {
    FILE* f = std::fopen((g_out + "\\engine_rt.log").c_str(), "a");
    if (!f) return;
    va_list a;
    va_start(a, fmt);
    std::vfprintf(f, fmt, a);
    va_end(a);
    std::fputc('\n', f);
    std::fclose(f);
}

uint32_t Hex(const std::string& s) { return uint32_t(std::stoul(s, nullptr, 16)); }

std::vector<raw::rt::VTraceClass> LoadVTrace() {
    std::vector<raw::rt::VTraceClass> out;
    std::ifstream in(g_dir + "engine_rt_vtrace.tsv");
    std::string line;
    while (std::getline(in, line)) {
        std::istringstream ss(line);
        std::string name, vt, n;
        if (!std::getline(ss, name, '\t') || !std::getline(ss, vt, '\t') || !std::getline(ss, n)) continue;
        if (vt.rfind("0x", 0) != 0) continue;
        out.push_back({name, Hex(vt), uint32_t(std::stoul(n))});
    }
    return out;
}

void OnPresent(ID3D11DeviceContext* ctx, IDXGISwapChain* sc) {
    static bool s_deferredRan = false;
    static uint32_t s_presentCount = 0;
    if (!s_deferredRan && ++s_presentCount == 30) {
        s_deferredRan = true;
        if (const uint32_t n = raw::rt::ResolveDeferredSingletons(g_img); n > 0) {
            Log("version: deferred first-frame RTTI singleton scan resolved %u singletons", n);
            raw::rt::ViewInit(g_img);
            raw::rt::SoftBodyInit(g_img);
        }
    }
    raw::rt::HavokFixOnPresent();
    // Wave 39: Skeleton/IK/XPBD physics now runs strictly post-Havok / pre-skinning in Main::Draw (0x6565B0);
    // SoftBodyOnPresent() is intentionally removed from OnPresent() to prevent double-stepping or post-draw drift.
    raw::rt::VTraceOnPresent();
    raw::rt::ControlOnPresent(ctx, sc);
    raw::rt::MemoryGuardsOnPresent();
    raw::rt::TerrainLodOnPresent();
    {
        static uint8_t s_lastTfc = 0;
        static uint32_t s_tfcLogFrames = 0;
        raw::rt::RawTerrainLodTelemetry tl{};
        if (RAW_GetTerrainLodTelemetry(&tl)) {
            if (tl.tfcActive != s_lastTfc || (tl.tfcActive && (++s_tfcLogFrames % 300u) == 1u)) {
                s_lastTfc = tl.tfcActive;
                if (!tl.tfcActive) s_tfcLogFrames = 0;
                Log("[TerrainLOD] tfc=%u bypass_tvdt=%u full_refreshes=%u grid=[%d,%d] lod_bands=[%.0f,%.0f,%.0f,%.0f]",
                    tl.tfcActive, tl.bypassTvdtLive, tl.tfcFullRefreshes, tl.gridCenterX, tl.gridCenterY,
                    tl.lodBandStarts[0], tl.lodBandStarts[1], tl.lodBandStarts[2], tl.lodBandStarts[3]);
            }
        }
    }
    raw::rt::DepthTopologyOnPresent();
    raw::rt::WorldSimOnPresent();
    {
        raw::rt::EngineView evImpact{};
        RAW_EngineView(&evImpact);
        raw::rt::CombatImpactOnPresent(evImpact.menuPaused != 0u);
    }
    raw::rt::MovementCombatOnTick();
    raw::rt::LiveConfigOnPresent([](const char* msg) { Log("%s", msg); });
    raw::rt::AudioBridgeOnPresent();
    raw::rt::CrashForensicsOnPresent();
    raw::rt::NpcBehaviorOnPresent();
    raw::rt::EngineHealthOnPresent();
    raw::rt::ProfilePresetsOnPresent();
    raw::rt::ShaderHotReloadOnPresent();
    raw::rt::LiveDashboardOnPresent();
    raw::rt::HotkeyRouterOnPresent();
    raw::rt::ConsoleDiagOnPresent();
    {
        static uint32_t s_sovTick = 0;
        static raw::assets::OverrideRegistry s_ovReg;
        static bool s_ovLoaded = false;
        static uint32_t s_ovReloads = 0;
        if (!s_ovLoaded) {
            std::string ovErr;
            const bool okOv = s_ovReg.LoadManifestFile(g_dir + "Data\\raw_overrides\\manifest.json", &ovErr);
            Log("[SovereignOverrides] LoadManifestFile ok=%d entries=%zu err=%s", okOv ? 1 : 0, s_ovReg.Count(), ovErr.c_str());
            s_ovLoaded = true;
        }
        if ((++s_sovTick % 120u) == 1u) {
            raw::rt::RawAnimGraph::Instance().PollHotReload(g_dir + "raw_anims");
            s_ovReloads += s_ovReg.PollHotReload(g_dir + "Data\\raw_overrides", false).TotalChanges();
        }
        RAW_ScriptVmTick(0.016667f, float(s_sovTick) * 0.016667f, (g_dir + "raw_scripts").c_str());
        raw::script::VmTelemetry vmTel{};
        RAW_ScriptVmGetTelemetry(&vmTel);
        raw::rt::CombatFsmDrive drv{};
        drv.blocking = (GetAsyncKeyState(VK_RBUTTON) & 0x8000) != 0;
        drv.attacking = (GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0;
        drv.dodging = (GetAsyncKeyState(VK_LMENU) & 0x8000) != 0;
        drv.dodgeDir = ((GetAsyncKeyState('A') & 0x8000) != 0) ? 3 : (((GetAsyncKeyState('D') & 0x8000) != 0) ? 4 : 1);
        drv.vmParryBoost01 = vmTel.parryBoost;
        drv.vmPoiseShield01 = vmTel.poiseShield;
        raw::rt::RawAnimGraph::Instance().SetCombatDrive(drv);
        const auto animS = raw::rt::RawAnimGraph::Instance().StepAndEvaluate(0.016667f);
        if ((s_sovTick % 180u) == 60u) {
            Log("[SovereignStack] AnimFSM clips=%u state=%u trans=%u evals=%llu armR=%.3f pelvisDz=%.3f | RawVM scripts=%u mops=%.1f parry=%.2f dodge=%.2f poise=%.2f | Overrides=%zu reloads=%u",
                animS.activeClips, unsigned(animS.activeState), animS.transitions, (unsigned long long)animS.evalCount,
                animS.rightArmPitchRad, animS.pelvisDz, vmTel.loadedScripts, vmTel.benchMopsPerSec,
                vmTel.parryBoost, vmTel.dodgeImpulse, vmTel.poiseShield, s_ovReg.Count(), s_ovReloads);
        }
    }
    {
        static LARGE_INTEGER s_qpcFreq{};
        static LARGE_INTEGER s_prevQpc{};
        LARGE_INTEGER nowQpc{};
        if (s_qpcFreq.QuadPart == 0) QueryPerformanceFrequency(&s_qpcFreq);
        QueryPerformanceCounter(&nowQpc);
        if (s_prevQpc.QuadPart != 0 && s_qpcFreq.QuadPart > 0) {
            const double frameMs = double(nowQpc.QuadPart - s_prevQpc.QuadPart) * 1000.0 / double(s_qpcFreq.QuadPart);
            raw::rt::SavePapyrusGuardOnPresent(frameMs);
            raw::rt::AudioDirectorOnPresent(static_cast<float>(frameMs * 0.001));
            raw::rt::FlightRecorderOnPresent(frameMs);
            raw::rt::FrameGovernorOnPresent(frameMs);
        }
        s_prevQpc = nowQpc;
    }
    {
        static uint32_t s_liveLogTick = 0;
        if ((++s_liveLogTick % 300u) == 150u) {
            const auto sk = raw::rt::GetSkeletonPhysicsStats();
            if (sk.mainDrawHookActive) {
                Log("[SkeletonPhysics] Main::Draw hook active; actors=%u, ikBones=%u, xpbdBones=%u, updatedNodes=%u, runs=%llu",
                    sk.activeActors, sk.lastFrameIkBones, sk.lastFrameXpbdBones, sk.lastFrameUpdated,
                    (unsigned long long)sk.totalHooksRun);
            }
            raw::rt::GameplayHookTelemetry gp{};
            if (raw::rt::GameplayHooksGetStats(&gp) && gp.hooksActive) {
                Log("[GameplayHooks] mask=0x%02X hits=%u parries=%u guardBreaks=%u counterHits=%u ai(atk=%u blk=%u bash=%u) barter=%u",
                    gp.hooksActive, gp.hitsProcessed, gp.timedParries, gp.guardBreaks, gp.counterHits,
                    gp.aiAttackEvals, gp.aiBlockEvals, gp.aiBashEvals, gp.barterOpens);
            }
            raw::rt::StealthSurvivalTelemetry ss{};
            if (raw::rt::StealthSurvivalGetTelemetry(&ss) && (ss.sneakHookActive || ss.staminaGmstBound)) {
                Log("[StealthSurvival] sneakHook=%u checks=%u masked=%u crunch=%u warmth=%.1f wet=%.2f chill=%.1fC stamMult=%.2f hearth=%.2f acEnv=%u rt60=%.2fs",
                    ss.sneakHookActive, ss.sneakChecksTotal, ss.sneakMaskedCount, ss.sneakCrunchCount,
                    ss.coreWarmth, ss.wetness01, ss.windChillC, ss.staminaRegenMult,
                    ss.hearthProximity01, ss.acousticEnvKind, ss.acousticRt60Sec);
            }
            raw::rt::CombatImpactTelemetry ci{};
            if (raw::rt::CombatImpactGetTelemetry(&ci)) {
                Log("[CombatImpact] hitstopVerified=%u active=%u triggers=%u skippedSlowTime=%u decalsActive=%u/%u timeScale=%.2f",
                    ci.hitstopVerified, ci.hitstopActive, ci.hitstopTriggers, ci.hitstopSkipped,
                    ci.decalsActiveNow, ci.decalsTotal, ci.currentTimeScale);
            }
            raw::rt::EconomyLedgerTelemetry ec{};
            if (raw::rt::EconomyLedgerGetTelemetry(&ec) && ec.initialized) {
                Log("[EconomyLedger] hold=%s tier=%u days=%u doy=%u buy=%.2f sell=%.2f scarcity=%.2f caravanDisrupt=%.2f trades=%u queries=%u saves=%u npc(dir=%u sh=%.2f torch=%.2f alert=%.2f)",
                    raw::rt::SkyrimHoldName(static_cast<raw::rt::SkyrimHold>(ec.activeHold)),
                    ec.marketTier, ec.daysSimulated, ec.dayOfYear, ec.buyPriceMult, ec.sellPriceMult,
                    ec.scarcity01, ec.caravanDisruption01, ec.totalPlayerTrades, ec.barterQueries, ec.jsonSaves,
                    ec.npcDirective, ec.npcShelterUrgency01, ec.npcTorchNeed01, ec.npcAlertness01);
            }
            raw::rt::MovementCombatTelemetry mc{};
            if (raw::rt::MovementCombatGetTelemetry(&mc) && mc.verified) {
                Log("[MovementCombat] dodges=%u evaded=%u lowStam=%u sprint=%u drawn=%u baseFov=%.1f fovOff=+%.2f resyncs=%u",
                    mc.dodgesTriggered, mc.evadedHits, mc.dodgesRejectedStam, mc.sprintingNow,
                    mc.weaponDrawnNow, mc.baselineFovDeg, mc.appliedFovOffset, mc.fovBaselineResyncs);
            }
            raw::rt::RawMemoryGuardTelemetry mg{};
            if (RAW_GetMemoryGuardTelemetry(&mg)) {
                if (mg.refHandleWarnLevel >= static_cast<uint8_t>(raw::rt::RefHandleHealthLevel::Warning)) {
                    Log("[MemGuard] WARNING: active ref-handles ~%u/%u (%.1f%% saturation, level=%u) - approaching 1M CE ref-cap!",
                        mg.refHandlesEstimated, raw::rt::kRefHandleCapacity, mg.refHandleSatPct, mg.refHandleWarnLevel);
                } else {
                    Log("[MemGuard] refHandles=~%u/%u (%.1f%%, lvl=%u) landPool=%u/%u grid=%u ws=%lluMB",
                        mg.refHandlesEstimated, raw::rt::kRefHandleCapacity, mg.refHandleSatPct, mg.refHandleWarnLevel,
                        mg.landPoolActive, mg.landPoolFree, mg.liveGridLength,
                        static_cast<unsigned long long>(mg.workingSetMB));
                }
            }
            raw::rt::AudioBridgeTelemetry ab{};
            if (raw::rt::AudioBridgeGetTelemetry(&ab) && (ab.enabled || ab.toggleStarts > 0u)) {
                Log("[AudioBridge] enabled=%u running=%u device=%u env=%u gain=%.2f muted=%u starts=%u stops=%u frames=%llu rms=%.4f",
                    ab.enabled ? 1u : 0u, ab.streamRunning ? 1u : 0u, ab.deviceActive ? 1u : 0u,
                    ab.mappedDspEnv, ab.appliedGain, ab.muted ? 1u : 0u,
                    ab.toggleStarts, ab.toggleStops,
                    static_cast<unsigned long long>(ab.framesRendered), ab.lastRms);
            }
            raw::rt::RawSavePapyrusHealth sph{};
            if (RAW_GetSavePapyrusHealth(&sph) && sph.guardEnabled) {
                Log("[SaveGuard] saves=%u worst=%s maxStr=%u/65535 maxMB=%.2f | hitches(>50ms)=%u (60s=%u) worst=%.1fms p95=%.1fms",
                    sph.savesAudited,
                    raw::rt::SaveHealthLevelName(static_cast<raw::rt::SaveHealthLevel>(sph.worstSaveHealth)),
                    sph.worstStringCount, sph.worstSaveSizeMb,
                    sph.hitchCount, sph.hitchesLast60Sec, sph.worstHitchMs, sph.p95FrameMs);
            }
            raw::rt::RawNpcBehaviorState nbs{};
            if (RAW_GetNpcBehaviorState(&nbs) && nbs.behaviorEnabled) {
                Log("[NpcBehavior] season=%u shelter=%.2f torches=%.2f guardAlert=%.2fx market=%.2f wildlife=%.2f banditElem=%s mageElem=%s",
                    nbs.season, nbs.shelterPressure01, nbs.torchDeploymentRatio,
                    nbs.guardAlertnessMult, nbs.marketActivity01, nbs.wildlifeActivity01,
                    raw::rt::PreferredElementName(static_cast<raw::rt::PreferredElement>(nbs.preferredBanditElement)),
                    raw::rt::PreferredElementName(static_cast<raw::rt::PreferredElement>(nbs.preferredMageElement)));
            }
        }
    }
}

}  // namespace

extern "C" __declspec(dllexport) void RAW_ModuleStart(SB::Proxy::ProxyInterface* proxy) {
    g_dir = GameDir();
    char outName[MAX_PATH];
    GetPrivateProfileStringA("EngineRT", "OutDir", "raw_engine_out", outName, MAX_PATH, (g_dir + "d3d11_proxy.ini").c_str());
    g_out = g_dir + outName;
    CreateDirectoryA(g_out.c_str(), nullptr);
    // Stage 1 Core Creation Engine OS fixes (0.5ms timer, EcoQoS P-core scheduling, LFH heaps, 8192 CRT stdio):
    // Runs on ALL Creation Engine titles (Skyrim SE/AE/VR, Fallout 4/VR, Fallout 76, Starfield CE2) before version lookup.
    Log("%s", raw::rt::CoreFixesInitProcess().c_str());
    if (!g_img.Load()) { Log("image: no code section or no .pdata"); return; }
    Log("image: text 0x%X-0x%X, %zu pdata functions", g_img.textBegin, g_img.textEnd, g_img.funcs.size());
    std::string why;
    if (!raw::rt::LoadVersionTable(g_img, g_dir, &why)) { Log("version: %s", why.c_str()); return; }
    Log("version: %s", why.c_str());
    // Fail-closed Zydis binary verification of critical struct offsets directly against host machine code:
    // if ANY offset mismatches the live executable, struct writes remain locked to prevent memory corruption.
    {
        std::string zydisReport;
        const bool verified = raw::rt::VerifyStartupBinaryOffsets(g_img, &zydisReport);
        Log("%s", zydisReport.c_str());
        if (!verified) {
            Log("SAFETY: binary offset verification failed closed - live struct writes disabled");
        }
    }
    const auto& prof = raw::rt::ActiveProfile();
    g_refs = raw::rt::VersionRefs();
    Log("refs: %zu settings and globals from the table", g_refs.size());
    const std::string ini = g_dir + "d3d11_proxy.ini";
    // A live reload (ModuleHost.h in the proxy) starts this copy in a running game: generation above 0.
    const uint32_t generation = proxy && proxy->version >= 3 ? proxy->moduleGeneration : 0;
    Log("start: generation %u%s", generation, generation ? " (live reload: startup-only settings left as they are)" : "");
    // Startup settings land before the renderer creates its targets (this runs inside the game's
    // first D3D11CreateDevice), so iShadowMapResolution and iNumSplits size the shadow atlas. In a reload the
    // targets exist already, so they are not touched again.
    if (!generation && !prof.isMultiplayerOnline) {
        Log("startup settings: %zu applied", raw::rt::ApplyStartupSettings(g_img, g_refs, ini, g_out + "\\engine_rt.log"));
        if (prof.gen == raw::versions::EngineGen::CE1_DX11) {
            if (const int atlas = IniInt("ShadowAtlas", 4096); atlas > 0)
                Log("%s", raw::rt::ResizeShadowAtlas(g_img, g_refs, uint32_t(atlas)).c_str());
            // Pre-TES::Init Engine-Level Full-Detail Mesh, 3D Skinned Trees, Zero-Pop-In LOD & Dense Flora Overhaul:
            // Directly mutates Skyrim SE's live Setting singletons before TES::Init (never hot-mutated mid-session).
            raw::rt::SetSetting(g_img, g_refs, "fSplitDistanceMult:TerrainManager", "1.75");
            raw::rt::SetSetting(g_img, g_refs, "fBlockLevel0Distance:TerrainManager", "75000.0");
            raw::rt::SetSetting(g_img, g_refs, "fBlockLevel1Distance:TerrainManager", "150000.0");
            raw::rt::SetSetting(g_img, g_refs, "fBlockMaximumDistance:TerrainManager", "320000.0");
            raw::rt::SetSetting(g_img, g_refs, "fTreeLoadDistance:TerrainManager", "160000.0");
            raw::rt::SetSetting(g_img, g_refs, "bKeepLowDetailTerrain:TerrainManager", "1");
            raw::rt::SetSetting(g_img, g_refs, "fSkyCellRefFadeDistance", "220000.0");
            raw::rt::SetSetting(g_img, g_refs, "fLODFadeOutMultSkyCell:LOD", "1.8");
            raw::rt::SetSetting(g_img, g_refs, "bForceFullDetail:Trees", "0");
            raw::rt::SetSetting(g_img, g_refs, "fTreesMidLODSwitchDist:Display", "16000.0");
            raw::rt::SetSetting(g_img, g_refs, "fShadowDistance:Display", "10000.0");
            // Keep Skyrim's motion-vector render target enabled (bUseTAA=1) so RAWLSS, RtSkyFilter, RtReflFilter,
            // ReSTIR DI, and Streamline receive true per-pixel object/actor/camera motion vectors.
            raw::rt::SetSetting(g_img, g_refs, "bUseTAA:Display", "1");
            raw::rt::SetSetting(g_img, g_refs, "fMeshLODLevel1FadeDist:Display", "12288.0");
            raw::rt::SetSetting(g_img, g_refs, "fMeshLODLevel2FadeDist:Display", "20480.0");
            raw::rt::SetSetting(g_img, g_refs, "bRenderSkinnedTrees:Trees", "1");
            raw::rt::SetSetting(g_img, g_refs, "uiMaxSkinnedTreesToRender:Trees", "256");
            raw::rt::SetSetting(g_img, g_refs, "bTreesReceiveShadows:Display", "1");
            raw::rt::SetSetting(g_img, g_refs, "bDrawLandShadows:Display", "1");
            raw::rt::SetSetting(g_img, g_refs, "bActorSelfShadowing:Display", "1");
            raw::rt::SetSetting(g_img, g_refs, "bLandSpecular:Landscape", "1");
            raw::rt::SetSetting(g_img, g_refs, "uLargeRefLODGridSize:General", "9");
            raw::rt::SetSetting(g_img, g_refs, "fDistanceMultiplier:LOD", "1.45");
            raw::rt::SetSetting(g_img, g_refs, "fLODBoundRadiusMult:LOD", "1.30");
            raw::rt::SetSetting(g_img, g_refs, "fLODFadeOutMultObjects:LOD", "18.0");
            raw::rt::SetSetting(g_img, g_refs, "fLODFadeOutMultItems:LOD", "15.0");
            raw::rt::SetSetting(g_img, g_refs, "fLODFadeOutMultActors:LOD", "20.0");
            raw::rt::SetSetting(g_img, g_refs, "fLODFadeOutObjectMultComplex:LOD", "1.75");
            raw::rt::SetSetting(g_img, g_refs, "fLODFadeOutObjectMultCity:LOD", "1.75");
            raw::rt::SetSetting(g_img, g_refs, "fLODFadeOutObjectMultInterior:LOD", "2.25");
            raw::rt::SetSetting(g_img, g_refs, "iMinGrassSize:Grass", "32");
            raw::rt::SetSetting(g_img, g_refs, "iMaxGrassTypesPerTexure:Grass", "15");
            raw::rt::SetSetting(g_img, g_refs, "fGrassStartFadeDistance:Grass", "12000.0");
            raw::rt::SetSetting(g_img, g_refs, "fGrassMaxStartFadeDistance:Grass", "16000.0");
        }
    }
    if (IniInt("CoreFixes", 1)) Log("%s", raw::rt::CoreFixesApplyEngine(g_img, g_refs).c_str());
    if (IniInt("EngineTuning", 1)) {
        Log("%s", raw::rt::ApplyEngineTuning(g_img, g_refs).c_str());
        Log("%s", raw::rt::WorldSimBindDynamicSettings(g_img, g_refs).c_str());
    }
    if (IniInt("HavokFix", 1)) Log("%s", raw::rt::HavokFixInit(g_img, g_refs).c_str());
    raw::rt::ControlInit(g_img, &g_refs, g_dir, g_out, proxy ? proxy->InvalidateStateCache : nullptr);
    // GPU time per pass and the shadow atlas's viewports (rt_passes.cpp); GpuTiming=0 keeps the draw counts only
    raw::rt::ControlSetProxy(proxy);
    raw::rt::PassesInit(g_img, &g_refs, proxy, IniInt("GpuTiming", 1) != 0);
    Log("passes: proxy API version %u, viewport hook %s", proxy ? proxy->version : 0u,
        proxy && proxy->version >= 2 ? "on" : "off (proxy too old)");
    if (IniInt("VTrace", 0)) {
        const size_t n = raw::rt::InstallVTrace(g_img, LoadVTrace(), g_out + "\\vt_trace.tsv");
        Log("vtrace: %zu slots traced", n);
    }
    if (IniInt("PapyrusTiming", 1)) {
        char b[64];
        GetPrivateProfileStringA("EngineRT", "PapyrusBudgetMs", "-1", b, sizeof b, ini.c_str());
        char v[64];
        char dv[24], dl[24];
        std::snprintf(dv, sizeof dv, "0x%X", raw::rt::Addr("vtable:BSScript::Internal::VirtualMachine"));
        std::snprintf(dl, sizeof dl, "0x%X", raw::rt::Addr("fn:BSScript::Internal::CodeTasklet::OpcodeLoop"));
        GetPrivateProfileStringA("EngineRT", "VmVtable", dv, v, sizeof v, ini.c_str());
        const bool ok = Hex(v) && raw::rt::InstallPapyrusTiming(g_img, Hex(v), std::strtof(b, nullptr));
        Log("papyrus timing on VirtualMachine vtable %s: %s, budget override %s ms", v, ok ? "on" : "failed", b);
        // the opcode loop (engine map: the 36-entry jump table under UpdateTasklets)
        char l[64];
        GetPrivateProfileStringA("EngineRT", "OpcodeLoop", dl, l, sizeof l, ini.c_str());
        if (IniInt("OpcodeLoopTiming", 0)) {
            std::string sites;
            const size_t n = Hex(l) ? raw::rt::InstallOpcodeLoopTiming(g_img, Hex(v), Hex(l), &sites) : 0;
            Log("opcode loop %s timed at %zu call sites: %s", l, n, sites.c_str());
        }
    }
    // weather for the ray-tracing worker (rt_weather.h); Weather=0 turns the per-frame read off
    if (IniInt("Weather", 1)) {
        raw::rt::WeatherInit(g_img);
        Log("weather: Sky read each present, PG_SetWeatherState %s",
            GetProcAddress(GetModuleHandleA("d3d11.dll"), "PG_SetWeatherState") ? "exported by the proxy" : "not exported (values recorded only)");
    }
    // the scene's lights and the shader manager's state each present (rt_livestate.h), exported as RAW_EngineLights
    // with the view (camera, cell, time, screen; RAW_EngineView) and the glowing emitters (rt_emitters.h)
    if (IniInt("LiveState", 1)) { raw::rt::LiveStateInit(g_img, g_out, IniInt("EmitterLights", 1) != 0); raw::rt::ViewInit(g_img); }
    raw::rt::ForensicsInit(g_out);
    raw::rt::MemoryGuardsInit(g_img);
    raw::rt::TerrainLodInit(g_img);
    Log("%s", raw::rt::TerrainLodInitStatus().c_str());
    raw::rt::DepthTopologyInit(g_img, g_refs);
    Log("engine-remaster: %s", raw::rt::MemoryGuardsStatsJson().c_str());
    if (IniInt("SoftBody", 1)) {
        raw::rt::SoftBodyInit(g_img);
        const bool skOk = raw::rt::SkeletonPhysicsInstallHooks(reinterpret_cast<uintptr_t>(g_img.base));
        Log("[SkeletonPhysics] Main::Draw (0x6565B0) hook: %s | %s",
            skOk ? "ACTIVE" : "inactive (fail-closed)", raw::rt::SoftBodyStatsJson().c_str());
    }
    raw::rt::WorldSimInit(g_img, g_dir);
    Log("worldsim: live zero-SKSE world simulation & Skyrim.esm compressed NAVM loader started");
    if (IniInt("EconomyLedger", 1)) {
        Log("%s", raw::rt::EconomyLedgerInit(g_out + "\\economy_ledger.json").c_str());
    }
    if (IniInt("GameplayHooks", 1)) {
        Log("%s", raw::rt::GameplayHooksInit(g_img).c_str());
    }
    if (IniInt("StealthSurvival", 1)) {
        Log("%s", raw::rt::StealthSurvivalInstallHooks(g_img).c_str());
    }
    if (IniInt("CombatImpact", 1)) {
        Log("%s", raw::rt::CombatImpactInit(g_img).c_str());
    }
    if (IniInt("MovementCombat", 1)) {
        Log("%s", raw::rt::MovementCombatInit(g_img).c_str());
    }
    Log("%s", raw::rt::LiveConfigInit(g_dir + "raw_engine.ini", g_out + "\\live_status_dump.txt").c_str());
    raw::rt::GuiBridgeBind(&g_img, &g_refs, g_dir + "raw_engine.ini");
    Log("%s", raw::rt::CrashForensicsInit(g_img, g_dir, g_out).c_str());
    Log("%s", raw::rt::SavePapyrusGuardInit().c_str());
    Log("%s", raw::rt::ModLoadAuditInit(g_dir).c_str());
    Log("%s", raw::rt::NpcBehaviorInit().c_str());
    Log("%s", raw::rt::AudioDirectorInit().c_str());
    Log("%s", raw::rt::FlightRecorderInit(g_out).c_str());
    Log("%s", raw::rt::FrameGovernorInit().c_str());
    Log("%s", raw::rt::EngineHealthInit().c_str());
    Log("%s", raw::rt::AudioBridgeInit().c_str());
    Log("%s", raw::rt::SdkBridgeInit(g_out).c_str());
    Log("%s", raw::rt::ProfilePresetsInit().c_str());
    Log("%s", raw::rt::SafeRecoveryInit(g_out).c_str());
    Log("%s", raw::rt::ShaderHotReloadInit(g_dir + "raw_shaders").c_str());
    Log("%s", raw::rt::LiveDashboardInit(g_out).c_str());
    Log("%s", raw::rt::HotkeyRouterInit().c_str());
    Log("%s", raw::rt::ConsoleDiagInit(g_out).c_str());
    Log("%s", raw::rt::BootSelfCheckInit(g_dir, g_out).c_str());
    if (proxy && proxy->RegisterPrePresent) proxy->RegisterPrePresent(&OnPresent);
    if (const std::string m = raw::rt::MissingEntries(); !m.empty()) Log("version: not in the table, left off: %s", m.c_str());
    if (IniInt("CallGraph", 0)) {
        raw::rt::ThreadBegin();   // a module stop refuses while the call graph runs (rt_patch.h)
        std::thread([] {
            SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
            const auto& refs = g_refs;
            const auto st = raw::rt::RunCallGraph(g_img, refs, g_out);
            Log("callgraph: %llu functions, %llu leaf, %llu instructions, %llu edges, %llu vcalls, %llu refs (of %zu targets), "
                "%llu clamp sites, %llu jump tables, %.1f ms",
                st.functions, st.leafFunctions, st.instructions, st.edges, st.vcalls, st.refs, refs.size(), st.clampSites,
                st.jumpTables, st.ms);
            std::FILE* done = std::fopen((g_out + "\\cg_done.txt").c_str(), "w");
            if (done) { std::fputs("done\n", done); std::fclose(done); }
            raw::rt::ThreadEnd();
        }).detach();
    }
}

// Before a live reload (ModuleHost.h in the proxy): every patch this copy made in the game's code and vtables is
// put back, newest first. The proxy then drops this copy's callbacks and frees it later. Refused (0) while a
// background thread of the module runs; nothing is changed then.
extern "C" __declspec(dllexport) int RAW_ModuleStop(char* why, unsigned n) {
    if (const int t = raw::rt::ThreadsRunning(); t > 0) {
        std::snprintf(why, n, "%d background thread(s) running (sample or call graph); ask again when they finish", t);
        return 0;
    }
    raw::rt::BootSelfCheckShutdown();
    raw::rt::ConsoleDiagShutdown();
    raw::rt::HotkeyRouterShutdown();
    raw::rt::LiveDashboardShutdown();
    raw::rt::ShaderHotReloadShutdown();
    raw::rt::SafeRecoveryShutdown();
    raw::rt::ProfilePresetsShutdown();
    raw::rt::SdkBridgeShutdown();
    raw::rt::AudioBridgeShutdown();
    raw::rt::EngineHealthShutdown();
    raw::rt::FrameGovernorShutdown();
    raw::rt::FlightRecorderShutdown();
    raw::rt::AudioDirectorShutdown();
    raw::rt::NpcBehaviorShutdown();
    raw::rt::ModLoadAuditShutdown();
    raw::rt::SavePapyrusGuardShutdown();
    raw::rt::CrashForensicsShutdown();
    raw::rt::LiveConfigShutdown();
    raw::rt::MovementCombatShutdown();
    raw::rt::CombatImpactShutdown();
    raw::rt::StealthSurvivalShutdown();
    raw::rt::GameplayHooksShutdown();
    raw::rt::EconomyLedgerShutdown();
    raw::rt::WorldSimShutdown();
    raw::rt::DepthTopologyShutdown();
    raw::rt::TerrainLodShutdown();
    raw::rt::MemoryGuardsShutdown();
    raw::rt::SkeletonPhysicsShutdown();
    raw::rt::SoftBodyShutdown();
    raw::rt::ForensicsShutdown();
    raw::rt::CoreFixesShutdown();
    std::string failures;
    const size_t had = raw::rt::PatchCount(), restored = raw::rt::PatchRestoreAll(&failures);
    std::snprintf(why, n, "%zu of %zu patches restored%s%s", restored, had, failures.empty() ? "" : "; ", failures.c_str());
    Log("stop: %s", why);
    return 1;
}

BOOL WINAPI DllMain(HINSTANCE h, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) DisableThreadLibraryCalls(h);
    return TRUE;
}
