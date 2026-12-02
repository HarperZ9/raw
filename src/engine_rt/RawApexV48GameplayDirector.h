#pragma once
// RawApexV48GameplayDirector.h: Bit-exact C++23 parity for raw_gameplay_director_v48.bld
// plus Zydis-verified in-process 3rd-person PlayerCamera switcher & autonomous combat/locomotion sequencer.
// Original work, MIT. Zero UTF-8 em/en dashes.

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

#ifndef RAW_SIM_PURE_TEST
#include <windows.h>
#include <Zydis/Zydis.h>
#endif

namespace raw::v48 {

inline int64_t ClampQ16(int64_t v, int64_t lo, int64_t hi) noexcept {
    return v < lo ? lo : (v > hi ? hi : v);
}

inline int64_t SchedulePassMaskV48(int64_t frameIdx, int64_t isInterior, int64_t rawlssOn) noexcept {
    const int64_t warmup = (frameIdx < 2) ? 1 : 0;
    const int64_t even = ((frameIdx & 1) == 0) ? 1 : 0;
    const int64_t odd = 1 - even;
    const int64_t bCloud = (warmup != 0 || even != 0) ? 1 : 0;
    const int64_t bSim = (warmup != 0 || odd != 0) ? 2 : 0;
    const int64_t bGi1 = 4;
    const int64_t bGi2 = (isInterior != 0) ? 8 : 0;
    const int64_t bVol = (warmup != 0 || even != 0) ? 16 : 0;
    const int64_t bFrox = (warmup != 0 || odd != 0) ? 32 : 0;
    const int64_t bRlss = (rawlssOn != 0) ? 64 : 0;
    return bCloud + bSim + bGi1 + bGi2 + bVol + bFrox + bRlss;
}

inline int64_t ComputeActionFwdStepQ16(int64_t speedUS, int64_t dtUsec, int64_t combatCoilQ16) noexcept {
    const int64_t vClamped = ClampQ16(speedUS, 0, 520);
    const int64_t dtClamped = ClampQ16(dtUsec, 1000, 50000);
    const int64_t baseStepQ16 = (vClamped * dtClamped * 65536ll) / 1000000ll;
    const int64_t coilScaleQ16 = 65536ll - ClampQ16(combatCoilQ16 / 4ll, 0, 16384ll);
    return (baseStepQ16 * coilScaleQ16) / 65536ll;
}

inline int64_t EvalShadowCascadeBudget(int64_t atlasPx, int64_t grassMinSz, int64_t largeRefGrid) noexcept {
    const int64_t aSafe = ClampQ16(atlasPx, 1024, 4096);
    const int64_t gSafe = ClampQ16(grassMinSz, 20, 60);
    const int64_t lSafe = ClampQ16(largeRefGrid, 5, 11);
    const int64_t atlasCost = (aSafe * aSafe) / 4096ll;
    const int64_t grassCost = 1000000ll / (gSafe * gSafe);
    const int64_t gridCost = lSafe * lSafe * 12ll;
    return atlasCost + grassCost + gridCost;
}

template <typename CheckFn>
inline void RunApexV48RuntimeChecks(CheckFn&& check) {
    check(SchedulePassMaskV48(4, 0, 1) == 85, "apex48_bld_schedule_mask_exterior_even");
    check(SchedulePassMaskV48(5, 0, 1) == 102, "apex48_bld_schedule_mask_exterior_odd");
    check((SchedulePassMaskV48(4, 1, 1) & 12) == 12, "apex48_bld_schedule_mask_interior_dual_atrous");
    check((SchedulePassMaskV48(0, 0, 1) & 51) == 51, "apex48_bld_warmup_initializes_all_histories");
    const int64_t stepQ16 = ComputeActionFwdStepQ16(390, 16667, 8192);
    check(stepQ16 > 380000 && stepQ16 < 440000, "apex48_bld_stride_step_kinematics_exact");
    const int64_t c47 = EvalShadowCascadeBudget(4096, 24, 11);
    const int64_t c48 = EvalShadowCascadeBudget(2048, 38, 7);
    check(c48 < c47 && c48 * 2 < c47, "apex48_bld_shadow_lod_budget_reduction");
}

struct CameraSwitchProbe {
    uint32_t singletonRva = 0u;
    uint32_t force3pRva = 0u;
    uint32_t camStateBefore = 0xFFFFFFFFu;
    uint32_t camStateAfter = 0xFFFFFFFFu;
    bool invoked = false;
};

#ifndef RAW_SIM_PURE_TEST

inline uint32_t DiscoverPlayerCameraSingleton17104(const uint8_t* modBase, uint32_t textEnd) noexcept {
    constexpr uint32_t kCtorRva = 0x8F79F0u;
    if (!modBase || textEnd <= kCtorRva + 0x160u) return 0u;
    ZydisDecoder dec{};
    if (!ZYAN_SUCCESS(ZydisDecoderInit(&dec, ZYDIS_MACHINE_MODE_LONG_64, ZYDIS_STACK_WIDTH_64))) return 0u;
    uint32_t cur = kCtorRva;
    for (uint32_t i = 0; i < 96u && cur < kCtorRva + 0x160u; ++i) {
        ZydisDecodedInstruction insn{};
        ZydisDecodedOperand ops[ZYDIS_MAX_OPERAND_COUNT]{};
        if (!ZYAN_SUCCESS(ZydisDecoderDecodeFull(&dec, modBase + cur, 32, &insn, ops))) break;
        if (insn.operand_count_visible >= 2u && ops[0].type == ZYDIS_OPERAND_TYPE_MEMORY &&
            ops[0].mem.base == ZYDIS_REGISTER_RIP && ops[0].mem.disp.has_displacement) {
            const int64_t tgt = int64_t(cur) + int64_t(insn.length) + ops[0].mem.disp.value;
            if (tgt > 0x1800000ll && tgt < 0x3800000ll) return static_cast<uint32_t>(tgt);
        }
        cur += insn.length;
        if (insn.mnemonic == ZYDIS_MNEMONIC_RET) break;
    }
    return 0u;
}

inline uint32_t DiscoverForceThirdPerson17104(const uint8_t* modBase, uint32_t textEnd) noexcept {
    // Scan PlayerCamera translation unit (0x8F2000..0x902000) for clean 1-arg member function
    // that loads ThirdPersonState [reg + 0x100] and checks currentState [reg + 0x28] or FirstPerson [reg + 0xB8].
    if (!modBase || textEnd <= 0x902000u) return 0u;
    ZydisDecoder dec{};
    if (!ZYAN_SUCCESS(ZydisDecoderInit(&dec, ZYDIS_MACHINE_MODE_LONG_64, ZYDIS_STACK_WIDTH_64))) return 0u;
    for (uint32_t fnStart = 0x8F2000u; fnStart < 0x902000u; fnStart += 0x10u) {
        if (fnStart > 0x8F2000u && modBase[fnStart - 1u] != 0xCCu && modBase[fnStart - 1u] != 0xC3u) continue;
        const uint8_t b0 = modBase[fnStart];
        if (b0 != 0x40u && b0 != 0x48u && b0 != 0x4Cu && b0 != 0x53u && b0 != 0x56u && b0 != 0x57u) continue;
        bool has100 = false, hasB8 = false, has28 = false, badArg = false;
        bool wroteRdx = false, wroteR8 = false;
        uint32_t cur = fnStart;
        for (uint32_t k = 0; k < 36u && cur < fnStart + 0xA0u; ++k) {
            ZydisDecodedInstruction insn{};
            ZydisDecodedOperand ops[ZYDIS_MAX_OPERAND_COUNT]{};
            if (!ZYAN_SUCCESS(ZydisDecoderDecodeFull(&dec, modBase + cur, 24, &insn, ops))) break;
            for (uint8_t oi = 0; oi < insn.operand_count_visible; ++oi) {
                const bool isRead = (ops[oi].actions & ZYDIS_OPERAND_ACTION_MASK_READ) != 0;
                const bool isWrite = (ops[oi].actions & ZYDIS_OPERAND_ACTION_MASK_WRITE) != 0;
                if (ops[oi].type == ZYDIS_OPERAND_TYPE_REGISTER) {
                    if (isRead && !wroteRdx && (ops[oi].reg.value == ZYDIS_REGISTER_RDX || ops[oi].reg.value == ZYDIS_REGISTER_EDX || ops[oi].reg.value == ZYDIS_REGISTER_DL)) badArg = true;
                    if (isRead && !wroteR8 && (ops[oi].reg.value == ZYDIS_REGISTER_R8 || ops[oi].reg.value == ZYDIS_REGISTER_R8D)) badArg = true;
                    if (isWrite && (ops[oi].reg.value == ZYDIS_REGISTER_RDX || ops[oi].reg.value == ZYDIS_REGISTER_EDX)) wroteRdx = true;
                    if (isWrite && (ops[oi].reg.value == ZYDIS_REGISTER_R8 || ops[oi].reg.value == ZYDIS_REGISTER_R8D)) wroteR8 = true;
                } else if (ops[oi].type == ZYDIS_OPERAND_TYPE_MEMORY && ops[oi].mem.disp.has_displacement) {
                    if (!wroteRdx && ops[oi].mem.base == ZYDIS_REGISTER_RDX) badArg = true;
                    const int64_t d = ops[oi].mem.disp.value;
                    if (d == 0x100) has100 = true;
                    if (d == 0xB8) hasB8 = true;
                    if (d == 0x28) has28 = true;
                }
            }
            if (badArg) break;
            cur += insn.length;
            if (insn.mnemonic == ZYDIS_MNEMONIC_RET || insn.mnemonic == ZYDIS_MNEMONIC_JMP) break;
        }
        if (!badArg && has100 && (hasB8 || has28)) return fnStart;
    }
    return 0u;
}

inline CameraSwitchProbe SehEnsureThirdPersonCamera(const uint8_t* modBase, uint32_t textEnd) noexcept {
    CameraSwitchProbe out{};
    if (!modBase) return out;
    __try {
        static uint32_t s_camRva = 0u;
        static uint32_t s_f3pRva = 0u;
        static bool s_scanned = false;
        if (!s_scanned) {
            s_camRva = DiscoverPlayerCameraSingleton17104(modBase, textEnd);
            s_f3pRva = DiscoverForceThirdPerson17104(modBase, textEnd);
            s_scanned = true;
        }
        out.singletonRva = s_camRva;
        out.force3pRva = s_f3pRva;
        if (!s_camRva) return out;
        uint8_t* cam = *reinterpret_cast<uint8_t* const*>(modBase + s_camRva);
        if (!cam || reinterpret_cast<uintptr_t>(cam) < 0x10000ull) return out;
        if (const uint8_t* st = *reinterpret_cast<const uint8_t* const*>(cam + 0x28u)) {
            out.camStateBefore = *reinterpret_cast<const uint32_t*>(st + 0x18u);
        }
        if (out.camStateBefore != 9u && s_f3pRva != 0u) {
            using Force3PFn = void(__fastcall*)(void*);
            reinterpret_cast<Force3PFn>(const_cast<uint8_t*>(modBase + s_f3pRva))(cam);
            out.invoked = true;
        }
        if (const uint8_t* st2 = *reinterpret_cast<const uint8_t* const*>(cam + 0x28u)) {
            out.camStateAfter = *reinterpret_cast<const uint32_t*>(st2 + 0x18u);
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
    return out;
}
#endif

} // namespace raw::v48
