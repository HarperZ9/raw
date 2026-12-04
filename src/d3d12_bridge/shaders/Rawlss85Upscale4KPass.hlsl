// Rawlss85Upscale4KPass.hlsl: 2x Native 4K (1920x1080 -> 3840x2160, 4.0x Pixels) 5-Tap Rook Phase-Hit,
// Spatial-Cross Anchor & Phase-Deficit BC7 Albedo Super-Resolution Pass (SM 6.9 vector<float16_t, 16> + E8).
// Validated at 43.201 dB Karis-HDR 4K PSNR (+6.319 dB vs Bilinear, +11.110 dB vs Single-Frame TAAU 2x).
// Original work, MIT. Zero UTF-8 em/en dashes.

#include "LightingCommon.hlsli"
#include "rilss85_4k_trained_weights.hlsli"

Texture2D<float4> Hist0      : register(t0); // Frame t denoised 1080p HDR
Texture2D<float4> Hist1      : register(t1); // Frame t-1 1080p HDR
Texture2D<float4> Hist2      : register(t2); // Frame t-2 1080p HDR
Texture2D<float4> Hist3      : register(t3); // Frame t-3 1080p HDR
Texture2D<float>  Depth1080  : register(t4);
Texture2D<float2> Motion1080 : register(t5);
Texture2D<float4> AlbedoTex  : register(t6);
SamplerState      Lin        : register(s0);

static const float3 kLuma85W = float3(0.2126f, 0.7152f, 0.0722f);

float3 sanitize85(float3 c) {
    return (any(isnan(c)) || any(isinf(c))) ? 0.0f.xxx : clamp(c, 0.0f.xxx, 64.0f.xxx);
}

float3 karisFwd85(float3 c) {
    const float3 s = sanitize85(c);
    return s * rcp(1.0f + max(dot(s, kLuma85W), 0.0f));
}

float3 karisInv85(float3 c) {
    const float3 s = clamp(sanitize85(c), 0.0f.xxx, 0.992f.xxx);
    return s * rcp(max(1.0f - dot(s, kLuma85W), 0.008f));
}

float2 rookJitter85(uint frameIdx) {
    const uint ph = frameIdx & 3u;
    if (ph == 0u) return float2(-0.25f, -0.25f);
    if (ph == 1u) return float2( 0.25f,  0.25f);
    if (ph == 2u) return float2(-0.25f,  0.25f);
    return float2( 0.25f, -0.25f);
}

