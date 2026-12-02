#include "RawApexV60LiveCameraAndDodge.h"
#include "RawApexV70WeaponTrailAndArcs.h"
#include "RawApexV49CameraAndLss7.h"
#include "RawApexV50LockOnLocoAndRilss8.h"
// Engine control: settings, the go-file protocol and frame time. Original work, MIT.
#include "rt_control.h"
#include "rt_version.h"

#include <windows.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <deque>
#include <mutex>
#include <fstream>
#include <sstream>
#include <string>

#include "rt_atlas.h"
#include "rt_capture.h"
#include "rt_depth_topology.h"
#include "rt_forensics.h"
#include "rt_memory_guards.h"
#include "rt_softbody.h"
#include "rt_terrain_lod.h"
#include "rt_audit.h"
#include "rt_cascades.h"
#include "rt_emitters.h"
#include "rt_view.h"
#include "rt_ownership_ledger.h"
#include "rt_drawstats.h"
#include "rt_grids.h"
#include "rt_livestate.h"
#include "rt_weather.h"
#include "rt_papyrus.h"
#include "rt_passes.h"
#include "rt_peek.h"
#include "rt_sampler.h"
#include "rt_vtime.h"

namespace raw::rt {
namespace {

const Image* g_img = nullptr;
const std::vector<RefTarget>* g_refs = nullptr;
std::string g_game, g_out;
LARGE_INTEGER g_freq{}, g_last{};
std::deque<double> g_frameMs;          // recent present-to-present intervals
std::deque<std::string> g_cmds;        // pending go-file commands
int g_wait = 0;
bool g_busy = false;
uint64_t g_presents = 0;
void (*g_invalidate)() = nullptr;
bool g_emittersAtStart = false;
CameraSweepState g_camSweep{};
ModalDismissState g_modalDismiss{};

struct FindWindowCtx {
    DWORD pid = 0;
    HWND  best = nullptr;
    HWND  fallback = nullptr;
    long  bestArea = 0;
};

BOOL CALLBACK EnumGameWindowsProc(HWND hwnd, LPARAM lp) {
    auto* ctx = reinterpret_cast<FindWindowCtx*>(lp);
    if (!ctx || !IsWindowVisible(hwnd)) return TRUE;
    DWORD wpid = 0;
    GetWindowThreadProcessId(hwnd, &wpid);
    if (wpid != ctx->pid) return TRUE;
    RECT rc{};
    if (!GetClientRect(hwnd, &rc)) return TRUE;
    const long area = (rc.right - rc.left) * (rc.bottom - rc.top);
    if (area <= 0) return TRUE;
    wchar_t title[128]{};
    GetWindowTextW(hwnd, title, 128);
    if (std::wcsstr(title, L"Skyrim") != nullptr) {
        ctx->best = hwnd;
        return FALSE;
    }
    if (area > ctx->bestArea) {
        ctx->bestArea = area;
        ctx->fallback = hwnd;
    }
    return TRUE;
}

HWND FindMainGameWindow() {
    FindWindowCtx ctx{};
    ctx.pid = GetCurrentProcessId();
    EnumWindows(EnumGameWindowsProc, reinterpret_cast<LPARAM>(&ctx));
    return ctx.best ? ctx.best : ctx.fallback;
}

bool PostBackgroundVirtualKey(HWND hwnd, UINT vk) {
    if (!hwnd || !IsWindow(hwnd)) return false;
    const UINT scan = MapVirtualKeyW(vk, MAPVK_VK_TO_VSC);
    const bool isExt = (vk == VK_RIGHT || vk == VK_LEFT || vk == VK_UP || vk == VK_DOWN);
    const LPARAM ext = isExt ? (LPARAM(1) << 24) : 0;
    const LPARAM lpDown = 1 | (LPARAM(scan & 0xFFu) << 16) | ext;
    const LPARAM lpUp   = lpDown | (LPARAM(1) << 30) | (LPARAM(1) << 31);
    const BOOL ok1 = PostMessageW(hwnd, WM_KEYDOWN, static_cast<WPARAM>(vk), lpDown);
    const BOOL ok2 = PostMessageW(hwnd, WM_KEYUP,   static_cast<WPARAM>(vk), lpUp);
    // Skyrim SE Scaleform MessageBoxMenu reads DirectInput scan codes rather than WM_KEYDOWN alone;
    // when the game window is foreground, also emit hardware scan-code SendInput events.
    if (GetForegroundWindow() == hwnd && scan != 0u) {
        INPUT in[2]{};
        const DWORD extFlag = isExt ? KEYEVENTF_EXTENDEDKEY : 0u;
        in[0].type       = INPUT_KEYBOARD;
        in[0].ki.wVk     = static_cast<WORD>(vk);
        in[0].ki.wScan   = static_cast<WORD>(scan);
        in[0].ki.dwFlags = KEYEVENTF_SCANCODE | extFlag;
        in[1].type       = INPUT_KEYBOARD;
        in[1].ki.wVk     = static_cast<WORD>(vk);
        in[1].ki.wScan   = static_cast<WORD>(scan);
        in[1].ki.dwFlags = KEYEVENTF_SCANCODE | extFlag | KEYEVENTF_KEYUP;
        SendInput(2u, in, sizeof(INPUT));
    }
    return ok1 != FALSE && ok2 != FALSE;
}

const RefTarget* Find(const std::string& name) {
    for (const auto& r : *g_refs)
        if (r.name == name) return &r;
    return nullptr;
}

// the proxy's per-frame counters (previous frame's, read at each present), averaged per measure
SB::Proxy::ProxyInterface* g_proxy = nullptr;
double g_pc[9] = {}; uint64_t g_pcFrames = 0;
const char* kPcNames[9] = {"draws", "shader_changes", "rt_switches", "cb_maps", "cb_skipped", "srv_calls", "blend_calls",
                           "ds_calls", "rs_calls"};
void ProxyCountersOnPresent() {
    if (!g_proxy) return;
    const auto& o = g_proxy->optStats;
    const uint32_t v[9] = {g_proxy->drawCallsThisFrame, g_proxy->shaderChangesThisFrame, g_proxy->rtSwitchesThisFrame,
                           o.cbMapsIntercepted, o.cbUpdatesSkipped, o.srvCallsTotal, o.blendCallsTotal, o.dsCallsTotal, o.rsCallsTotal};
    for (int i = 0; i < 9; ++i) g_pc[i] += v[i];
    ++g_pcFrames;
}
std::string ProxyCounters() {
    if (!g_proxy || !g_pcFrames) return "";
    std::string out = ",\"proxy_per_frame\":{";
    char b[64];
    for (int i = 0; i < 9; ++i) {
        std::snprintf(b, sizeof b, "%s\"%s\":%.1f", i ? "," : "", kPcNames[i], g_pc[i] / double(g_pcFrames));
        out += b;
        g_pc[i] = 0;
    }
    g_pcFrames = 0;
    return out + "}";
}

std::mutex g_resultMutex;  // the sampler writes from its own thread
void Result(const std::string& json) {
    std::lock_guard<std::mutex> lock(g_resultMutex);
    // every line carries the present it was written at, to line results up with the proxy's own log
    std::string line = json;
    if (!line.empty() && line.back() == '}') line.insert(line.size() - 1, ",\"present\":" + std::to_string(g_presents));
    FILE* f = std::fopen((g_out + "\\control_results.jsonl").c_str(), "a");
    if (f) { std::fprintf(f, "%s\n", line.c_str()); std::fclose(f); }
}

// a command's address: 0x<rva> as given, or a version-table name (fn:..., vtable:..., a global), so the tests
// carry names and run on every supported version
uint32_t AddrArg(const std::string& s) {
    return s.rfind("0x", 0) == 0 ? uint32_t(std::strtoul(s.c_str(), nullptr, 16)) : Addr(s.c_str());
}

uint32_t g_startupAtlas = 0;  // the atlas width before the first live rebuild: what the game's viewports assume

std::string Stats(const char* name, size_t frames) {
    std::vector<double> v(g_frameMs.end() - std::min(frames, g_frameMs.size()), g_frameMs.end());
    double sum = 0, mx = 0;
    for (double x : v) { sum += x; mx = std::max(mx, x); }
    std::sort(v.begin(), v.end());
    const double med = v.empty() ? 0 : v[v.size() / 2], p99 = v.empty() ? 0 : v[size_t(v.size() * 0.99)];
    char buf[512];
    std::snprintf(buf, sizeof buf,
                  "{\"cmd\":\"measure\",\"name\":\"%s\",\"frames\":%zu,\"mean_ms\":%.3f,\"median_ms\":%.3f,\"p99_ms\":%.3f,"
                  "\"max_ms\":%.3f}",
                  name, v.size(), v.empty() ? 0 : sum / double(v.size()), med, p99, mx);
    std::string out = buf;
    out.insert(out.size() - 1, PapyrusStats());
    out.insert(out.size() - 1, PassesStats());
    out.insert(out.size() - 1, VTimeStats());
    out.insert(out.size() - 1, DrawStatsStats());
    out.insert(out.size() - 1, ProxyCounters());
    return out;
}

void PollGoFile() {
    const std::string go = g_game + "raw_engine_go.txt";
    std::ifstream in(go);
    if (!in) return;
    std::string line;
    while (std::getline(in, line))
        if (!line.empty()) g_cmds.push_back(line);
    in.close();
    DeleteFileA(go.c_str());
    g_busy = !g_cmds.empty();
}

void Step(ID3D11DeviceContext* ctx, IDXGISwapChain* sc) {
    if (g_wait > 0) { --g_wait; return; }
    while (!g_cmds.empty()) {
        std::istringstream ss(g_cmds.front());
        g_cmds.pop_front();
        std::string op, a, b;
        ss >> op >> a;
        std::getline(ss, b);
        while (!b.empty() && b.front() == ' ') b.erase(b.begin());
        if (op == "set") {
            std::string before;
            const bool ok = SetSetting(*g_img, *g_refs, a, b, &before);
            Result("{\"cmd\":\"set\",\"name\":\"" + a + "\",\"value\":\"" + b + "\",\"before\":\"" + before +
                   "\",\"ok\":" + (ok ? "true" : "false") + "}");
        } else if (op == "wait") {
            g_wait = std::atoi(a.c_str());
            return;
        } else if (op == "measure") {
            PapyrusReset();
            PassesReset();
            VTimeReset();
            DrawStatsReset();
            ProxyCounters();
            g_cmds.push_front("report " + a + " " + b);
            g_wait = std::atoi(b.c_str());
            return;
        } else if (op == "report") {
            Result(Stats(a.c_str(), size_t(std::atoi(b.c_str()))));
        } else if (op == "atlas") {
            // atlas <entry> <size>: rebuild a shadow depth target at a new size, live
            const uint32_t size = uint32_t(std::strtoul(b.c_str(), nullptr, 10));
            if (!g_startupAtlas) {
                DepthEntryViews e;
                if (ReadDepthEntry(*g_img, *g_refs, std::atoi(a.c_str()), &e)) g_startupAtlas = e.width;
            }
            std::string line = ResizeShadowAtlasLive(ctx, *g_img, *g_refs, std::atoi(a.c_str()), size);
            // the renderer's own size global (see ResizeShadowAtlas) follows the texture
            if (const uint32_t g = Addr("global:ShadowMapSize")) {
                auto* global = reinterpret_cast<uint32_t*>(const_cast<uint8_t*>(g_img->base) + g);
                line += "; size global " + std::to_string(*global) + " -> " + std::to_string(size);
                *global = size;
            } else {
                line += "; no size global in this version's table";
            }
            // The game's shadow passes keep the viewports of the startup size (measured: 4096 x 4096 after a
            // rebuild to 8192 or 2048). The fit scales them to the new atlas; "fit 0" turns it off.
            if (line.find("->") != std::string::npos) PassesSetFit(g_startupAtlas);
            if (g_invalidate) g_invalidate();
            Result("{\"cmd\":\"atlas\",\"result\":\"" + line + "\"}");
        } else if (op == "fit") {
            // fit <authored size | auto | 0>: scale the shadow passes' viewports to the atlas while it is bound
            const uint32_t n = a == "auto" ? g_startupAtlas : uint32_t(std::strtoul(a.c_str(), nullptr, 10));
            PassesSetFit(n);
            Result("{\"cmd\":\"fit\",\"authored\":" + std::to_string(n) + "}");
        } else if (op == "papyrus") {
            Result(PapyrusCommand(a, b));
        } else if (op == "viewports") {
            Result(PassesViewports());
        } else if (op == "probe") {
            Result(ProbeFunction(*g_img, AddrArg(a)));
        } else if (op == "vtime") {
            // vtime <0xvtable> <0xslot> <label>: CPU time of a vtable slot from now on
            std::istringstream rest(b);
            std::string slot, label;
            rest >> slot >> label;
            Result("{\"cmd\":\"vtime\",\"result\":\"" + VTimeSlot(*g_img, AddrArg(a),
                                                                      uint32_t(std::strtoul(slot.c_str(), nullptr, 16)), label) + "\"}");
        } else if (op == "drawstats") {
            // drawstats: per-pass draw, material and mesh statistics from now on (rt_drawstats.h)
            Result("{\"cmd\":\"drawstats\",\"result\":\"" + DrawStatsInstall(*g_img) + "\"}");
        } else if (op == "live" || op == "lights") {
            // live <every>: the state stream to live_state.jsonl; lights: the current light list (rt_livestate.h)
            Result(LiveStateCommand(op, a));
        } else if (op == "cascades") {
            // cascades [set|auto|preset ...]: RAW's cascade policy (rt_cascades.h)
            Result(CascadesCommand(a, b));
        } else if (op == "emitters") {
            // emitters: hook the effect and particle shaders (first use) and report the glowing draws (rt_emitters.h)
            if (a == "export") LiveStateExportEmitters(b == "1");   // emitters export <0|1>
            const std::string r = EmittersInstall(*g_img);
            std::string j = EmittersJson();
            j.insert(j.size() - 1, ",\"install\":\"" + r + "\"");
            Result(j);
        } else if (op == "view") {
            Result("{\"cmd\":\"view\"," + ViewJson() + "}");
        } else if (op == "debug_view") {
            // Wave 82: Canonical 9-Mode GPU Debug Views (0..8 -> Lighting.hlsl flags.w 0 or 41..48):
            int mode = 0;
            try { mode = a.empty() ? 0 : std::stoi(a); } catch (...) { mode = -1; }
            const bool valid = (mode >= 0 && mode <= 8);
            const int flagVal = (valid && mode > 0) ? (40 + mode) : 0;
            char jb[192];
            std::snprintf(jb, sizeof jb,
                          "{\"cmd\":\"debug_view\",\"ok\":%s,\"mode\":%d,\"lighting_view_flag\":%d}",
                          valid ? "true" : "false", mode, flagVal);
            Result(jb);
        } else if (op == "ownership_dump") {
            static RuntimeOwnershipLedger g_w82Ledger;
            g_w82Ledger.AdvancePresentFrame();
            Result(g_w82Ledger.DumpOwnershipJson());
        } else if (op == "cam_sweep") {
            float dy = 0.0f, dp = 0.0f, df = 0.0f;
            int frames = 0;
            const bool parsed = ParseCamSweepArgs(a, b, dy, dp, df, frames);
            const bool ok = parsed && StartCameraSweepState(g_camSweep, dy, dp, df, frames);
            SetCameraSweepActiveFlag(g_camSweep.active);
            char jb[256];
            std::snprintf(jb, sizeof jb,
                          "{\"cmd\":\"cam_sweep\",\"event\":\"started\",\"ok\":%s,\"dyaw\":%.5f,\"dpitch\":%.5f,\"dfwd\":%.3f,\"frames\":%u}",
                          ok ? "true" : "false", g_camSweep.dYawRadPerFrame, g_camSweep.dPitchRadPerFrame,
                          g_camSweep.dFwdUnitsPerFrame, g_camSweep.framesRemaining);
            Result(jb);
        } else if (op == "cam_stop") {
            const uint32_t exec = g_camSweep.framesExecuted;
            const uint32_t rem  = g_camSweep.framesRemaining;
            const uint32_t app  = g_camSweep.framesApplied;
            StopCameraSweepState(g_camSweep);
            SetCameraSweepActiveFlag(false);
            char jb[192];
            std::snprintf(jb, sizeof jb,
                          "{\"cmd\":\"cam_stop\",\"ok\":true,\"frames_executed\":%u,\"frames_applied\":%u,\"frames_remaining\":%u}",
                          exec, app, rem);
            Result(jb);
        } else if (op == "set_pose") {
            float x = 0.0f, y = 0.0f, z = 0.0f, pitch = 0.0f, yaw = 0.0f;
            const bool parsed = ParseSetPoseArgs(a, b, x, y, z, pitch, yaw);
            const bool ok = parsed && SetPlayerPose(x, y, z, pitch, yaw);
            char jb[256];
            std::snprintf(jb, sizeof jb,
                          "{\"cmd\":\"set_pose\",\"ok\":%s,\"pos\":[%.2f,%.2f,%.2f],\"pitch\":%.4f,\"yaw\":%.4f}",
                          ok ? "true" : "false", x, y, z, ClampPitchRad(pitch), WrapYawTwoPi(yaw));
            Result(jb);
        } else if (op == "dismiss_modal") {
            const HWND hwnd = FindMainGameWindow();
            uint32_t addRva = 0u;
            const bool uiQueued = DismissMessageBoxMenuInProcess(&addRva);
            if (!uiQueued) TriggerModalDismiss(g_modalDismiss);
            char jb[256];
            std::snprintf(jb, sizeof jb,
                          "{\"cmd\":\"dismiss_modal\",\"ok\":%s,\"ui_queued\":%s,\"add_msg_rva\":\"0x%X\",\"hwnd_found\":%s,\"auto_dismiss\":%s}",
                          (uiQueued || hwnd) ? "true" : "false",
                          uiQueued ? "true" : "false", addRva,
                          hwnd ? "true" : "false",
                          g_modalDismiss.autoDismissEnabled ? "true" : "false");
            Result(jb);
        } else if (op == "auto_dismiss") {
            bool en = g_modalDismiss.autoDismissEnabled;
            const bool ok = ParseAutoDismissArg(a, en);
            if (ok) g_modalDismiss.autoDismissEnabled = en;
            char jb[160];
            std::snprintf(jb, sizeof jb,
                          "{\"cmd\":\"auto_dismiss\",\"ok\":%s,\"enabled\":%s}",
                          ok ? "true" : "false", g_modalDismiss.autoDismissEnabled ? "true" : "false");
            Result(jb);
        } else if (op == "set_time") {
            float hour = 12.0f;
            const bool parsed = ParseSetTimeArg(a, hour);
            const bool ok = parsed && SetGameHour(hour);
            char jb[160];
            std::snprintf(jb, sizeof jb,
                          "{\"cmd\":\"set_time\",\"ok\":%s,\"hour\":%.3f}",
                          ok ? "true" : "false", hour);
            Result(jb);
        } else if (op == "weather") {
            Result(WeatherCommand());
        } else if (op == "audit") {
            Result(AuditCommand(*g_img));
        } else if (op == "engine_optics") {
            Result(EngineOpticsCommand(*g_img));
        } else if (op == "forensics") {
            Result(ForensicsStatusJson());
        } else if (op == "verify_offsets") {
            Result(BinaryOffsetVerificationJson());
        } else if (op == "terrain_lod") {
            Result(TerrainLodStatsJson());
        } else if (op == "depth_topology") {
            Result(DepthTopologyStatsJson());
        } else if (op == "memory_guards") {
            Result(MemoryGuardsStatsJson());
        } else if (op == "softbody") {
            Result(SoftBodyStatsJson());
        } else if (op == "hit_impulse") {
            Result(TriggerSoftBodyHitImpulseCmd(a, b));
        } else if (op == "weighted_attack") {
            Result(TriggerWeightedAttackCmd(a, b));
        } else if (op == "locomotion_demo") {
            Result(TriggerLocomotionDemoCmd(a, b));
        } else if (op == "cast_spell") {
            Result(TriggerSpellPhysicsCmd(a, b));
        } else if (op == "apex_sim") {
            Result(TriggerApexSimCmd(a, b));
        } else if (op == "play_action") {
            Result(TriggerPlayActionCmd(a, b));
        } else if (op == "dodge") {
            const bool roll = (a == "roll" || b == "roll");
            const float dx = (a == "left") ? -1.0f : ((a == "right") ? 1.0f : 0.0f);
            const float dy = (a == "forward") ? 1.0f : ((a == "left" || a == "right") ? 0.0f : -1.0f);
            raw::v60::TriggerDirectionalDodgeV60(dx, dy, roll);
            Result(roll ? "dodge:roll" : "dodge:step");
        } else if (op == "parry" || op == "riposte") {
            const auto r = raw::v60::TriggerLiveParryOrRiposteV60(op == "riposte", raw::v50::GlobalLockOnDirector().lockedHandle.load());
            raw::v70::EnsureLiveWinMmAudioStreamV70();
            raw::v70::SpatialAudioEventV70 ev{};
            ev.kind = (op == "riposte") ? raw::v70::CombatAudioEventKind::RiposteCounter : raw::v70::CombatAudioEventKind::SteelParryClash;
            ev.f1Hz = 780.0f; ev.impactEnergy01 = (op == "riposte") ? 1.25f : 1.05f; ev.azimuthRad = -0.22f; ev.distanceM = 1.8f; ev.vaultReverb01 = 0.48f;
            raw::v70::GlobalFdn8AudioV70().Trigger(ev);
            const float cw[3] = {raw::v60::GlobalV60Director().liveClashX.load(), raw::v60::GlobalV60Director().liveClashY.load(), raw::v60::GlobalV60Director().liveClashZ.load()};
            raw::v70::TriggerElementalCleaveArcV70(cw, raw::v60::GlobalV60Director().liveClashYaw.load(), 88.0f, -1, 0.48f);
            Result(r);
        } else if (op == "poise_strike") {
            const auto r = raw::v60::ApplyWeaponPoiseStrikeV60(raw::v50::GlobalLockOnDirector().lockedHandle.load(), 4.8f, 9.5f, a != "light", false);
            const bool brk = r.find("\"broken\":true") != std::string::npos;
            raw::v70::EnsureLiveWinMmAudioStreamV70();
            raw::v70::SpatialAudioEventV70 ev{};
            ev.kind = brk ? raw::v70::CombatAudioEventKind::PoiseBreakShatter : raw::v70::CombatAudioEventKind::PoiseHeavyHit;
            ev.f1Hz = 520.0f; ev.impactEnergy01 = brk ? 1.30f : 0.95f; ev.posture01 = 1.0f - raw::v60::GlobalV60Director().lockedPoiseHealth01.load();
            ev.azimuthRad = 0.28f; ev.distanceM = 2.1f; ev.vaultReverb01 = 0.55f;
            raw::v70::GlobalFdn8AudioV70().Trigger(ev);
            Result(r);
        } else if (op == "weapon_arc") {
            int32_t el = (a == "steel") ? 0 : (a == "fire") ? 1 : (a == "frost") ? 2 : (a == "shock") ? 3 : ((raw::v70::GlobalTrailDirectorV70().activeElem.load() + 1) & 3);
            const float cw[3] = {raw::v60::GlobalV60Director().liveClashX.load(), raw::v60::GlobalV60Director().liveClashY.load(), raw::v60::GlobalV60Director().liveClashZ.load()};
            raw::v70::TriggerElementalCleaveArcV70(cw, raw::v60::GlobalV60Director().liveClashYaw.load(), 98.0f, el, 0.52f);
            Result(raw::v70::GetAudioAndTrailStatusJsonV70());
        } else if (op == "v70_status") {
            Result(raw::v70::GetAudioAndTrailStatusJsonV70());
        } else if (op == "upscale_4k") {
            raw::v60::GlobalV60Director().upscale4kEnabled.store(a != "off" && a != "0");
            Result(std::string("upscale_4k=") + (raw::v60::GlobalV60Director().upscale4kEnabled.load() ? "on" : "off"));
        } else if (op == "lock_on") {
            Result(raw::v50::ExecuteLockOnCommand(g_img ? g_img->base : nullptr, a));
        } else if (op == "grids") {
            // grids [n]: the loaded grid's array, or a new length while in an interior (rt_grids.h)
            Result(GridsCommand(*g_img, *g_refs, a));
        } else if (op == "ltime") {
            // ltime <0xsite> <label>: CPU time of the function a RIP-relative lea at site hands on
            Result("{\"cmd\":\"ltime\",\"result\":\"" + VTimeLea(*g_img, AddrArg(a), b) + "\"}");
        } else if (op == "sample") {
            // sample <seconds> [lo hi]: the profiler runs in the background and writes its own result line
            std::istringstream rest(b);
            char rb[2][16];
            std::snprintf(rb[0], 16, "0x%X", Addr("range:PapyrusCode.begin"));
            std::snprintf(rb[1], 16, "0x%X", Addr("range:PapyrusCode.end"));
            std::string lo = rb[0], hi = rb[1];
            rest >> lo >> hi;
            const bool ok = StartSampler(*g_img, std::atof(a.c_str()), uint32_t(std::strtoul(lo.c_str(), nullptr, 16)),
                                         uint32_t(std::strtoul(hi.c_str(), nullptr, 16)), &Result);
            if (!ok) Result("{\"cmd\":\"sample\",\"error\":\"already running\"}");
        } else if (op == "peek") {
            Result(Peek(*g_img, *g_refs, a, b));
        } else if (op == "dump") {
            Result(DumpDepthTargets(*g_img, *g_refs));
        } else if (op == "capture") {
            const bool ok = CaptureBackbuffer(ctx, sc, g_out + "\\" + a + ".bmp");
            Result("{\"cmd\":\"capture\",\"name\":\"" + a + "\",\"ok\":" + (ok ? "true" : "false") + "}");
        }
    }
    g_busy = false;
    FILE* f = std::fopen((g_game + "raw_engine_done.txt").c_str(), "w");
    if (f) { std::fputs("done\n", f); std::fclose(f); }
}

}  // namespace

void ControlInit(const Image& img, const std::vector<RefTarget>* refs, const std::string& gameDir, const std::string& outDir,
                 void (*invalidateStateCache)()) {
    g_img = &img; g_refs = refs; g_game = gameDir; g_out = outDir; g_invalidate = invalidateStateCache;
    QueryPerformanceFrequency(&g_freq);
    const std::string ini = gameDir + "d3d11_proxy.ini";
    CascadesInit(img, refs, ini);
    g_emittersAtStart = GetPrivateProfileIntA("EngineRT", "Emitters", 1, ini.c_str()) != 0;
}

void ControlOnPresent(ID3D11DeviceContext* ctx, IDXGISwapChain* sc) {
    LARGE_INTEGER now;
    QueryPerformanceCounter(&now);
    if (g_last.QuadPart) {
        g_frameMs.push_back(double(now.QuadPart - g_last.QuadPart) * 1000.0 / double(g_freq.QuadPart));
        if (g_frameMs.size() > 4096) g_frameMs.pop_front();
        PapyrusOnPresent(g_frameMs.back());
    }
    g_last = now;
    ++g_presents;
    if (g_presents == 1) SamplerNoteRenderThread();
    if (g_presents == 1 && g_emittersAtStart) EmittersInstall(*g_img);   // the hooks need the render thread's id
    {
        std::string line;
        const uint32_t atlas = CascadesOnPresent(&line);
        if (!line.empty()) Result(line);
        if (atlas) { g_cmds.push_back("atlas 2 " + std::to_string(atlas)); g_busy = true; }
    }
    AtlasOnPresent();
    PassesOnPresent(ctx);
    VTimeOnPresent();
    DrawStatsOnPresent();
    WeatherOnPresent();
    ForensicsOnPresent();
    LiveStateOnPresent();
    ProxyCountersOnPresent();
    if (!g_busy) {
        static unsigned tick = 0;
        if (++tick % 15 == 0) PollGoFile();
    }
    if (g_busy) Step(ctx, sc);
    {
        const bool pausedNow = IsMenuPausedOrModal();
        const ModalKeyAction act = StepModalDismissState(g_modalDismiss, pausedNow, g_camSweep.active);
        if (act != ModalKeyAction::None && pausedNow) {
            uint32_t addRva = 0u;
            const bool uiQueued = (act == ModalKeyAction::PostRight) && DismissMessageBoxMenuInProcess(&addRva);
            if (uiQueued) {
                char jb[192];
                std::snprintf(jb, sizeof jb,
                              "{\"cmd\":\"dismiss_modal\",\"event\":\"ui_hide_queued\",\"ok\":true,\"add_msg_rva\":\"0x%X\",\"count\":%u}",
                              addRva, g_modalDismiss.dismissedCount + 1u);
                Result(jb);
            } else if (const HWND hwnd = FindMainGameWindow()) {
                const UINT vk = (act == ModalKeyAction::PostRight) ? VK_RIGHT : VK_RETURN;
                PostBackgroundVirtualKey(hwnd, vk);
                if (act == ModalKeyAction::PostReturn) {
                    char jb[160];
                    std::snprintf(jb, sizeof jb,
                                  "{\"cmd\":\"dismiss_modal\",\"event\":\"confirmed\",\"ok\":true,\"count\":%u}",
                                  g_modalDismiss.dismissedCount);
                    Result(jb);
                }
            }
        }
    }
    if (raw::v50::GlobalLockOnDirector().enabled.load(std::memory_order_relaxed) && g_img && g_img->base && !IsMenuPausedOrModal()) {
        const bool sweepMoving = g_camSweep.active && (std::fabs(g_camSweep.dFwdUnitsPerFrame) > 0.25f);
        const auto rep50 = raw::v50::SehStepThirdPersonLockOnFramingV50(g_img->base, 1.0f / 60.0f, sweepMoving);
        raw::v60::SehStepCameraDodgeAndPoiseV60(g_img->base, 1.0f / 60.0f);
        { const float fc[3] = {raw::v60::GlobalV60Director().liveClashX.load(), raw::v60::GlobalV60Director().liveClashY.load(), raw::v60::GlobalV60Director().liveClashZ.load()};
          raw::v70::StepWeaponTrailDirectorV70(1.0f / 60.0f, fc, raw::v60::GlobalV60Director().liveClashYaw.load()); }
        if (!g_camSweep.active && std::fabs(rep50.turnStepRad) > 1.0e-3f) {
            (void)ApplyCameraSweepStep(rep50.turnStepRad, 0.0f, 0.0f);
        }
    } else if (raw::v49::GlobalCombatOrbit().enabled.load(std::memory_order_relaxed) && g_img && g_img->base && !IsMenuPausedOrModal()) {
        raw::v49::SehForceThirdPersonCombatOrbit(g_img->base, g_camSweep.active);
    }
    if (g_camSweep.active && g_camSweep.framesRemaining > 0u) {
        const bool applied = ApplyCameraSweepStep(g_camSweep.dYawRadPerFrame,
                                                  g_camSweep.dPitchRadPerFrame,
                                                  g_camSweep.dFwdUnitsPerFrame);
        if (AdvanceCameraSweepState(g_camSweep, applied)) {
            SetCameraSweepActiveFlag(false);
            char jb[192];
            std::snprintf(jb, sizeof jb,
                          "{\"cmd\":\"cam_sweep\",\"event\":\"finished\",\"ok\":true,\"frames_executed\":%u,\"frames_applied\":%u}",
                          g_camSweep.framesExecuted, g_camSweep.framesApplied);
            Result(jb);
        }
    }
}

void ControlSetProxy(SB::Proxy::ProxyInterface* proxy) { g_proxy = proxy; }

}  // namespace raw::rt

extern "C" __declspec(dllexport) int RAW_GetWeaponTrailSlots(float* out32) { return raw::v70::FillWeaponTrailUniformSlotsV70(out32); }
extern "C" __declspec(dllexport) int RAW_GetParrySparkState(float* out8) { return raw::v60::FillParrySparkUniformsV60(out8); }
extern "C" __declspec(dllexport) int RAW_GetLockOnHudState(float* out8) { return raw::v60::FillLockOnHudUniformsV60(out8); }
extern "C" __declspec(dllexport) int RAW_GetUpscale4kState() { return raw::v60::GlobalV60Director().upscale4kEnabled.load() ? 1 : 0; }
