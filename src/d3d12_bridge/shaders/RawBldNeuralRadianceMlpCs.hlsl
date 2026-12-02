// RawBldNeuralRadianceMlpCs.hlsl: Sovereign v2.4 SM 6.9/6.10 WaveMatch SER Coherence
// + dot4add_i8packed Cooperative-Vector 4x4 + Cross-Cascade 2-Bounce Online E8 MLP.
#include "LightingCommon.hlsli"

RWStructuredBuffer<uint4> BldE8RadianceCache : register(u1);
RWStructuredBuffer<uint4> BldMlpWeightBank   : register(u2);
static const uint kBldTotalCells = 12288u;
static const int64_t kBiasOffsetQ16 = int64_t(65536);

int64_t bld_clamp_q16(int64_t v, int64_t lo, int64_t hi) {
    return (v < lo) ? lo : ((v > hi) ? hi : v);
}

int64_t bld_rational_silu_q16(int64_t x) {
    const int64_t ax = (x < 0) ? (0 - x) : x;
    const int64_t sig_q16 = int64_t(32768) + ((x * int64_t(32768)) / (int64_t(65536) + ax));
    return (x * sig_q16) / int64_t(65536);
}

int64_t bld_e8_cascade_hash_q16(int64_t casc, int64_t wx, int64_t wy, int64_t wz, int64_t nx) {
    const int64_t salt = (casc + 1) * int64_t(40503);
    const int64_t h0 = ((wx + salt) * int64_t(73856093)) + ((wy - salt) * int64_t(19349663))
                     + ((wz + casc * int64_t(12289)) * int64_t(83492791)) + (nx * int64_t(uint(2654435761u)));
    const int64_t h1 = (h0 < 0) ? (0 - h0) : h0;
    return h1 % int64_t(65536);
}

uint bldSerCoherenceKey(uint casc, float nz, float lumaPrior, bool isExt) {
    const uint nBit = (nz >= 0.55f) ? 4u : 0u;
    const uint lBit = (lumaPrior >= 0.35f) ? 8u : 0u;
    const uint eBit = isExt ? 16u : 0u;
    return (casc & 3u) | nBit | lBit | eBit;
}

uint packS8x4(int a, int b, int c, int d) {
    const uint ua = uint(clamp(a, -127, 127)) & 0xFFu;
    const uint ub = uint(clamp(b, -127, 127)) & 0xFFu;
    const uint uc = uint(clamp(c, -127, 127)) & 0xFFu;
    const uint ud = uint(clamp(d, -127, 127)) & 0xFFu;
    return ua | (ub << 8u) | (uc << 16u) | (ud << 24u);
}

int64_t bldCoopVecHiddenQ16(int64_t posQ, int64_t nrmQ, int64_t rghQ, int64_t priQ, int64_t w0Q) {
    const int x0 = int(bld_clamp_q16(posQ >> 9, -127, 127));
    const int x1 = int(bld_clamp_q16(nrmQ >> 9, -127, 127));
    const int x2 = int(bld_clamp_q16(rghQ >> 9, -127, 127));
    const int x3 = int(bld_clamp_q16(priQ >> 9, -127, 127));
    const int k0 = int(bld_clamp_q16(w0Q >> 10, -127, 127));
    const uint pX = packS8x4(x0, x1, x2, x3);
    const uint pW = packS8x4(k0, 64, -32, 72);
    const int dot4 = dot4add_i8packed(pX, pW, 0);
    const int64_t h0 = max(int64_t(dot4) * int64_t(8), int64_t(0));
    return bld_rational_silu_q16(((h0 * int64_t(52428)) + (priQ * int64_t(45875))) / int64_t(65536));
}

int64_t bldEvalCoopVecMlpQ16(int64_t posQ, int64_t nrmQ, int64_t rghQ, int64_t priQ, int64_t w0Q, int64_t w1Q, int64_t bQ) {
    const int64_t w0s = bld_clamp_q16(w0Q, 8192, int64_t(114688));
    const int64_t w1s = bld_clamp_q16(w1Q, 4096, int64_t(98304));
    const int64_t bs  = bld_clamp_q16(bQ, int64_t(-24576), int64_t(24576));
    const int64_t h1  = bldCoopVecHiddenQ16(posQ, nrmQ, rghQ, priQ, w0s);
    return bld_clamp_q16(((h1 * w1s) / int64_t(65536)) + priQ + bs, 0, int64_t(262144));
}

int64_t bldTrainWeightStepQ16(int64_t wCur, int64_t feat, int64_t err, int64_t lr, int64_t wPrior) {
    const int64_t eHuber = bld_clamp_q16(err, int64_t(-32768), int64_t(32768));
    const int64_t grad = (eHuber * bld_clamp_q16(feat, int64_t(-65536), int64_t(65536))) / int64_t(65536);
    const int64_t delta = (grad * bld_clamp_q16(lr, 256, int64_t(16384))) / int64_t(65536);
    return bld_clamp_q16(wCur + delta + ((wPrior - wCur) / 64), 4096, int64_t(114688));
}

