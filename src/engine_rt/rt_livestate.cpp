// Live engine state (RAW engine runtime). Original work, MIT. See rt_livestate.h.
#include "rt_livestate.h"
#include "rt_control.h"
#include "rt_version.h"

#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <vector>

#include "rt_emitters.h"
#include "rt_view.h"

extern "C" uint64_t RAW_EngineView(raw::rt::EngineView* out);

namespace raw::rt {
namespace {


constexpr uint32_t kMaxLights = 512;

const uint8_t* g_base = nullptr;
uint32_t kShaderState = 0, kGraphicsState = 0;   // from the version table at LiveStateInit
std::string g_out;
uint64_t g_frame = 0;
uint32_t g_every = 0;
bool g_exportEmitters = false;   // emitter lights join RAW_EngineLights only when on ([EngineRT] EmitterLights, `emitters export`)

struct Snapshot {
    uint64_t frame = 0;
    bool ok = false, interior = false, insideFrame = false;
    float timers[5] = {}, grid[2] = {}, ambientSpec[4] = {}, charLight[4] = {}, waterIntersect = 0;
    uint32_t technique = 0, inWater = 0, active = 0, casters = 0;
    std::vector<EngineLight> lights;
    std::vector<std::string> names;   // per light: its own name and its parents', lower case
    uint32_t emitters = 0;
};
Snapshot g_snap;
std::mutex g_m;   // guards g_snap for RAW_EngineLights callers on other threads
// Cell-persistent camera-independent light registry: prevents Skyrim's CPU frustum culler from dropping
// interior hearths/candles/chandeliers behind the camera when walking or turning in inns & dungeons!
uint32_t g_cachedCellId = 0;
std::vector<EngineLight> g_cellLights;

template <class T> T At(const uint8_t* p, uint32_t off) { T v; std::memcpy(&v, p + off, sizeof v); return v; }

// a BSFixedString's characters (NiObjectNET +0x10), lower case, printable only
void AppendName(const uint8_t* obj, std::string* out) {
    const char* p = At<const char*>(obj, 0x10);
    if (!p) return;
    if (!out->empty()) *out += '/';
    for (int i = 0; i < 40 && p[i]; ++i) {
        const char c = p[i];
        if (c < 32 || c > 126) return;
        *out += char(c >= 'A' && c <= 'Z' ? c + 32 : c);
    }
}

// the light's name and up to three parents' (NiAVObject parent +0x30)
std::string Names(const uint8_t* ni) {
    std::string s;
    for (int d = 0; ni && d < 4; ++d) {
        AppendName(ni, &s);
        ni = At<const uint8_t*>(ni, 0x30);
    }
    return s;
}

// What the light belongs to: the first node up the chain with a reference (NiAVObject userData +0xF8). A light
// form (base +0x40, form type +0x1A == 31) that flickers or pulses (OBJ_LIGH flags at +0xEC: flicker 8, slow 64,
// pulse 128, slow pulse 256) or can be carried (2) is fire or a torch; a light under an actor (ACHR, 62) that is
// not a light form is a magic or effect light. Placed lights' nodes are all named "ptlight" (ec7-2), so names
// alone did not tell them apart.
uint32_t OwnerFlags(const uint8_t* ni) {
    for (int d = 0; ni && d < 6; ++d) {
        const uint8_t* ref = At<const uint8_t*>(ni, 0xF8);
        if (ref) {
            const uint8_t refType = ref[0x1A];
            const uint8_t* base = At<const uint8_t*>(ref, 0x40);
            if (base && base[0x1A] == 31) {
                const uint32_t lf = At<uint32_t>(base, 0xEC);
                return (lf & (2u | 8u | 64u | 128u | 256u)) ? kLightFire : 0u;
            }
            return refType == 62 ? kLightMagic : 0u;
        }
        ni = At<const uint8_t*>(ni, 0x30);
    }
    return 0;
}

bool ReadLight(const uint8_t* bsl, uint32_t flags, EngineLight* L, std::string* names = nullptr) {
    if (!bsl) return false;
    const uint8_t* ni = At<const uint8_t*>(bsl, 0x48);
    if (!ni) return false;
    constexpr uintptr_t kNiLightWorldTransOffset  = 0xA0u;
    constexpr uintptr_t kNiLightDiffuseOffset     = 0x11Cu;
    constexpr uintptr_t kNiLightRadiusOffset      = 0x128u;
    constexpr uintptr_t kNiLightFadeOffset        = 0x134u;
    static_assert(kNiLightDiffuseOffset < kNiLightRadiusOffset && kNiLightRadiusOffset < kNiLightFadeOffset,
                  "NiLight field offset ordering guard");
    if (flags & 4) {
        // NiDirectionalLight: world.rotate (+0x7C) column 0 is light travel direction; negate for vector toward sun/moon.
        const float dx = -At<float>(ni, 0x7C + 0);
        const float dy = -At<float>(ni, 0x7C + 12);
        const float dz = -At<float>(ni, 0x7C + 24);
        const float len = std::sqrt(dx * dx + dy * dy + dz * dz);
        if (len > 1e-5f) { L->pos[0] = dx / len; L->pos[1] = dy / len; L->pos[2] = dz / len; }
        else { L->pos[0] = L->pos[1] = L->pos[2] = 0.0f; }
    } else {
        // the NiLight's world translation (NiAVObject world transform +0x7C, translation +0x24); BSLight +0x50 read zero
        std::memcpy(L->pos, ni + kNiLightWorldTransOffset, 12);
    }
    const float fade = At<float>(ni, kNiLightFadeOffset);
    float diffuse[3];
    std::memcpy(diffuse, ni + kNiLightDiffuseOffset, 12);
    for (int i = 0; i < 3; ++i) L->color[i] = diffuse[i] * fade;
    L->radius = At<float>(ni, kNiLightRadiusOffset);
    L->fade = fade;
    L->flags = flags | (bsl[0x44] ? 1u : 0u);
    L->pad = 0;
    if (names && !(flags & 4)) {
        *names = Names(ni);
        L->flags |= LightFlagsFromNames(*names) | OwnerFlags(ni);
    }
    return true;
}

// lights of one BSTArray of BSLight pointers (NiPointer holds the raw pointer)
uint32_t ReadArray(const uint8_t* arr, uint32_t flags, Snapshot* s) {
    const auto* data = At<const uint8_t* const*>(arr, 0x00);
    const uint32_t size = At<uint32_t>(arr, 0x10);
    if (!data || size > 4096) return 0;
    for (uint32_t i = 0; i < size && s->lights.size() < kMaxLights; ++i) {
        EngineLight L{};
        std::string n;
        if (ReadLight(data[i], flags, &L, &n)) { s->lights.push_back(L); s->names.push_back(std::move(n)); }
    }
    return size;
}

// outside Read: its structured exception handler cannot hold objects that need unwinding
__declspec(noinline) void Push(Snapshot* s, const EngineLight& L, const uint8_t* bslForName, const char* fixed) {
    s->lights.push_back(L);
    s->names.push_back(fixed ? std::string(fixed) : Names(At<const uint8_t*>(bslForName, 0x48)));
}

// glowing effect and particle draws (rt_emitters.h) join as point lights flagged kLightEmitter
void AddEmitters(Snapshot* s) {
    for (const Emitter& e : EmittersLast()) {
        if (s->lights.size() >= kMaxLights) return;
        EngineLight L{};
        std::memcpy(L.pos, e.pos, 12);
        // an estimate, not an authored light: four times the glow's size, its summed colour at a quarter
        L.radius = std::clamp(e.radius * 4.0f, 64.0f, 512.0f);
        for (int i = 0; i < 3; ++i) L.color[i] = std::min(e.color[i] * 0.25f, 4.0f);
        L.fade = 1.0f;
        L.flags = 1u | e.flags;
        s->lights.push_back(L);
        s->names.push_back("emitter");
        ++s->emitters;
    }
}

bool Read(Snapshot* s) {
    constexpr uintptr_t kShaderStateTimersOffset       = 0x20u;
    constexpr uintptr_t kShaderStateGridOffset         = 0xB0u;
    constexpr uintptr_t kShaderStateAmbientSpecOffset  = 0xFCu;
    constexpr uintptr_t kShaderStateCharLightOffset    = 0x10Cu;
    constexpr uintptr_t kSsnActiveLightsArrayOffset    = 0x130u;
    constexpr uintptr_t kSsnShadowCastersArrayOffset   = 0x230u;
    static_assert(kShaderStateCharLightOffset == kShaderStateAmbientSpecOffset + 16u,
                  "BSGraphics::RendererShadowState charLight follows ambientSpec");
    __try {
        if (!kShaderState || !kGraphicsState) return false;
        const uint8_t* st = g_base + kShaderState;
        std::memcpy(s->timers, st + kShaderStateTimersOffset, sizeof s->timers);
        s->interior = st[0x44] != 0;
        std::memcpy(s->grid, st + kShaderStateGridOffset, 8);
        s->technique = At<uint32_t>(st, 0xBC);
        std::memcpy(s->ambientSpec, st + kShaderStateAmbientSpecOffset, 16);
        std::memcpy(s->charLight, st + kShaderStateCharLightOffset, 16);
        s->inWater = At<uint32_t>(st, 0x128);
        s->waterIntersect = At<float>(st, 0x144);
        s->insideFrame = (g_base + kGraphicsState)[0x50] != 0;
        s->lights.clear();
        s->names.clear();
        const uint8_t* ssn = At<const uint8_t*>(st, 0x00);
        if (ssn) {
            EngineLight sun{};
            if (ReadLight(At<const uint8_t*>(ssn, 0x200), 4, &sun)) { sun.pad = s->inWater; Push(s, sun, nullptr, "sun"); }
            s->active = ReadArray(ssn + kSsnActiveLightsArrayOffset, 0, s);
            // Engine-level dynamic shadowcaster & physical blackbody flame-flicker ownership:
            // 1) Promote every active point/torch/spell light in ShadowSceneNode to shadow-casting status (flag 2).
            // 2) Smooth Skyrim's harsh 2011 linear triangle flicker on fire/torch lights (kLightFire) via per-light
            //    temporal EMA + subtle organic dual-harmonic blackbody warmth (warmer amber on dips, crisp gold on flares).
            const double tSec = double(GetTickCount64() % 3600000ull) / 1000.0;
            for (auto& x : s->lights) {
                if (x.flags & 4) continue;
                x.flags |= 2;
                if (x.flags & kLightFire) {
                    // Silky, slow organic hearth breath (replaces harsh 11.7 rad/s 2011 flicker with 0.12 EMA + gentle +/-2.2% glow).
                    const float phase = (x.pos[0] * 0.017f + x.pos[1] * 0.013f + x.pos[2] * 0.029f);
                    const float breath = float(std::sin(tSec * 1.85 + phase) * 0.022);
                    for (const auto& prev : g_snap.lights) {
                        if ((prev.flags & 4) || !(prev.flags & kLightFire)) continue;
                        const float dx = x.pos[0] - prev.pos[0], dy = x.pos[1] - prev.pos[1], dz = x.pos[2] - prev.pos[2];
                        if (dx*dx + dy*dy + dz*dz < 24.0f * 24.0f) {
                            for (int c = 0; c < 3; ++c) x.color[c] = prev.color[c] + (x.color[c] - prev.color[c]) * 0.12f;
                            break;
                        }
                    }
                    // Organic blackbody tint shift + expanded 2027 reach on hearths/torches/candles directly from ShadowSceneNode.
                    x.radius = std::min(x.radius * 1.22f, 2400.0f);
                    x.color[0] *= (1.0f + breath * 0.85f);
                    x.color[1] *= (1.0f + breath * 1.00f);
                    x.color[2] *= (1.0f + breath * 1.15f);
                }
            }
            // shadow casters are also in the active list: mark them there, add any that are not
            const auto* data = At<const uint8_t* const*>(ssn + kSsnShadowCastersArrayOffset, 0x00);
            const uint32_t n = std::min<uint32_t>(At<uint32_t>(ssn + kSsnShadowCastersArrayOffset, 0x10), 128);
            s->casters = data ? n : 0;
            for (uint32_t i = 0; data && i < n; ++i) {
                EngineLight L{};
                if (!ReadLight(data[i], 2, &L)) continue;
                bool found = false;
                for (auto& x : s->lights)
                    if (!std::memcmp(x.pos, L.pos, 12) && !(x.flags & 4)) { x.flags |= 2; found = true; break; }
                if (!found && s->lights.size() < kMaxLights) Push(s, L, data[i], nullptr);
            }
        }
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

std::string Json(const Snapshot& s, bool withLights) {
    char b[1024];
    std::snprintf(b, sizeof b,
                  "{\"cmd\":\"live\",\"frame\":%llu,\"ok\":%s,\"interior\":%s,\"technique\":\"0x%X\",\"grid_center\":[%.0f,%.0f],"
                  "\"timers\":[%.3f,%.3f,%.3f,%.3f,%.3f],\"ambient_specular\":[%.3f,%.3f,%.3f,%.3f],"
                  "\"character_light\":[%.3f,%.3f,%.3f,%.3f],\"camera_in_water\":%u,\"water_intersect\":%.3f,"
                  "\"inside_frame\":%s,\"active_lights\":%u,\"shadow_casters\":%u,"
                  "\"emitter_lights\":%u,\"lights_out\":%zu",
                  (unsigned long long)s.frame, s.ok ? "true" : "false", s.interior ? "true" : "false", s.technique, s.grid[0],
                  s.grid[1], s.timers[0], s.timers[1], s.timers[2], s.timers[3], s.timers[4], s.ambientSpec[0],
                  s.ambientSpec[1], s.ambientSpec[2], s.ambientSpec[3], s.charLight[0], s.charLight[1], s.charLight[2],
                  s.charLight[3], s.inWater, s.waterIntersect,
                  s.insideFrame ? "true" : "false", s.active, s.casters, s.emitters, s.lights.size());
    std::string out = b;
    out += "," + ViewJson();
    if (withLights) {
        out += ",\"lights\":[";
        for (size_t i = 0; i < s.lights.size() && i < 64; ++i) {
            const auto& L = s.lights[i];
            std::snprintf(b, sizeof b, "%s{\"pos\":[%.1f,%.1f,%.1f],\"radius\":%.1f,\"color\":[%.3f,%.3f,%.3f],\"flags\":%u,\"name\":\"%s\"}",
                          i ? "," : "", L.pos[0], L.pos[1], L.pos[2], L.radius, L.color[0], L.color[1], L.color[2], L.flags,
                          i < s.names.size() ? s.names[i].c_str() : "");
            out += b;
        }
        out += "]";
    }
    return out + "}";
}

void Append(const std::string& line) {
    FILE* f = std::fopen((g_out + "\\live_state.jsonl").c_str(), "a");
    if (f) { std::fprintf(f, "%s\n", line.c_str()); std::fclose(f); }
}

void SyncCellLights(Snapshot* s) {
    EngineView ev{};
    RAW_EngineView(&ev);
    if (!ev.ok) {
        g_cellLights.clear();
        g_cachedCellId = 0;
        return;
    }
    // Unified World-Space Persistent Light Registry (BOTH interiors AND exteriors!):
    // - Interiors: keyed by cellFormId, retains 100% of room lights regardless of camera angle/frustum.
    // - Exteriors: keyed by worldspaceFormId, retains every seen streetlamp/campfire/torch within 7,500u
    //   of the player so turning the camera NEVER drops lights behind you!
    const uint32_t spaceKey = s->interior ? ev.cellFormId : (ev.worldspaceFormId | 0x80000000u);
    if (spaceKey == 0 || spaceKey != g_cachedCellId) {
        g_cellLights.clear();
        g_cachedCellId = spaceKey;
        if (spaceKey != 0) {
            HavokFixNotifyCellChange(spaceKey, s->interior);
        }
    }
    if (!s->interior) {
        // Prune distant exterior lights beyond 7,500u from player so the cache stays fresh as you travel across Skyrim:
        g_cellLights.erase(std::remove_if(g_cellLights.begin(), g_cellLights.end(), [&](const EngineLight& c) {
            const float dx = c.pos[0] - ev.playerPos[0], dy = c.pos[1] - ev.playerPos[1], dz = c.pos[2] - ev.playerPos[2];
            return (dx * dx + dy * dy + dz * dz) > 7500.0f * 7500.0f;
        }), g_cellLights.end());
    }
    for (const auto& L : s->lights) {
        if (L.flags & 4) continue;
        bool updated = false;
        for (auto& c : g_cellLights) {
            const float dx = c.pos[0] - L.pos[0], dy = c.pos[1] - L.pos[1], dz = c.pos[2] - L.pos[2];
            if (dx * dx + dy * dy + dz * dz < 28.0f * 28.0f) { c = L; updated = true; break; }
        }
        if (!updated && g_cellLights.size() < kMaxLights) g_cellLights.push_back(L);
    }
    for (const auto& c : g_cellLights) {
        if (s->lights.size() >= kMaxLights) break;
        bool present = false;
        for (const auto& L : s->lights) {
            if (L.flags & 4) continue;
            const float dx = c.pos[0] - L.pos[0], dy = c.pos[1] - L.pos[1], dz = c.pos[2] - L.pos[2];
            if (dx * dx + dy * dy + dz * dz < 28.0f * 28.0f) { present = true; break; }
        }
        if (!present) {
            s->lights.push_back(c);
            s->names.emplace_back("world_cached");
        }
    }
}

}  // namespace

void LiveStateInit(const Image& img, const std::string& outDir, bool exportEmitters) {
    g_base = img.base; g_out = outDir; g_exportEmitters = exportEmitters;
    kShaderState = Addr("BSShaderManager::State::GetSingleton"); kGraphicsState = Addr("BSGraphics::State::GetSingleton");
}

void LiveStateExportEmitters(bool on) { g_exportEmitters = on; }

void LiveStateOnPresent() {
    if (!g_base) return;
    ++g_frame;
    Snapshot s;
    s.lights.reserve(64);
    ViewOnPresent();
    EmittersOnPresent();
    s.ok = Read(&s);
    if (s.ok) {
        SyncCellLights(&s);
        if (g_exportEmitters) AddEmitters(&s);
    }
    s.frame = g_frame;
    if (g_every && g_frame % g_every == 0) Append(Json(s, false));
    std::lock_guard<std::mutex> g(g_m);
    g_snap = std::move(s);
}

std::string LiveStateCommand(const std::string& op, const std::string& arg) {
    if (op == "live") {
        g_every = uint32_t(std::strtoul(arg.c_str(), nullptr, 10));
        return "{\"cmd\":\"live\",\"every\":" + std::to_string(g_every) + "}";
    }
    std::lock_guard<std::mutex> g(g_m);
    return Json(g_snap, true);
}

}  // namespace raw::rt

extern "C" __declspec(dllexport) uint32_t RAW_EngineLights(raw::rt::EngineLight* out, uint32_t max, uint64_t* frame) {
    std::lock_guard<std::mutex> g(raw::rt::g_m);
    const auto& s = raw::rt::g_snap;
    const uint32_t n = uint32_t(s.lights.size());
    if (out) std::memcpy(out, s.lights.data(), sizeof(raw::rt::EngineLight) * std::min(n, max));
    if (frame) *frame = s.frame;
    return n;
}
