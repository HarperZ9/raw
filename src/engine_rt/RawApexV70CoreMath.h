#pragma once
// RawApexV70CoreMath.h: Bit-exact 0-ULP C++23 parity for raw_apex_v70_fdn8_trails_4k.bld.
// Covers Chladni Euler-Bernoulli modal steel frequencies, poise-break sub-harmonic pitch drop,
// Woodworth spherical-head ITD & contralateral head-shadow ILD, Hadamard-8 FDN decay,
// 3D Catmull-Rom blade spline interpolation, and Wien blackbody / frost elemental arc physics.
// Original work, MIT. Zero UTF-8 em/en dashes.

#include <cstdint>

namespace raw::v70 {

enum class WeaponArcElementV70 : int32_t {
    TemperedSteel = 0,
    BlackbodyFire = 1,
    CrystallineFrost = 2,
    AetherialShock = 3
};

inline int64_t ClampI64(int64_t v, int64_t lo, int64_t hi) noexcept {
    return v < lo ? lo : (v > hi ? hi : v);
}

inline int64_t AbsI64(int64_t v) noexcept {
    return v < 0ll ? -v : v;
}

inline int64_t EvalChladniModeFreqHz(int64_t f1Hz, int64_t modeIdx) noexcept {
    const int64_t fBase = ClampI64(f1Hz, 180ll, 2600ll);
    const int64_t ratioMilli = (modeIdx <= 0ll) ? 1000ll
                             : (modeIdx == 1ll) ? 2756ll
                             : (modeIdx == 2ll) ? 5404ll
                             : (modeIdx == 3ll) ? 8933ll
                             : (modeIdx == 4ll) ? 13344ll : 18637ll;
    return ClampI64((fBase * ratioMilli) / 1000ll, 180ll, 21500ll);
}

inline int64_t EvalPoiseShatterSubHz(int64_t postureQ16, int64_t broken) noexcept {
    if (broken != 0ll) return 36ll;
    const int64_t pClamped = ClampI64(postureQ16, 0ll, 65536ll);
    const int64_t dropHz = (pClamped * 88ll) / 65536ll;
    return ClampI64(144ll - dropHz, 52ll, 144ll);
}

inline int64_t EvalWoodworthItdSamples(int64_t azRadQ16, int64_t sinAzQ16, int64_t sampleRate) noexcept {
    const int64_t sumQ16 = ClampI64(azRadQ16 + sinAzQ16, -168662ll, 168662ll);
    const int64_t srClamped = ClampI64(sampleRate, 24000ll, 96000ll);
    const int64_t num = ((sumQ16 * 875ll) / 3430ll) * srClamped;
    return ClampI64(num / 65536000ll, -42ll, 42ll);
}

inline int64_t EvalHeadShadowIldQ16(int64_t sinAzQ16, int64_t earSign) noexcept {
    const int64_t towardQ16 = ClampI64(sinAzQ16, -65536ll, 65536ll) * earSign;
    if (towardQ16 >= 0ll) {
        return ClampI64(65536ll + (towardQ16 * 9830ll) / 65536ll, 65536ll, 75366ll);
    }
    const int64_t contraQ16 = -towardQ16;
    return ClampI64(65536ll - (contraQ16 * 43253ll) / 65536ll, 22283ll, 65536ll);
}

inline int64_t StepFdn8HadamardL1Q16(int64_t x0Q16, int64_t dampQ16, int64_t steps) noexcept {
    int64_t s0 = x0Q16, s1 = 0, s2 = 0, s3 = 0, s4 = 0, s5 = 0, s6 = 0, s7 = 0;
    const int64_t dSafe = ClampI64(dampQ16, 16384ll, 64880ll);
    const int64_t nSteps = ClampI64(steps, 1ll, 32ll);
    for (int64_t it = 0ll; it < nSteps; ++it) {
        const int64_t a0 = s0 + s1, a1 = s0 - s1, a2 = s2 + s3, a3 = s2 - s3;
        const int64_t a4 = s4 + s5, a5 = s4 - s5, a6 = s6 + s7, a7 = s6 - s7;
        const int64_t b0 = a0 + a2, b1 = a1 + a3, b2 = a0 - a2, b3 = a1 - a3;
        const int64_t b4 = a4 + a6, b5 = a5 + a7, b6 = a4 - a6, b7 = a5 - a7;
        s0 = (((b0 + b4) * 362ll) / 1024ll * dSafe) / 65536ll;
        s1 = (((b1 + b5) * 362ll) / 1024ll * dSafe) / 65536ll;
        s2 = (((b2 + b6) * 362ll) / 1024ll * dSafe) / 65536ll;
        s3 = (((b3 + b7) * 362ll) / 1024ll * dSafe) / 65536ll;
        s4 = (((b0 - b4) * 362ll) / 1024ll * dSafe) / 65536ll;
        s5 = (((b1 - b5) * 362ll) / 1024ll * dSafe) / 65536ll;
        s6 = (((b2 - b6) * 362ll) / 1024ll * dSafe) / 65536ll;
        s7 = (((b3 - b7) * 362ll) / 1024ll * dSafe) / 65536ll;
    }
    return AbsI64(s0) + AbsI64(s1) + AbsI64(s2) + AbsI64(s3) + AbsI64(s4) + AbsI64(s5) + AbsI64(s6) + AbsI64(s7);
}

inline int64_t EvalCatmullRomQ16(int64_t p0, int64_t p1, int64_t p2, int64_t p3, int64_t tQ16) noexcept {
    const int64_t t = ClampI64(tQ16, 0ll, 65536ll);
    const int64_t t2 = (t * t) / 65536ll;
    const int64_t t3 = (t2 * t) / 65536ll;
    const int64_t c0 = 2ll * p1;
    const int64_t c1 = p2 - p0;
    const int64_t c2 = 2ll * p0 - 5ll * p1 + 4ll * p2 - p3;
    const int64_t c3 = -p0 + 3ll * p1 - 3ll * p2 + p3;
    return (c0 * 65536ll + c1 * t + c2 * t2 + c3 * t3) / 131072ll;
}

inline int64_t EvalElementalArcTempK(int64_t elemKind, int64_t uAgeQ16, int64_t omegaQ16) noexcept {
    const int64_t u = ClampI64(uAgeQ16, 0ll, 65536ll);
    const int64_t omBoost = ClampI64(omegaQ16 / 2048ll, 0ll, 520ll);
    if (elemKind == 1ll) {
        const int64_t cool = (u * 2280ll) / 65536ll;
        return ClampI64(3460ll + omBoost - cool, 1120ll, 3980ll);
    }
    if (elemKind == 2ll) {
        return ClampI64(9400ll + omBoost - (u * 1800ll) / 65536ll, 7200ll, 10200ll);
    }
    return ClampI64(5600ll + omBoost - (u * 1200ll) / 65536ll, 4000ll, 6500ll);
}

template <typename CheckFn>
inline void RunApexV70CoreRuntimeChecks(CheckFn&& Check) {
    Check(EvalChladniModeFreqHz(760ll, 0ll) == 760ll && EvalChladniModeFreqHz(760ll, 3ll) == 6789ll,
          "apex70_bld_chladni_inharmonic_steel_dispersion");
    Check(EvalChladniModeFreqHz(1420ll, 2ll) > EvalChladniModeFreqHz(460ll, 2ll),
          "apex70_bld_dagger_higher_pitch_than_greatsword");
    Check(EvalPoiseShatterSubHz(0ll, 0ll) == 144ll && EvalPoiseShatterSubHz(65536ll, 0ll) == 56ll &&
          EvalPoiseShatterSubHz(65536ll, 1ll) == 36ll,
          "apex70_bld_poise_shatter_sub_drop_monotonic");
    Check(EvalWoodworthItdSamples(68500ll, 56755ll, 48000ll) == -EvalWoodworthItdSamples(-68500ll, -56755ll, 48000ll) &&
          EvalWoodworthItdSamples(68500ll, 56755ll, 48000ll) > 15ll,
          "apex70_bld_woodworth_itd_antisymmetric_and_bounded");
    Check(EvalHeadShadowIldQ16(56755ll, 1ll) > EvalHeadShadowIldQ16(56755ll, -1ll),
          "apex70_bld_spherical_head_shadow_ild_ipsilateral_gt_contra");
    Check(StepFdn8HadamardL1Q16(65536ll, 62259ll, 8ll) > StepFdn8HadamardL1Q16(65536ll, 45875ll, 8ll),
          "apex70_bld_fdn8_crypt_vault_longer_tail_than_open_air");
    Check(StepFdn8HadamardL1Q16(65536ll, 62259ll, 32ll) < StepFdn8HadamardL1Q16(65536ll, 62259ll, 4ll),
          "apex70_bld_fdn8_passive_stability_32_steps");
    Check(EvalCatmullRomQ16(0ll, 65536ll, 131072ll, 196608ll, 0ll) == 65536ll &&
          EvalCatmullRomQ16(0ll, 65536ll, 131072ll, 196608ll, 65536ll) == 131072ll &&
          EvalCatmullRomQ16(0ll, 65536ll, 131072ll, 196608ll, 32768ll) == 98304ll,
          "apex70_bld_catmull_rom_exact_endpoints_and_linear_midpoint");
    Check(EvalElementalArcTempK(1ll, 0ll, 786432ll) > 3600ll &&
          EvalElementalArcTempK(1ll, 65536ll, 786432ll) < 1600ll,
          "apex70_bld_fire_arc_wien_cooling_along_trail");
    Check(EvalElementalArcTempK(2ll, 16384ll, 655360ll) > 8500ll,
          "apex70_bld_frost_arc_supercooled_chromaticity_band");
}

} // namespace raw::v70