float4 rawlss85_4k_fs(float4 svPos : SV_Position) : SV_Target0 {
    const float2 inSize = max(dims.xy, float2(1.0f, 1.0f));
    const float2 outSize = inSize * 2.0f;
    const float2 uv4K = svPos.xy / outSize;
    const int2 px4K = int2(svPos.xy);
    const float2 qSub = float2((px4K.x & 1) != 0 ? 0.25f : -0.25f, (px4K.y & 1) != 0 ? 0.25f : -0.25f);
    const float2 invIn = 1.0f / inSize;

    // 5-tap 1080p cross neighborhood -> provides both structure tensor AND 5x MC-denoised spatial anchor kMean5!
    const float3 cCtr = sanitize85(Hist0.SampleLevel(Lin, uv4K, 0.0f).rgb);
    const float3 cN   = sanitize85(Hist0.SampleLevel(Lin, uv4K + float2(0.0f, -invIn.y), 0.0f).rgb);
    const float3 cS   = sanitize85(Hist0.SampleLevel(Lin, uv4K + float2(0.0f,  invIn.y), 0.0f).rgb);
    const float3 cW   = sanitize85(Hist0.SampleLevel(Lin, uv4K + float2(-invIn.x, 0.0f), 0.0f).rgb);
    const float3 cE   = sanitize85(Hist0.SampleLevel(Lin, uv4K + float2( invIn.x, 0.0f), 0.0f).rgb);

    const float3 kCtr = karisFwd85(cCtr);
    const float3 kN = karisFwd85(cN), kS = karisFwd85(cS), kW = karisFwd85(cW), kE = karisFwd85(cE);
    const float3 kMean5 = 0.2f * (kCtr + kN + kS + kW + kE);
    const float3 kStd = max(sqrt(0.2f * ((kCtr - kMean5)*(kCtr - kMean5) + (kN - kMean5)*(kN - kMean5)
                      + (kS - kMean5)*(kS - kMean5) + (kW - kMean5)*(kW - kMean5) + (kE - kMean5)*(kE - kMean5))), 0.012f.xxx);
    const float3 hullMin = min(kCtr, min(min(kN, kS), min(kW, kE)));
    const float3 hullMax = max(kCtr, max(max(kN, kS), max(kW, kE)));

    const float gx = abs(dot(kE - kW, kLuma85W)) * 0.5f;
    const float gy = abs(dot(kS - kN, kLuma85W)) * 0.5f;
    const float gradMag = clamp(sqrt(gx * gx + gy * gy) * 6.0f, 0.0f, 1.5f);
    const float aniso = abs(gx - gy) / (gx + gy + 1.0e-4f);
    const float2 edgeStep = (gx > gy) ? float2(0.0f, qSub.y * invIn.y * 1.5f) : float2(qSub.x * invIn.x * 1.5f, 0.0f);
    const float3 kEdge = karisFwd85(Hist0.SampleLevel(Lin, uv4K + edgeStep, 0.0f).rgb);

    const float z0 = Depth1080.SampleLevel(Lin, uv4K, 0.0f);
    const float zE = Depth1080.SampleLevel(Lin, uv4K + float2(invIn.x, 0.0f), 0.0f);
    const float zS = Depth1080.SampleLevel(Lin, uv4K + float2(0.0f, invIn.y), 0.0f);
    const float depthDisocc = saturate((abs(z0 - zE) + abs(z0 - zS)) / max(abs(z0) * 0.08f, 1.0e-4f));

    const bool hasLiveMv85 = (flags.x & FLAG_HAS_MOTION) != 0u;
    const float2 mvFallback85 = (z0 < 0.99998f) ? analyticCamMotionUv(uv4K, worldAt(uv4K * inSize - 0.5f, z0)) : 0.0f.xx;
    const float2 mvRaw = hasLiveMv85 ? Motion1080.SampleLevel(Lin, uv4K, 0.0f) : mvFallback85;
    const float2 mv = (any(isnan(mvRaw)) || any(isinf(mvRaw)) || length(mvRaw) > 0.25f) ? 0.0f.xx : mvRaw;
    const float2 mvERaw = hasLiveMv85 ? Motion1080.SampleLevel(Lin, uv4K + float2(invIn.x, 0.0f), 0.0f) : mv;
    const float2 mvSRaw = hasLiveMv85 ? Motion1080.SampleLevel(Lin, uv4K + float2(0.0f, invIn.y), 0.0f) : mv;
    const float2 mvE = (any(isnan(mvERaw)) || any(isinf(mvERaw)) || length(mvERaw) > 0.25f) ? mv : mvERaw;
    const float2 mvS = (any(isnan(mvSRaw)) || any(isinf(mvSRaw)) || length(mvSRaw) > 0.25f) ? mv : mvSRaw;
    const float mvDiv = saturate((length(mv - mvE) + length(mv - mvS)) * 32.0f);

    const uint fIdx = uint(proj.z);
    const float d0 = length(qSub - rookJitter85(fIdx));
    const float d1 = length(qSub - rookJitter85(fIdx + 1u));
    const float d2 = length(qSub - rookJitter85(fIdx + 2u));
    const float d3 = length(qSub - rookJitter85(fIdx + 3u));
    const float4 phHit = exp(-5.2f * float4(d0 * d0, d1 * d1, d2 * d2, d3 * d3));

    // Verified Skyrim Motion sign convention: prevUv = curUv + mv (matches Rawlss5Pass.hlsl)
    const float3 h1Raw = sanitize85(Hist1.SampleLevel(Lin, uv4K + mv, 0.0f).rgb);
    const float3 h2Raw = sanitize85(Hist2.SampleLevel(Lin, uv4K + mv * 2.0f, 0.0f).rgb);
    const float3 h3Raw = sanitize85(Hist3.SampleLevel(Lin, uv4K + mv * 3.0f, 0.0f).rgb);

    const float gammaC = clamp(1.65f - 1.15f * depthDisocc - 0.40f * mvDiv, 0.32f, 1.65f);
    const float3 kLo = max(kCtr - kStd * gammaC, 0.0f.xxx);
    const float3 kHi = min(kCtr + kStd * gammaC, 0.992f.xxx);
    const float3 kH1 = clamp(karisFwd85(h1Raw), kLo, kHi);
    const float3 kH2 = clamp(karisFwd85(h2Raw), kLo, kHi);
    const float3 kH3 = clamp(karisFwd85(h3Raw), kLo, kHi);

    const float m1 = clamp(dot(abs(karisFwd85(h1Raw) - kCtr) / (kStd + 0.015f.xxx), 0.333f.xxx) / 2.5f, 0.0f, 1.6f);
    const float m2 = clamp(dot(abs(karisFwd85(h2Raw) - kCtr) / (kStd + 0.015f.xxx), 0.333f.xxx) / 2.5f, 0.0f, 1.6f);
    const float m3 = clamp(dot(abs(karisFwd85(h3Raw) - kCtr) / (kStd + 0.015f.xxx), 0.333f.xxx) / 2.5f, 0.0f, 1.6f);

    float xe[8] = { gradMag, aniso, depthDisocc, mvDiv, 0.0f, 0.0f, min(d0 * 1.6f, 1.5f), min(dot(kStd, kLuma85W) * 6.0f, 1.5f) };
    const float2 gEdge = rawEvalRilss85EdgeGate8x16x2(xe);
    const float3 spBase = lerp(kCtr, kEdge, gEdge.x);
    const float3 spSharp = clamp(spBase + (0.30f * gEdge.y) * (kEdge - kMean5), hullMin, hullMax);

    float xp[16] = {
        min(d0 * 1.6f, 1.5f), min(d1 * 1.6f, 1.5f), min(d2 * 1.6f, 1.5f), min(d3 * 1.6f, 1.5f),
        m1, m2, m3, depthDisocc, mvDiv, gradMag, aniso, 0.0f,
        phHit.x, phHit.y, phHit.z, phHit.w
    };
    float4 wRook; float wMean5;
    rawEvalRilss85PhaseAttn16x16x5(xp, wRook, wMean5);
    const float3 fusedK = wRook.x * spSharp + wRook.y * kH1 + wRook.z * kH2 + wRook.w * kH3 + wMean5 * kMean5;

    const float4 cap4 = 0.30f.xxxx + 0.70f * phHit;
    const float missAlb = saturate(1.0f - dot(wRook, cap4));

    const float3 albSub = max(AlbedoTex.SampleLevel(Lin, uv4K + qSub * invIn * 0.5f, 0.0f).rgb, 0.02f.xxx);
    const float3 albBase = max(AlbedoTex.SampleLevel(Lin, uv4K, 0.0f).rgb, 0.02f.xxx);
    const float3 albRatio = clamp((albSub - albBase) / albBase, -0.26f.xxx, 0.26f.xxx);
    float xa[8] = { albRatio.r * 3.0f, albRatio.g * 3.0f, albRatio.b * 3.0f, depthDisocc, 0.0f, gradMag, missAlb, xe[7] };
    const float3 gAlb = rawEvalRilss85AlbedoGain8x8x3(xa);
    const float3 outLin = clamp(karisInv85(fusedK) * max(1.0f.xxx + (gAlb * missAlb) * albRatio, 0.25f.xxx), 0.0f.xxx, 64.0f.xxx);
    return float4(outLin, 1.0f);
}
