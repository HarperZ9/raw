#pragma once
// rt_flattened_tree.h: Zero-Drift Direct entry.local (+0x00) & World-Space Topological BSFlattenedBoneTree Solver (v5.1).
// Reads Havok's unmutated entry.local (+0x00 rot, +0x24 trans, +0x30 scale) directly each frame so high-FPS (120-240 Hz)
// rendering NEVER feeds mutated entry.world (+0x34) back into subsequent frames. Applies world-frame Rodrigues soft-body,
// C2 quintic directional dodge-roll/sidestep, and skeletal-only hitstop dilation. Original work, MIT. Zero em/en dashes.

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#ifndef RAW_SIM_PURE_TEST
#include <windows.h>
#endif

#include "rt_fbt_topological_fk.h"
#ifndef RAW_SIM_PURE_TEST
#include "RawAnimGraph.h"
#include "RawApexV50LockOnLocoAndRilss8.h"
#include "RawApexV60CombatAndHudDirector.h"
#include "RawApexV70WeaponTrailAndArcs.h"
#endif

namespace raw::rt {

namespace fbt17104 {
inline constexpr uint32_t kVtableFbt        = 0x1A492B8u;
inline constexpr uint32_t kRvaFbtGetByName  = 0x0EF4DA0u;
inline constexpr uint32_t kRvaNiNodeGetByNm = 0x0EE23A0u;
inline constexpr uint32_t kRvaCenterOnCell  = 0x0742DF0u;
inline constexpr uint32_t kOffNumTransforms = 0x128u;
inline constexpr uint32_t kOffTransformsPtr = 0x130u;
inline constexpr uint32_t kEntryStride      = 0x80u;
inline constexpr uint32_t kOffLocalRot      = 0x00u;
inline constexpr uint32_t kOffLocalTrans    = 0x24u;
inline constexpr uint32_t kOffLocalScale    = 0x30u;
inline constexpr uint32_t kOffWorldRot      = 0x34u;
inline constexpr uint32_t kOffWorldTrans    = 0x58u;
inline constexpr uint32_t kOffWorldScale    = 0x64u;
inline constexpr uint32_t kOffParentIdx     = 0x68u;
inline constexpr uint32_t kOffAttachedNode  = 0x70u;
inline constexpr uint32_t kOffBoneName      = 0x78u;
} // namespace fbt17104

inline bool ClassifyFbtSoftBone(const char* name, TissueKind* outKind) noexcept {
    if (ClassifySoftBone(name, outKind)) return true;
    if (!name || !outKind) return false;
    for (const char* p = name; *p; ++p) {
        if ((p[0]|32)=='s' && (p[1]|32)=='k' && (p[2]|32)=='i' && (p[3]|32)=='r') { *outKind = TissueKind::Cloak; return true; }
    }
    return false;
}

#ifndef RAW_SIM_PURE_TEST
inline bool SehExecCenterOnCell(const uint8_t* modBase, const char* cellEdid) noexcept {
    if (!modBase || !cellEdid || !*cellEdid) return false;
    __try {
        void* pc = *reinterpret_cast<void* const*>(modBase + ce17104::kRvaPlayerSingleton);
        const uintptr_t pv = reinterpret_cast<uintptr_t>(pc);
        if (pv < 0x10000ull || pv >= 0x00007FFFFFFFFFFFull) return false;
        return reinterpret_cast<bool(__fastcall*)(void*, const char*, void*)>(const_cast<uint8_t*>(modBase + fbt17104::kRvaCenterOnCell))(pc, cellEdid, nullptr);
    } __except (1) { return false; }
}

inline bool PollLiveCocFile(const uint8_t* modBase, uint32_t frameNo) noexcept {
    if (!modBase || (frameNo % 20u) != 0u) return false;
    char exePath[260]{};
    if (GetModuleFileNameA(nullptr, exePath, 260) == 0) return false;
    char* slash = std::strrchr(exePath, '\\');
    if (!slash) return false;
    slash[1] = '\0';
    char reqPath[300]{}, donePath[300]{}, cellBuf[128]{};
    std::snprintf(reqPath, sizeof(reqPath), "%sraw_engine_out\\raw_coc.txt", exePath);
    FILE* f = nullptr;
    if (fopen_s(&f, reqPath, "rb") != 0 || !f) return false;
    const size_t n = std::fread(cellBuf, 1, sizeof(cellBuf) - 1, f);
    std::fclose(f); DeleteFileA(reqPath);
    size_t s = 0, e = n;
    while (s < n && static_cast<unsigned char>(cellBuf[s]) <= 32u) ++s;
    while (e > s && static_cast<unsigned char>(cellBuf[e - 1]) <= 32u) --e;
    cellBuf[e] = '\0';
    const bool ok = (e > s) && SehExecCenterOnCell(modBase, cellBuf + s);
    std::snprintf(donePath, sizeof(donePath), "%sraw_engine_out\\raw_coc_done.txt", exePath);
    if (fopen_s(&f, donePath, "wb") == 0 && f) { std::fprintf(f, "%s:%s\n", ok ? "ok" : "fail", cellBuf + s); std::fclose(f); }
    return ok;
}
#endif

template <typename ReadFn>
inline uint8_t* FindActorFlattenedBoneTree(const uint8_t* modBase, uint8_t* node, ReadFn&& sehRead, int depth = 0) noexcept {
    if (!modBase || !node || depth > 4) return nullptr;
    const uintptr_t baseAddr = reinterpret_cast<uintptr_t>(modBase);
    uintptr_t vt = 0, slot2A = 0;
    if (!sehRead(node, &vt, 8) || vt < baseAddr || vt >= baseAddr + 0x4000000ull) return nullptr;
    if (vt == baseAddr + fbt17104::kVtableFbt) return node;
    if (!sehRead(reinterpret_cast<const void*>(vt + 0x150u), &slot2A, 8)) return nullptr;
    if (slot2A == baseAddr + fbt17104::kRvaFbtGetByName) return node;
    if (slot2A != baseAddr + fbt17104::kRvaNiNodeGetByNm) return nullptr;
    uint8_t* const* ch = nullptr; uint16_t cap = 0, freeSz = 0;
    if (!sehRead(node + ce17104::kOffNiNodeChildrenData, &ch, 8) ||
        !sehRead(node + ce17104::kOffNiNodeChildrenCap, &cap, 2) ||
        !sehRead(node + ce17104::kOffNiNodeChildrenFreeSize, &freeSz, 2)) return nullptr;
    const uint16_t capClean = static_cast<uint16_t>(cap & 0x7FFFu);
    if (!ch || freeSz == 0 || freeSz > capClean || freeSz > 128u) return nullptr;
    for (uint16_t i = 0; i < freeSz; ++i) {
        uint8_t* c = nullptr;
        if (!sehRead(ch + i, &c, 8) || !c) continue;
        const uintptr_t cv = reinterpret_cast<uintptr_t>(c);
        if (cv < 0x10000ull || cv >= 0x00007FFFFFFFFFFFull || (cv & 7ull) != 0ull) continue;
        if (uint8_t* hit = FindActorFlattenedBoneTree(modBase, c, sehRead, depth + 1)) return hit;
    }
    return nullptr;
}

template <typename ReadFn, typename ReadStrFn>
inline void ProbeWeaponNodeMaterial(uint8_t* weapEnt, ReadFn&& sehRead, ReadStrFn&& sehStr,
                                    WeaponMaterialKind& ioMat, WeaponClassKind& ioCls) noexcept {
    uint8_t* att = nullptr;
    if (!weapEnt || !sehRead(weapEnt + fbt17104::kOffAttachedNode, &att, 8) || !att) return;
    uint8_t* const* ch = nullptr; uint16_t freeSz = 0;
    if (!sehRead(att + ce17104::kOffNiNodeChildrenData, &ch, 8) ||
        !sehRead(att + ce17104::kOffNiNodeChildrenFreeSize, &freeSz, 2) || !ch || freeSz == 0 || freeSz > 16u) return;
    for (uint16_t i = 0; i < freeSz; ++i) {
        uint8_t* c = nullptr; const char* np = nullptr; char nbuf[96]{};
        if (sehRead(ch + i, &c, 8) && c && sehRead(c + ce17104::kOffNiName, &np, 8) && sehStr(np, nbuf, sizeof(nbuf)))
            ParseWeaponNameForPhysics(nbuf, ioMat, ioCls);
    }
}

} // namespace raw::rt
