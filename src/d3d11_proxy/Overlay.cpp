// Overlay.cpp: Design-Canon 11-Domain RAW DX12 Studio UI + Unified Mouse/Keyboard/XInput Controller Stack.
// Zero SKSE dependency. Uses RawDesignTokens, RawInputEngine, RawStudioUi, and OverlayRows.
// Original work, MIT.
#include "Overlay.h"
#include "OverlayRows.h"
#include "HotReload.h"
#include "BridgeHookState.h"
#include "ProxyAPI.h"
#include "ProxyLog.h"
#include "Tonemap.h"
#include "StreamlineHost.h"
#include "Translate.h"
#include "TxMode.h"
#include "../ui/RawDesignTokens.h"
#include "../ui/RawInputEngine.h"
#include "../ui/RawStudioUi.h"
#include "../engine_rt/RawScriptVm.h"

#include <d3d11.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <vector>

namespace SB::Proxy
{
namespace
{
std::mutex g_m;
std::string g_text;
bool g_dirty = false;
ID3D11Texture2D* g_tex = nullptr;
UINT g_w = 0, g_h = 0;
DXGI_FORMAT g_fmt = DXGI_FORMAT_UNKNOWN;

bool g_menuOpen = false;
int  g_tab = 0;
int  g_sel = 0;
int  g_scroll = 0;
StudioUiState g_uiState{};

HWND g_hookHwnd = nullptr;
WNDPROC g_origWndProc = nullptr;
raw::ui::RawInputEngine g_input;
raw::ui::RawStudioUi    g_studio;
raw::ui::InputNavFrame  g_lastInput{};

LARGE_INTEGER g_qpcFreq{}, g_qpcLast{};
float g_emaMs = 11.0f;
uint32_t g_savedFrames = 0;
std::string g_statusTag;

static const char* const kLiveShaderPasses[8] = {
    "Lighting", "LightFog", "Clouds", "RtShadow", "RtWater", "FroxelPass", "Rawlss5Pass", "DofPass"
};

bool SubmitClipboardLiveShader()
{
    std::string src;
    if (OpenClipboard(nullptr)) {
        if (HANDLE h = GetClipboardData(CF_TEXT)) {
            if (const char* p = static_cast<const char*>(GlobalLock(h))) {
                src.assign(p);
                GlobalUnlock(h);
            }
        }
        CloseClipboard();
    }
    if (src.size() < 16) {
        g_statusTag = "  [Clipboard Empty]";
        g_savedFrames = 150;
        return false;
    }
    const char* pass = kLiveShaderPasses[std::clamp(g_uiState.liveShaderPass, 0, 7)];
    const bool ok = HotReload_SubmitLiveShader(pass, src, g_uiState.liveShaderGlsl);
    g_statusTag = ok ? (std::string("  [Compiling ") + pass + (g_uiState.liveShaderGlsl ? " GLSL]" : " HLSL]"))
                     : "  [Shader Busy]";
    g_savedFrames = 180;
    return ok;
}

void ForceReloadShadersAndInis()
{
    HotReload_ForceReloadAll();
    g_statusTag = "  [Reloading Shaders + INIs]";
    g_savedFrames = 180;
}

// Window subclass captures mouse/keyboard cleanly when RAW Studio is open and feeds wheel/coords to RawInputEngine.
LRESULT CALLBACK OverlayWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    if ((msg == WM_KEYDOWN || msg == WM_KEYUP || msg == WM_SYSKEYDOWN || msg == WM_SYSKEYUP) &&
        (wp == VK_F10 || wp == VK_F6)) {
        return 0;
    }
    if (g_menuOpen) {
        switch (msg) {
        case WM_SETCURSOR:
            SetCursor(LoadCursorA(nullptr, IDC_ARROW));
            return TRUE;
        case WM_MOUSEMOVE:
            g_input.OnMouseMove(int32_t(int16_t(LOWORD(lp))), int32_t(int16_t(HIWORD(lp))));
            return 0;
        case WM_LBUTTONDOWN: case WM_LBUTTONDBLCLK:
            g_input.OnMouseButton(0, true);
            return 0;
        case WM_LBUTTONUP:
            g_input.OnMouseButton(0, false);
            return 0;
        case WM_RBUTTONDOWN: case WM_RBUTTONDBLCLK:
            g_input.OnMouseButton(1, true);
            return 0;
        case WM_RBUTTONUP:
            g_input.OnMouseButton(1, false);
            return 0;
        case WM_MOUSEWHEEL: {
            const int delta = GET_WHEEL_DELTA_WPARAM(wp);
            g_input.OnMouseWheel(delta > 0 ? 1 : (delta < 0 ? -1 : 0));
            return 0;
        }
        case WM_INPUT: {
            UINT dwSize = 0;
            GetRawInputData(reinterpret_cast<HRAWINPUT>(lp), RID_INPUT, nullptr, &dwSize, sizeof(RAWINPUTHEADER));
            if (dwSize > 0 && dwSize <= 256) {
                uint8_t rawBuf[256]{};
                if (GetRawInputData(reinterpret_cast<HRAWINPUT>(lp), RID_INPUT, rawBuf, &dwSize, sizeof(RAWINPUTHEADER)) == dwSize) {
                    const auto* raw = reinterpret_cast<const RAWINPUT*>(rawBuf);
                    if (raw->header.dwType == RIM_TYPEMOUSE) {
                        RECT rc{};
                        GetClientRect(hwnd, &rc);
                        const int32_t cw = std::max<int32_t>(rc.right, 1920);
                        const int32_t ch = std::max<int32_t>(rc.bottom, 1080);
                        if ((raw->data.mouse.usFlags & MOUSE_MOVE_ABSOLUTE) == 0) {
                            g_input.OnMouseDelta(raw->data.mouse.lLastX, raw->data.mouse.lLastY, cw, ch);
                        }
                        const USHORT bf = raw->data.mouse.usButtonFlags;
                        if (bf & RI_MOUSE_LEFT_BUTTON_DOWN)  g_input.OnMouseButton(0, true);
                        if (bf & RI_MOUSE_LEFT_BUTTON_UP)    g_input.OnMouseButton(0, false);
                        if (bf & RI_MOUSE_RIGHT_BUTTON_DOWN) g_input.OnMouseButton(1, true);
                        if (bf & RI_MOUSE_RIGHT_BUTTON_UP)   g_input.OnMouseButton(1, false);
                        if (bf & RI_MOUSE_WHEEL) {
                            const short wd = static_cast<short>(raw->data.mouse.usButtonData);
                            g_input.OnMouseWheel(wd > 0 ? 1 : (wd < 0 ? -1 : 0));
                        }
                    }
                }
            }
            return 0;
        }
        case WM_MBUTTONDOWN: case WM_MBUTTONUP: case WM_MOUSEHWHEEL:
            return 0;
        case WM_KEYDOWN: case WM_KEYUP: case WM_SYSKEYDOWN: case WM_SYSKEYUP: case WM_CHAR:
            if (wp == VK_TAB || wp == VK_UP || wp == VK_DOWN || wp == VK_LEFT || wp == VK_RIGHT ||
                wp == VK_PRIOR || wp == VK_NEXT || wp == 'S' || wp == 's' || wp == 'L' || wp == 'l' ||
                wp == 'P' || wp == 'p' || wp == 'T' || wp == 't' || wp == 'Q' || wp == 'q' ||
                wp == 'R' || wp == 'r' || wp == VK_F5 || wp == VK_F6 || wp == VK_F7 || wp == VK_F8 ||
                wp == VK_F9 || wp == VK_ESCAPE || wp == VK_RETURN || wp == VK_SPACE ||
                wp == VK_END || wp == VK_INSERT || wp == VK_F10)
                return 0;
            break;
        }
    }
    return g_origWndProc ? CallWindowProcW(g_origWndProc, hwnd, msg, wp, lp) : DefWindowProcW(hwnd, msg, wp, lp);
}

void EnsureWndProcHook()
{
    if (g_hookHwnd && IsWindow(g_hookHwnd)) return;
    g_hookHwnd = nullptr;
    HWND target = FindWindowW(nullptr, L"Skyrim Special Edition");
    if (!target) target = GetForegroundWindow();
    if (!target) return;
    DWORD pid = 0;
    GetWindowThreadProcessId(target, &pid);
    if (pid != GetCurrentProcessId()) return;
    g_origWndProc = reinterpret_cast<WNDPROC>(SetWindowLongPtrW(target, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(OverlayWndProc)));
    if (g_origWndProc) g_hookHwnd = target;
}

std::string ExeDir()
{
    char exe[MAX_PATH]{};
    GetModuleFileNameA(nullptr, exe, MAX_PATH);
    std::string p(exe);
    const size_t sl = p.rfind('\\');
    return sl == std::string::npos ? std::string() : p.substr(0, sl + 1);
}

void SavePresetFile(const std::string& path, const char* tag)
{
    const auto& l = hook::Cfg().light;
    const auto tm = Tonemap_Get();
    const auto& sim = raw::ui::GetWorldSimTuning();
    bool ok = true;
    auto wF = [&](const char* sec, const char* k, float v) { char b[32]; std::snprintf(b, sizeof b, "%.4g", v); if (!WritePrivateProfileStringA(sec, k, b, path.c_str())) ok = false; };
    auto wI = [&](const char* sec, const char* k, int v) { char b[32]; std::snprintf(b, sizeof b, "%d", v); if (!WritePrivateProfileStringA(sec, k, b, path.c_str())) ok = false; };
    wI("Lighting", "Mode", l.mode); wI("Lighting", "Quality", g_uiState.hwTier); wI("Lighting", "HwTier", l.hwTier);
    wI("Lighting", "RtShadows", l.rtShadows ? 1 : 0); wI("Lighting", "RtSky", l.rtSky ? 1 : 0);
    wI("Lighting", "RtReflect", l.rtReflect ? 1 : 0); wI("Lighting", "RtOmm", l.rtOmm ? 1 : 0);
    wI("Lighting", "RtFar", l.rtFar ? 1 : 0); wI("Lighting", "RtSkin", l.rtSkin ? 1 : 0);
    wI("Lighting", "RtActors", l.rtActors ? 1 : 0); wI("Lighting", "RtRest", l.rtRest ? 1 : 0);
    wF("Lighting", "RtBounce", l.rtBounce); wF("Lighting", "RtBounceInterior", l.rtBounceInterior);
    wF("Lighting", "RtSkyStrength", l.rtSkyStrength); wF("Lighting", "RtSkyLength", l.rtSkyLength);
    wI("Lighting", "Clouds", l.clouds ? 1 : 0); wF("Lighting", "CloudCover", l.cloudCover);
    wF("Lighting", "CloudDensity", l.cloudDensity); wF("Lighting", "CloudShadow", l.cloudShadow);
    wI("Lighting", "VolumetricFog", l.volumetricFog ? 1 : 0); wI("Lighting", "FogReplacesGame", l.fogReplacesGame ? 1 : 0);
    wF("Lighting", "FogSunScale", l.fogSunScale); wI("Lighting", "Season", l.season);
    wI("Lighting", "Water", l.water ? 1 : 0); wF("Lighting", "WaterReflect", l.waterReflect);
    wF("Lighting", "WaterCaustics", l.waterCaustics); wF("Lighting", "WaterRefract", l.waterRefract);
    wF("Lighting", "Sss", l.sss); wF("Lighting", "AoStrength", l.aoStrength);
    wI("Lighting", "Tonemap", tm.enabled ? 1 : 0); wI("Lighting", "ToneCurve", tm.curve);
    wF("Lighting", "ExposureBias", tm.bias); wF("Lighting", "ExposureKey", tm.key);
    wI("Lighting", "LutIndex", tm.lutIndex); wF("Lighting", "LutStrength", tm.lutStrength);
    wI("Lighting", "OverlayMask", int(tm.overlayMask)); wF("Lighting", "ColorTempK", tm.colorTempK);
    wF("Lighting", "OklabSat", tm.oklabSat); wF("Lighting", "ShadowLift", tm.shadowLift); wF("Lighting", "HighlightKnee", tm.highlightKnee);
    wI("Lighting", "Rawlss5", l.rawlss5 ? 1 : 0); wI("Lighting", "Dof", l.dof ? 1 : 0);
    wF("Lighting", "DofFStop", l.dofFStop); wF("Lighting", "DofFocalMm", l.dofFocalMm); wF("Lighting", "DofRadius", l.dofRadius);
    wI("Translate", "GeometrySubdiv", sim.geomSubdivLevel > 0 ? 1 : 0);
    wI("WorldSim", "GeomSubdivLevel", sim.geomSubdivLevel); wF("WorldSim", "GeomCurvature", sim.geomCurvature);
    wF("WorldSim", "GeomDisplaceScale", sim.geomDisplaceScale); wI("WorldSim", "SnowVolumetric", sim.snowVolumetric ? 1 : 0);
    wF("WorldSim", "SnowMaxDepthU", sim.snowMaxDepthU); wI("WorldSim", "IkFoot", sim.ikFootEnabled ? 1 : 0);
    wI("WorldSim", "CombatAi", sim.combatAiEnabled ? 1 : 0); wF("WorldSim", "ParryWindowMs", sim.parryWindowMs);
    wF("WorldSim", "HitStopMs", sim.hitStopMs); wI("WorldSim", "DarkTheme", sim.darkTheme ? 1 : 0);
    WritePrivateProfileStringA(nullptr, nullptr, nullptr, path.c_str());
    OverlaySaveEngineIniIfLoaded();
    HotReload_SyncIniTime();
    g_statusTag = ok ? tag : "  [Save Failed]";
    g_savedFrames = 180;
}

void LoadPresetSlot(int slot)
{
    const std::string path = ExeDir() + "raw_presets\\slot_" + std::to_string(slot) + ".ini";
    if (GetFileAttributesA(path.c_str()) == INVALID_FILE_ATTRIBUTES) {
        g_statusTag = "  [Slot " + std::to_string(slot) + " Empty]";
        g_savedFrames = 150;
        return;
    }
    auto rI = [&](const char* sec, const char* k, int d) { return int(GetPrivateProfileIntA(sec, k, d, path.c_str())); };
    auto rF = [&](const char* sec, const char* k, float d) { char b[64]{}; GetPrivateProfileStringA(sec, k, "", b, sizeof b, path.c_str()); return b[0] ? std::strtof(b, nullptr) : d; };
    auto& l = hook::Cfg().light;
    auto tm = Tonemap_Get();
    auto& sim = raw::ui::GetWorldSimTuning();
    l.mode = rI("Lighting", "Mode", l.mode);
    g_uiState.hwTier = std::clamp(rI("Lighting", "Quality", g_uiState.hwTier), 0, 4);
    l.rtShadows = rI("Lighting", "RtShadows", l.rtShadows) != 0; l.rtSky = rI("Lighting", "RtSky", l.rtSky) != 0;
    l.rtReflect = rI("Lighting", "RtReflect", l.rtReflect) != 0; l.rtOmm = rI("Lighting", "RtOmm", l.rtOmm) != 0;
    l.rtBounce = rF("Lighting", "RtBounce", l.rtBounce); l.rtBounceInterior = rF("Lighting", "RtBounceInterior", l.rtBounceInterior);
    l.clouds = rI("Lighting", "Clouds", l.clouds) != 0; l.cloudCover = rF("Lighting", "CloudCover", l.cloudCover);
    l.volumetricFog = rI("Lighting", "VolumetricFog", l.volumetricFog) != 0; l.water = rI("Lighting", "Water", l.water) != 0;
    l.dof = rI("Lighting", "Dof", l.dof) != 0; l.dofFStop = rF("Lighting", "DofFStop", l.dofFStop);
    tm.curve = rI("Lighting", "ToneCurve", tm.curve); tm.bias = rF("Lighting", "ExposureBias", tm.bias);
    tm.colorTempK = rF("Lighting", "ColorTempK", tm.colorTempK); tm.oklabSat = rF("Lighting", "OklabSat", tm.oklabSat);
    sim.geomSubdivLevel = std::clamp(rI("WorldSim", "GeomSubdivLevel", sim.geomSubdivLevel), 0, 2);
    sim.geomCurvature = std::clamp(rF("WorldSim", "GeomCurvature", sim.geomCurvature), 0.0f, 1.25f);
    sim.snowVolumetric = rI("WorldSim", "SnowVolumetric", sim.snowVolumetric) != 0;
    sim.snowMaxDepthU = std::clamp(rF("WorldSim", "SnowMaxDepthU", sim.snowMaxDepthU), 4.0f, 48.0f);
    sim.combatAiEnabled = rI("WorldSim", "CombatAi", sim.combatAiEnabled) != 0;
    Tonemap_Set(tm);
    hook::LightingApplyTuning();
    g_statusTag = "  [Loaded Slot " + std::to_string(slot) + "]";
    g_savedFrames = 180;
}

void SaveCurrentConfig()
{
    const std::string dir = ExeDir();
    if (dir.empty()) return;
    SavePresetFile(dir + "d3d11_proxy.ini", "  [Saved d3d11_proxy.ini + raw_engine.ini]");
    if (g_tab == 10) {
        CreateDirectoryA((dir + "raw_presets").c_str(), nullptr);
        SavePresetFile(dir + "raw_presets\\slot_" + std::to_string(g_uiState.presetSlot) + ".ini",
                       ("  [Saved Slot " + std::to_string(g_uiState.presetSlot) + " + INIs]").c_str());
    }
}

void ExportCameraRecipe()
{
    const std::string dir = ExeDir();
    if (dir.empty()) return;
    const std::string capDir = dir + "raw_captures";
    CreateDirectoryA(capDir.c_str(), nullptr);
    SYSTEMTIME st{}; GetLocalTime(&st);
    char fname[128];
    std::snprintf(fname, sizeof fname, "\\RAW_%04u%02u%02u_%02u%02u%02u_recipe.ini",
                  st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
    SavePresetFile(capDir + fname, "  [Recipe Exported]");
}

} // namespace

void Overlay_Set(const std::string& text)
{
    std::lock_guard<std::mutex> g(g_m);
    if (text == g_text) return;
    g_text = text;
    g_dirty = true;
}

extern "C" __declspec(dllexport) int PG_IsMenuOpen()
{
    return g_menuOpen ? 1 : 0;
}

extern "C" __declspec(dllexport) raw::ui::WorldSimTuning* PG_GetWorldSimTuning()
{
    return &raw::ui::GetWorldSimTuning();
}

extern "C" __declspec(dllexport) void PG_GetCombatInput(uint32_t* outFlags)
{
    if (!outFlags) return;
    uint32_t f = 0;
    if (g_lastInput.combatBlockHeld) f |= 1u;
    if (g_lastInput.combatBlockEdge) f |= 2u;
    if (g_lastInput.combatDodgeEdge) f |= 4u;
    if (g_lastInput.combatHeavyEdge) f |= 8u;
    if (g_lastInput.quickWheelHeld)  f |= 16u;
    *outFlags = f;
}

void Overlay_Draw()
{
    float dtSec = 0.016f;
    if (!g_qpcFreq.QuadPart) {
        QueryPerformanceFrequency(&g_qpcFreq);
        QueryPerformanceCounter(&g_qpcLast);
    } else {
        LARGE_INTEGER now{};
        QueryPerformanceCounter(&now);
        const float ms = float(double(now.QuadPart - g_qpcLast.QuadPart) * 1000.0 / double(g_qpcFreq.QuadPart));
        g_qpcLast = now;
        if (ms > 0.5f && ms < 250.0f) {
            g_emaMs = g_emaMs * 0.90f + ms * 0.10f;
            dtSec = ms * 0.001f;
        }
    }
    if (g_savedFrames > 0) --g_savedFrames;

    OverlaySyncInitialTier(g_uiState);
    EnsureWndProcHook();
    const bool wasMenuOpen = g_menuOpen;
    g_lastInput = g_input.Poll(g_hookHwnd, g_menuOpen, dtSec);
    if (g_lastInput.toggleStudio) { g_menuOpen = !g_menuOpen; }
    if (g_menuOpen && g_lastInput.back) { g_menuOpen = false; }

    if (g_lastInput.cyclePreset) {
        OverlayApplyTierPreset((g_uiState.hwTier + 1) % 5, g_uiState, g_statusTag);
        g_savedFrames = 180;
    } else if (g_lastInput.directPreset >= 0) {
        OverlayApplyTierPreset(g_lastInput.directPreset, g_uiState, g_statusTag);
        g_savedFrames = 180;
    }
    if (g_lastInput.reloadShaders) ForceReloadShadersAndInis();

    if (g_menuOpen && !wasMenuOpen) {
        ClipCursor(nullptr);
        int sc = ShowCursor(TRUE);
        while (sc < 0 && sc > -32) sc = ShowCursor(TRUE);
        SetCursor(LoadCursorA(nullptr, IDC_ARROW));
        if (g_hookHwnd) {
            POINT pt{520, 320};
            g_input.OnMouseMove(pt.x, pt.y);
            ClientToScreen(g_hookHwnd, &pt);
            SetCursorPos(pt.x, pt.y);
        }
        g_lastInput = g_input.Poll(g_hookHwnd, g_menuOpen, 0.001f);
        Log("[Overlay] RAW Studio UI opened (F10/End) - cursor unlocked");
    } else if (!g_menuOpen && wasMenuOpen) {
        int sc = ShowCursor(FALSE);
        while (sc >= 0 && sc < 32) sc = ShowCursor(FALSE);
        Log("[Overlay] RAW Studio UI closed (F10/End) - gameplay cursor restored");
    }
    if (g_menuOpen) {
        ClipCursor(nullptr);
        SetCursor(LoadCursorA(nullptr, IDC_ARROW));
        if (g_hookHwnd) {
            POINT syncPt{g_lastInput.mouseX, g_lastInput.mouseY};
            ClientToScreen(g_hookHwnd, &syncPt);
            SetCursorPos(syncPt.x, syncPt.y);
        }
    }

    std::string bannerText;
    bool bannerDirty = false;
    {
        std::lock_guard<std::mutex> g(g_m);
        bannerText = g_text;
        bannerDirty = g_dirty;
        g_dirty = false;
    }

    const bool drawStudio = bannerText.empty() && g_menuOpen;
    if (!drawStudio && bannerText.empty()) return;

    auto* pi = PG_GetProxyInterface();
    if (!pi || !pi->device || !pi->context || !pi->swapChain) return;
    ID3D11Texture2D* bb = nullptr;
    if (FAILED(pi->swapChain->GetBuffer(0, IID_PPV_ARGS(&bb))) || !bb) return;
    D3D11_TEXTURE2D_DESC bd{};
    bb->GetDesc(&bd);
    const bool bgra = bd.Format == DXGI_FORMAT_B8G8R8A8_UNORM || bd.Format == DXGI_FORMAT_B8G8R8A8_UNORM_SRGB;
    const bool rgba = bd.Format == DXGI_FORMAT_R8G8B8A8_UNORM || bd.Format == DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
    if ((!bgra && !rgba) || bd.SampleDesc.Count != 1) { bb->Release(); return; }

    const uint32_t maxW = bd.Width > 32 ? bd.Width - 32 : bd.Width;
    const uint32_t maxH = bd.Height > 32 ? bd.Height - 32 : bd.Height;
    const int32_t panelX = 16, panelY = 16;

    std::vector<uint8_t> px;
    uint32_t w = 0, h = 0;
    bool needUpload = false;

    if (drawStudio) {
        auto rows = OverlayBuildRows(g_tab, g_uiState);
        const int nRows = int(rows.size());
        auto& sim = raw::ui::GetWorldSimTuning();

        const auto hit = g_studio.HitTest(panelX, panelY, maxW, maxH, g_lastInput, nRows, g_scroll);
        if (hit.cyclePresetClicked) {
            OverlayApplyTierPreset((g_uiState.hwTier + 1) % 5, g_uiState, g_statusTag);
            g_savedFrames = 180;
        }
        if (hit.reloadClicked) ForceReloadShadersAndInis();
        if (hit.toggleThemeClicked || g_lastInput.toggleTheme) sim.darkTheme = !sim.darkTheme;
        if (hit.toggleMotionClicked) sim.reducedMotion = !sim.reducedMotion;
        if (hit.saveClicked || g_lastInput.save) SaveCurrentConfig();
        if (g_lastInput.load) LoadPresetSlot(g_uiState.presetSlot);
        if (hit.exportClicked || g_lastInput.exportRecipe) ExportCameraRecipe();

        if (hit.clickedTab >= 0) { g_tab = hit.clickedTab; g_sel = 0; g_scroll = 0; }
        if (g_lastInput.nextTab) { g_tab = (g_tab + 1) % raw::ui::RawStudioUi::kDomainCount; g_sel = 0; g_scroll = 0; }
        if (g_lastInput.prevTab) { g_tab = (g_tab + raw::ui::RawStudioUi::kDomainCount - 1) % raw::ui::RawStudioUi::kDomainCount; g_sel = 0; g_scroll = 0; }

        rows = OverlayBuildRows(g_tab, g_uiState);
        const int curRows = int(rows.size());
        g_sel = std::clamp(g_sel, 0, std::max(curRows - 1, 0));

        if (g_lastInput.wheelDelta != 0) {
            g_scroll = std::clamp(g_scroll - g_lastInput.wheelDelta, 0, std::max(0, curRows - 14));
        }
        if (g_lastInput.up && curRows > 0)   g_sel = (g_sel + curRows - 1) % curRows;
        if (g_lastInput.down && curRows > 0) g_sel = (g_sel + 1) % curRows;
        if (g_sel < g_scroll) g_scroll = g_sel;
        if (g_sel >= g_scroll + 14) g_scroll = g_sel - 13;

        const StudioRowCallbacks cb{&SaveCurrentConfig, &LoadPresetSlot, &ForceReloadShadersAndInis, &SubmitClipboardLiveShader};
        const float fine = g_lastInput.fineMod ? 0.25f : (g_lastInput.coarseMod ? 2.5f : 1.0f);
        if (hit.sliderDragged && hit.clickedRow >= 0 && hit.clickedRow < curRows) {
            g_sel = hit.clickedRow;
            if (rows[size_t(g_sel)].kind == raw::ui::RowKind::Slider) {
                OverlayApplyRowEdit(g_tab, g_sel, 0, true, hit.sliderNorm, 1.0f, g_uiState, cb, g_statusTag, g_savedFrames);
            }
        } else if (hit.clickedRow >= 0 && hit.clickedRow < curRows) {
            g_sel = hit.clickedRow;
            OverlayApplyRowEdit(g_tab, g_sel, 1, false, 0.0f, fine, g_uiState, cb, g_statusTag, g_savedFrames);
        } else if (g_lastInput.left) {
            OverlayApplyRowEdit(g_tab, g_sel, -1, false, 0.0f, fine, g_uiState, cb, g_statusTag, g_savedFrames);
        } else if (g_lastInput.right || g_lastInput.confirm) {
            OverlayApplyRowEdit(g_tab, g_sel, 1, false, 0.0f, fine, g_uiState, cb, g_statusTag, g_savedFrames);
        }
        if (hit.wheelClicked) {
            auto tm = Tonemap_Get();
            tm.colorTempK = hit.wheelTempK;
            tm.oklabSat = hit.wheelSat;
            Tonemap_Set(tm);
        }

        rows = OverlayBuildRows(g_tab, g_uiState);
        const auto& l = hook::Cfg().light;
        const auto tm = Tonemap_Get();
        raw::ui::StudioTelemetry tel{};
        tel.fps = g_emaMs > 0.1f ? 1000.0f / g_emaMs : 0.0f;
        tel.frameMs = g_emaMs;
        tel.bridgeReady = l.mode > 0 && hook::Bridge() && hook::Bridge()->Ready();
        tel.sm69Active = true;
        tel.rawlssActive = l.rawlss5;
        tel.rtActive = l.rtShadows;
        tel.hwTier = g_uiState.hwTier;
        tel.statusMessage = g_savedFrames ? g_statusTag : std::string();
        tel.colorTempK = tm.colorTempK;
        tel.oklabSat = tm.oklabSat;
        tel.dofFocalMm = l.dofFocalMm;
        tel.dofFStop = l.dofFStop;
        tel.dofBokehShape = l.dofBokehShape;
        tel.exposureBias = tm.bias;
        tel.highlightKnee = tm.highlightKnee;
        tel.shadowLift = tm.shadowLift;
        tel.snowDepthAvgU = l.snow * sim.snowMaxDepthU;

        static float s_scriptSimSec = 0.0f;
        s_scriptSimSec += dtSec;
        static const std::string s_scriptDir = ExeDir() + "raw_scripts";
        RAW_ScriptVmTick(dtSec, s_scriptSimSec, s_scriptDir.c_str());
        raw::script::VmTelemetry vmTel{};
        RAW_ScriptVmGetTelemetry(&vmTel);
        if (tel.statusMessage.empty()) {
            char vmBuf[96]{};
            std::snprintf(vmBuf, sizeof vmBuf, "  [RawScriptVM %.0f Mops/s]", vmTel.benchMopsPerSec);
            tel.statusMessage = vmBuf;
        }

        static std::vector<uint8_t> s_cachedBasePx;
        static uint32_t s_cachedW = 0, s_cachedH = 0;
        static uint64_t s_cachedKey = 0;
        static uint32_t s_uiFrameCounter = 0;
        ++s_uiFrameCounter;
        const bool anyUiEdit = (hit.clickedTab >= 0 || hit.clickedRow >= 0 || hit.sliderDragged || hit.wheelClicked ||
                                hit.cyclePresetClicked || hit.reloadClicked ||
                                hit.toggleThemeClicked || hit.toggleMotionClicked || hit.saveClicked || hit.exportClicked ||
                                g_lastInput.cyclePreset || g_lastInput.directPreset >= 0 || g_lastInput.reloadShaders ||
                                g_lastInput.nextTab || g_lastInput.prevTab || g_lastInput.up || g_lastInput.down ||
                                g_lastInput.left || g_lastInput.right || g_lastInput.confirm || g_lastInput.wheelDelta != 0);
        uint64_t stateKey = 1469598103934665603ULL;
        auto mixKey = [&](uint64_t v) { stateKey ^= v; stateKey *= 1099511628211ULL; };
        mixKey(uint64_t(maxW)); mixKey(uint64_t(maxH));
        mixKey(uint64_t(g_tab)); mixKey(uint64_t(g_sel));
        mixKey(uint64_t(hit.hoveredRow + 2)); mixKey(uint64_t(hit.hoveredTab + 2));
        mixKey(uint64_t(g_scroll)); mixKey(uint64_t(sim.darkTheme ? 1 : 0));
        mixKey(uint64_t(g_uiState.hwTier));
        mixKey(uint64_t(s_uiFrameCounter / 20u));
        if (anyUiEdit || s_cachedBasePx.empty() || stateKey != s_cachedKey) {
            raw::ui::InputNavFrame offscreenCursor = g_lastInput;
            offscreenCursor.mouseX = -100;
            offscreenCursor.mouseY = -100;
            if (g_studio.RenderStudio(maxW, maxH, g_tab, g_sel, hit.hoveredRow, hit.hoveredTab, g_scroll,
                                      rows, tel, sim, offscreenCursor, panelX, panelY, g_input.FooterHint(),
                                      s_cachedBasePx, s_cachedW, s_cachedH)) {
                s_cachedKey = stateKey;
            }
        }
        if (!s_cachedBasePx.empty() && s_cachedW > 0 && s_cachedH > 0) {
            px = s_cachedBasePx;
            w = s_cachedW;
            h = s_cachedH;
            const int cmx = g_lastInput.mouseX - panelX;
            const int cmy = g_lastInput.mouseY - panelY;
            for (int dy = 0; dy <= 24; ++dy) {
                const int py = cmy + dy;
                if (py < 0 || py >= int(h)) continue;
                const int span = (dy <= 16) ? ((dy * 11) / 16) : (11 - ((dy - 16) * 6) / 8);
                for (int dx = -1; dx <= span + 1; ++dx) {
                    const int pxx = cmx + dx;
                    if (pxx < 0 || pxx >= int(w)) continue;
                    const bool edge = (dx <= 0 || dx >= span || dy == 0 || (dy == 16 && dx > 6) || dy == 24);
                    uint8_t* dst = px.data() + (size_t(py) * size_t(w) + size_t(pxx)) * 4u;
                    dst[0] = edge ? 18 : 250;
                    dst[1] = edge ? 20 : 250;
                    dst[2] = edge ? 24 : 252;
                    dst[3] = 255;
                }
            }
            needUpload = true;
        }
    } else if (bannerDirty || !g_tex || g_fmt != bd.Format) {
        needUpload = g_studio.RenderBanner(bannerText, maxW, raw::ui::GetWorldSimTuning().darkTheme, px, w, h);
    }

    if (needUpload && !px.empty()) {
        if (rgba) {
            for (size_t i = 0; i < px.size(); i += 4) std::swap(px[i], px[i + 2]);
        }
        if (g_tex && (g_w != w || g_h != h || g_fmt != bd.Format)) {
            g_tex->Release(); g_tex = nullptr;
        }
        if (!g_tex) {
            D3D11_TEXTURE2D_DESC d{};
            d.Width = w; d.Height = std::min(h, maxH); d.MipLevels = 1; d.ArraySize = 1; d.Format = bd.Format;
            d.SampleDesc.Count = 1; d.Usage = D3D11_USAGE_DEFAULT;
            D3D11_SUBRESOURCE_DATA init{px.data(), w * 4, 0};
            if (SUCCEEDED(pi->device->CreateTexture2D(&d, &init, &g_tex))) { g_w = d.Width; g_h = d.Height; g_fmt = bd.Format; }
            else Log("[Overlay] studio texture %ux%u failed", w, h);
        } else {
            D3D11_BOX box{0, 0, 0, g_w, g_h, 1};
            pi->context->UpdateSubresource(g_tex, 0, &box, px.data(), w * 4, 0);
        }
    }
    if (g_tex) pi->context->CopySubresourceRegion(bb, 0, UINT(panelX), UINT(panelY), 0, g_tex, 0, nullptr);
    bb->Release();
}

} // namespace SB::Proxy