float bldCascadeCellSize(uint casc) {
    return (casc == 0u) ? 48.0f : ((casc == 1u) ? 192.0f : 768.0f);
}

int64_t toQ16(float v) {
    return int64_t((isfinite(v) ? clamp(v, -16384.0f, 16384.0f) : 0.0f) * 65536.0f);
}

float3 fetchParentCascadeBounce(uint casc, float3 worldAbs) {
    if (casc >= 2u) { return max(ambient[2].rgb, 0.035f.xxx) * 0.45f; }
    const uint pCasc = casc + 1u;
    const float cs = bldCascadeCellSize(pCasc);
    const int3 cn = int3(floor(worldAbs / cs)) - int3(floor(camPosW.xyz / cs)) + int3(8, 8, 8);
    if (any(cn < 0) || any(cn > 15)) { return max(ambient[2].rgb, 0.035f.xxx) * 0.45f; }
    const uint4 pk = BldE8RadianceCache[(pCasc << 12u) | uint(cn.x) | (uint(cn.y) << 4u) | (uint(cn.z) << 8u)];
    if (pk.x == 0u && pk.y == 0u && pk.z == 0u) { return max(ambient[2].rgb, 0.035f.xxx) * 0.45f; }
    return min(float3(float(pk.x), float(pk.y), float(pk.z)) / 65536.0f, 3.2f.xxx);
}

float3 gatherSerMultiBounceTeacher(float3 cellRel, float3 worldAbs, float3 upN, float3 prevRad, uint casc, uint serKey, out uint serPeersOut) {
    const bool isExt = (sunColour.w > 0.5f);
    float3 teacher = max(ambient[2].rgb, float3(0.035f, 0.032f, 0.028f)) * (isExt ? 0.58f : 0.82f);
    if (sunDir.w > 0.5f && isExt) {
        teacher += max(sunColour.rgb, 0.0f.xxx) * saturate(dot(upN, normalize(sunDir.xyz)) * 0.65f + 0.35f) * 0.36f;
    }
    const uint lCount = min(flags.y, (casc == 0u) ? 16u : ((casc == 1u) ? 12u : 8u));
    const float cascReach = (casc == 0u) ? 1.0f : ((casc == 1u) ? 1.35f : 2.10f);
    [loop] for (uint li = 0u; li < lCount; ++li) {
        const float4 lp = lightPosR[li];
        const float3 lv = lp.xyz - cellRel;
        const float r2 = max(lp.w * cascReach, 1.0f) * max(lp.w * cascReach, 1.0f);
        const float d2 = dot(lv, lv);
        if (d2 < r2) { teacher += max(lightColS[li].rgb, 0.0f.xxx) * (pow(1.0f - d2 / r2, 2.0f) * 0.50f); }
    }
    // Cross-cascade 2nd bounce (Cascade 2 -> Cascade 1 -> Cascade 0) + SM 6.9 WaveMatch SER coherent partition reduction
    const float3 parentBounce = fetchParentCascadeBounce(casc, worldAbs);
    float3 cohBounce = prevRad;
    serPeersOut = 1u;
#if defined(__SHADER_TARGET_MAJOR) && (__SHADER_TARGET_MAJOR > 6 || (__SHADER_TARGET_MAJOR == 6 && __SHADER_TARGET_MINOR >= 9))
    const uint4 cohMask = WaveMatch(serKey);
    const uint peerCnt = countbits(cohMask.x) + countbits(cohMask.y) + countbits(cohMask.z) + countbits(cohMask.w);
    serPeersOut = max(peerCnt, 1u);
    if (WaveGetLaneCount() >= 4u) {
        const float3 waveAvg = WaveActiveSum(prevRad) / float(max(WaveGetLaneCount(), 1u));
        cohBounce = lerp(prevRad, waveAvg, saturate(float(peerCnt) / float(max(WaveGetLaneCount(), 1u))) * 0.55f);
    }
#else
    if (WaveGetLaneCount() >= 4u) {
        cohBounce = WaveActiveSum(prevRad) / float(max(WaveGetLaneCount(), 1u));
        serPeersOut = WaveGetLaneCount() >> 1u;
    }
#endif
    teacher += clamp(cohBounce * 0.18f + parentBounce * 0.16f, 0.0f.xxx, 2.6f.xxx);
    return clamp(teacher, 0.0f.xxx, 3.8f.xxx);
}

[numthreads(64, 1, 1)]
void cs_bld_radiance_cache(uint3 dtid : SV_DispatchThreadID) {
    const uint idx = dtid.x;
    if (idx >= kBldTotalCells) { return; }
    const uint casc = idx >> 12u, cIdx = idx & 4095u;
    const float cs = bldCascadeCellSize(casc);
    const int3 loc = int3(int(cIdx & 15u) - 8, int((cIdx >> 4u) & 15u) - 8, int((cIdx >> 8u) & 15u) - 8);
    const int3 wCell = int3(floor(camPosW.xyz / cs)) + loc;
    const float3 worldAbs = (float3(wCell) + 0.5f) * cs;
    const float3 cellRel = worldAbs - camPosW.xyz;
    const float3 upN = normalize(float3(0.18f * float(loc.x), 0.18f * float(loc.y), 1.0f));
    const int64_t nQ = toQ16(saturate(upN.z * 0.5f + 0.5f));
    const int64_t featQ = bld_e8_cascade_hash_q16(int64_t(casc), int64_t(wCell.x) * 1024, int64_t(wCell.y) * 1024, int64_t(wCell.z) * 1024, nQ);
    const uint cellHash16 = uint(featQ & int64_t(65535));
    const uint4 prevPk = BldE8RadianceCache[idx];
    const bool validHist = ((prevPk.w & 0xFFFFu) == cellHash16) && (prevPk.x <= 262144u) && (prevPk.x > 0u || prevPk.y > 0u || prevPk.z > 0u);
    const float3 prevRad = validHist ? (float3(float(prevPk.x), float(prevPk.y), float(prevPk.z)) / 65536.0f) : max(ambient[2].rgb, 0.04f.xxx);
    const uint4 wPk = BldMlpWeightBank[idx];
    int64_t w0Q = validHist ? int64_t(clamp(wPk.x, 8192u, 114688u)) : int64_t(49152);
    int64_t w1Q = validHist ? int64_t(clamp(wPk.y, 4096u, 98304u))  : int64_t(26214);
    int64_t b0Q = validHist ? (int64_t(clamp(wPk.z, 40960u, 90112u)) - kBiasOffsetQ16) : int64_t(0);
    const uint stepCnt = validHist ? min((wPk.w & 0xFFFFu) + 1u, 65535u) : 1u;
    const int64_t prevErrQ = validHist ? int64_t((wPk.w >> 16u) & 0xFFFFu) : int64_t(16384);

    const uint serKey = bldSerCoherenceKey(casc, upN.z, dot(prevRad, float3(0.2126f, 0.7152f, 0.0722f)), sunColour.w > 0.5f);
    uint serPeers = 1u;
    const float3 teacher = gatherSerMultiBounceTeacher(cellRel, worldAbs, upN, prevRad, casc, serKey, serPeers);
    const float3 prior = teacher * 0.78f;
    const int64_t rghQ = int64_t(29491);
    int64_t rQ = bldEvalCoopVecMlpQ16(featQ, nQ, rghQ, toQ16(prior.r), w0Q, w1Q, b0Q);
    int64_t gQ = bldEvalCoopVecMlpQ16(featQ, nQ, rghQ, toQ16(prior.g), w0Q, w1Q, b0Q);
    int64_t bQ = bldEvalCoopVecMlpQ16(featQ, nQ, rghQ, toQ16(prior.b), w0Q, w1Q, b0Q);
    const int64_t lumaPredQ = (rQ * 13933 + gQ * 46871 + bQ * 4732) / 65536;
    const int64_t errQ = toQ16(dot(teacher, float3(0.2126f, 0.7152f, 0.0722f))) - lumaPredQ;
    const int64_t lrQ = (stepCnt < 16u) ? int64_t(6144) : int64_t(2560);
    w0Q = bldTrainWeightStepQ16(w0Q, featQ, errQ, lrQ, int64_t(49152));
    w1Q = bldTrainWeightStepQ16(w1Q, nQ, errQ, lrQ, int64_t(26214));
    b0Q = bld_clamp_q16(b0Q + ((bld_clamp_q16(errQ, -32768, 32768) * 2048) / 65536) - (b0Q / 64), -24576, 24576);
    rQ = bldEvalCoopVecMlpQ16(featQ, nQ, rghQ, toQ16(prior.r), w0Q, w1Q, b0Q);
    gQ = bldEvalCoopVecMlpQ16(featQ, nQ, rghQ, toQ16(prior.g), w0Q, w1Q, b0Q);
    bQ = bldEvalCoopVecMlpQ16(featQ, nQ, rghQ, toQ16(prior.b), w0Q, w1Q, b0Q);
    if (validHist) {
        rQ = (int64_t(prevPk.x) * 49152 + rQ * 16384) / 65536;
        gQ = (int64_t(prevPk.y) * 49152 + gQ * 16384) / 65536;
        bQ = (int64_t(prevPk.z) * 49152 + bQ * 16384) / 65536;
    }
    const int64_t absErrQ = (errQ < 0) ? (0 - errQ) : errQ;
    const uint emaErrU16 = uint(bld_clamp_q16((prevErrQ * 52428 + absErrQ * 13108) / 65536, 0, 65535));
    BldMlpWeightBank[idx] = uint4(uint(w0Q), uint(w1Q), uint(b0Q + kBiasOffsetQ16), (stepCnt & 0xFFFFu) | (emaErrU16 << 16u));
    const uint convU8 = uint(clamp(255 - int(emaErrU16 >> 7u), 0, 255));
    const uint serCohU8 = uint(clamp(int(serPeers * 8u) + int(serKey * 3u), 0, 255));
    BldE8RadianceCache[idx] = uint4(
        uint(bld_clamp_q16(rQ, 0, 262144)), uint(bld_clamp_q16(gQ, 0, 262144)), uint(bld_clamp_q16(bQ, 0, 262144)),
        cellHash16 | (convU8 << 16u) | (serCohU8 << 24u));
}
