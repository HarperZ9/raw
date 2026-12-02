#pragma once
// RawApexV70SpatialFdn8Audio.h: Real-Time 48 kHz Stereo Physical-Modeling Chladni Steel Clash,
// Poise-Break Sub-Harmonic Shatter, Fire/Frost Swing Synthesis, 8-Channel Hadamard FDN Reverb,
// and Woodworth Binaural ITD/ILD Spatializer (with live WinMM waveOut streaming + RIFF WAV export).
// Original work, MIT. Zero UTF-8 em/en dashes.

#include "RawApexV70CoreMath.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <thread>
#include <vector>

#if defined(_WIN32) && !defined(RAW_SIM_PURE_TEST)
#include <windows.h>
#include <mmsystem.h>
#endif

namespace raw::v70 {

enum class CombatAudioEventKind : uint8_t {
    SteelParryClash = 0,
    RiposteCounter = 1,
    PoiseHeavyHit = 2,
    PoiseBreakShatter = 3,
    FireArcWhoosh = 4,
    FrostArcWhoosh = 5
};

struct SpatialAudioEventV70 {
    CombatAudioEventKind kind = CombatAudioEventKind::SteelParryClash;
    float f1Hz = 760.0f;
    float impactEnergy01 = 0.85f;
    float posture01 = 0.35f;
    float azimuthRad = 0.0f;
    float distanceM = 2.4f;
    float vaultReverb01 = 0.35f;
};

struct ActiveVoiceV70 {
    bool active = false;
    SpatialAudioEventV70 ev{};
    uint32_t sampleAge = 0u;
    uint32_t maxSamples = 36000u;
    float modePhase[6]{};
    float subPhase = 0.0f;
    uint32_t rng = 0x9E3779B9u;
    float lpNoise = 0.0f;
    float contraLpL = 0.0f;
    float contraLpR = 0.0f;
};

struct Fdn8ReverbBankV70 {
    static constexpr int kDelays[8] = {601, 769, 953, 1153, 1381, 1627, 1907, 2213};
    std::array<float, 2400> buf[8]{};
    int writeIdx[8]{};
    float lpState[8]{};

    void Reset() noexcept {
        for (int i = 0; i < 8; ++i) { buf[i].fill(0.0f); writeIdx[i] = 0; lpState[i] = 0.0f; }
    }

    void StepStereo(float inL, float inR, float vault01, float& outWetL, float& outWetR) noexcept {
        float rd[8]{};
        for (int i = 0; i < 8; ++i) rd[i] = buf[i][size_t(writeIdx[i])];
        const float a0 = rd[0]+rd[1], a1 = rd[0]-rd[1], a2 = rd[2]+rd[3], a3 = rd[2]-rd[3];
        const float a4 = rd[4]+rd[5], a5 = rd[4]-rd[5], a6 = rd[6]+rd[7], a7 = rd[6]-rd[7];
        const float b0 = a0+a2, b1 = a1+a3, b2 = a0-a2, b3 = a1-a3;
        const float b4 = a4+a6, b5 = a5+a7, b6 = a4-a6, b7 = a5-a7;
        const float h[8] = {
            (b0+b4)*0.35355339f, (b1+b5)*0.35355339f, (b2+b6)*0.35355339f, (b3+b7)*0.35355339f,
            (b0-b4)*0.35355339f, (b1-b5)*0.35355339f, (b2-b6)*0.35355339f, (b3-b7)*0.35355339f
        };
        const float fbGain = 0.68f + 0.235f * std::clamp(vault01, 0.0f, 1.0f);
        const float hfDamp = 0.34f - 0.14f * std::clamp(vault01, 0.0f, 1.0f);
        for (int i = 0; i < 8; ++i) {
            const float ex = ((i & 1) == 0 ? inL : inR) * 0.22f;
            lpState[i] += hfDamp * (h[i] - lpState[i]);
            buf[i][size_t(writeIdx[i])] = std::clamp(lpState[i] * fbGain + ex, -2.0f, 2.0f);
            writeIdx[i] = (writeIdx[i] + 1) % kDelays[i];
        }
        outWetL = (rd[0] - rd[2] + rd[4] - rd[6]) * 0.32f;
        outWetR = (rd[1] - rd[3] + rd[5] - rd[7]) * 0.32f;
    }
};

struct SpatialFdn8SynthV70 {
    static constexpr uint32_t kSampleRate = 48000u;
    std::mutex mu;
    std::array<ActiveVoiceV70, 8> voices{};
    std::array<float, 128> itdRingL{}, itdRingR{};
    uint32_t itdWrite = 0u;
    Fdn8ReverbBankV70 fdn{};
    std::atomic<uint32_t> eventsTriggered{0u};
    std::atomic<float> lastPeakDbfs{-96.0f};
    std::atomic<int32_t> lastItdSamples{0};
    std::atomic<float> lastVault01{0.35f};

    void Trigger(const SpatialAudioEventV70& ev) noexcept {
        std::lock_guard<std::mutex> lk(mu);
        size_t slot = 0;
        uint32_t oldest = 0;
        for (size_t i = 0; i < voices.size(); ++i) {
            if (!voices[i].active) { slot = i; oldest = 0xFFFFFFFFu; break; }
            if (voices[i].sampleAge > oldest) { oldest = voices[i].sampleAge; slot = i; }
        }
        ActiveVoiceV70& v = voices[slot];
        v = ActiveVoiceV70{};
        v.active = true;
        v.ev = ev;
        v.maxSamples = (ev.kind == CombatAudioEventKind::PoiseBreakShatter || ev.kind == CombatAudioEventKind::RiposteCounter)
                     ? 44000u : 32000u;
        const float az = std::clamp(ev.azimuthRad, -1.57f, 1.57f);
        const int64_t itd = EvalWoodworthItdSamples(int64_t(az * 65536.0f), int64_t(std::sin(az) * 65536.0f), kSampleRate);
        lastItdSamples.store(static_cast<int32_t>(itd), std::memory_order_relaxed);
        lastVault01.store(ev.vaultReverb01, std::memory_order_relaxed);
        eventsTriggered.fetch_add(1u, std::memory_order_relaxed);
    }

    static float SynthesizeVoiceMono(ActiveVoiceV70& v) noexcept {
        const float t = float(v.sampleAge) / float(kSampleRate);
        v.rng = v.rng * 1664525u + 1013904223u;
        const float white = (float(int32_t(v.rng >> 8)) / 8388608.0f) - 1.0f;
        v.lpNoise += 0.085f * (white - v.lpNoise);
        const float eGain = std::clamp(v.ev.impactEnergy01, 0.15f, 1.45f);
        float sig = 0.0f;

        if (v.ev.kind == CombatAudioEventKind::FireArcWhoosh) {
            const float env = std::sin(3.14159265f * std::min(1.0f, t / 0.34f)) * std::exp(-t * 3.8f);
            sig = (v.lpNoise * 1.65f + white * 0.14f) * env * eGain;
        } else if (v.ev.kind == CombatAudioEventKind::FrostArcWhoosh) {
            const float env = std::sin(3.14159265f * std::min(1.0f, t / 0.32f)) * std::exp(-t * 4.2f);
            const float hp = white - v.lpNoise;
            const float fCryst = 4200.0f + 1800.0f * std::sin(t * 58.0f);
            v.subPhase += 6.2831853f * fCryst / float(kSampleRate);
            sig = (hp * 0.42f + std::sin(v.subPhase) * 0.28f * std::exp(-std::fmod(t * 28.0f, 1.0f) * 5.0f)) * env * eGain;
        } else {
            // 1. Hertzian steel contact hammer + micro-asperity blade slide burst
            if (t < 0.0012f) sig += std::pow(std::sin(3.14159265f * (t / 0.0012f)), 1.5f) * 0.85f * eGain;
            if (t < 0.028f)  sig += (white - v.lpNoise) * std::exp(-t * 135.0f) * 0.52f * eGain;
            // 2. 6-mode Chladni Euler-Bernoulli steel waveguide bank
            const float modalW[6] = {0.42f, 0.31f, 0.22f, 0.16f, 0.11f, 0.07f};
            for (int m = 0; m < 6; ++m) {
                const float fm = float(EvalChladniModeFreqHz(int64_t(v.ev.f1Hz), m));
                const float decay = (5.2f + float(m) * 4.1f) * (v.ev.kind == CombatAudioEventKind::PoiseHeavyHit ? 1.8f : 1.0f);
                v.modePhase[m] += 6.2831853f * fm / float(kSampleRate);
                if (v.modePhase[m] > 6.2831853f) v.modePhase[m] -= 6.2831853f;
                sig += std::sin(v.modePhase[m]) * modalW[m] * std::exp(-t * decay) * eGain;
            }
            // 3. Poise-coupled sub-harmonic chest/anvil drop & shatter harmonic
            const bool brk = (v.ev.kind == CombatAudioEventKind::PoiseBreakShatter);
            const float fTarget = float(EvalPoiseShatterSubHz(int64_t(v.ev.posture01 * 65536.0f), brk ? 1ll : 0ll));
            const float fSub = fTarget + (165.0f - fTarget) * std::exp(-t * 26.0f);
            v.subPhase += 6.2831853f * fSub / float(kSampleRate);
            const float subAmp = (brk ? 0.92f : (v.ev.kind == CombatAudioEventKind::PoiseHeavyHit ? 0.72f : 0.38f));
            sig += std::tanh(std::sin(v.subPhase) * (1.2f + v.ev.posture01)) * std::exp(-t * (brk ? 5.5f : 11.0f)) * subAmp * eGain;
        }
        return sig;
    }

    void RenderFrames(int16_t* outInterleavedLR, size_t numFrames) noexcept {
        std::lock_guard<std::mutex> lk(mu);
        float peak = 1.0e-5f;
        float vault = lastVault01.load(std::memory_order_relaxed);
        for (size_t f = 0; f < numFrames; ++f) {
            float dryL = 0.0f, dryR = 0.0f;
            for (auto& v : voices) {
                if (!v.active) continue;
                const float mono = SynthesizeVoiceMono(v);
                const float az = std::clamp(v.ev.azimuthRad, -1.57f, 1.57f);
                const int64_t sinQ16 = static_cast<int64_t>(std::sin(az) * 65536.0f);
                const float gL = float(EvalHeadShadowIldQ16(sinQ16, -1ll)) / 65536.0f;
                const float gR = float(EvalHeadShadowIldQ16(sinQ16, +1ll)) / 65536.0f;
                const float atten = 1.0f / std::sqrt(1.0f + (v.ev.distanceM * v.ev.distanceM) * 0.08f);
                v.contraLpL += 0.24f * (mono - v.contraLpL);
                v.contraLpR += 0.24f * (mono - v.contraLpR);
                const float earL = ((az > 0.0f) ? (0.76f * v.contraLpL + gL * (mono - v.contraLpL)) : (mono * gL)) * atten;
                const float earR = ((az < 0.0f) ? (0.76f * v.contraLpR + gR * (mono - v.contraLpR)) : (mono * gR)) * atten;
                const int32_t itd = static_cast<int32_t>(EvalWoodworthItdSamples(int64_t(az * 65536.0f), sinQ16, kSampleRate));
                const uint32_t dL = (itd > 0) ? uint32_t(itd) : 0u;
                const uint32_t dR = (itd < 0) ? uint32_t(-itd) : 0u;
                itdRingL[(itdWrite + dL) & 127u] += earL;
                itdRingR[(itdWrite + dR) & 127u] += earR;
                if (++v.sampleAge >= v.maxSamples) v.active = false;
            }
            dryL = itdRingL[itdWrite & 127u]; itdRingL[itdWrite & 127u] = 0.0f;
            dryR = itdRingR[itdWrite & 127u]; itdRingR[itdWrite & 127u] = 0.0f;
            ++itdWrite;
            float wetL = 0.0f, wetR = 0.0f;
            fdn.StepStereo(dryL, dryR, vault, wetL, wetR);
            const float mixWet = 0.22f + 0.26f * vault;
            const float finL = std::tanh((dryL + wetL * mixWet) * 0.85f);
            const float finR = std::tanh((dryR + wetR * mixWet) * 0.85f);
            peak = std::max(peak, std::max(std::fabs(finL), std::fabs(finR)));
            outInterleavedLR[f * 2 + 0] = static_cast<int16_t>(std::clamp(finL * 32000.0f, -32760.0f, 32760.0f));
            outInterleavedLR[f * 2 + 1] = static_cast<int16_t>(std::clamp(finR * 32000.0f, -32760.0f, 32760.0f));
        }
        if (peak > 1.0e-4f) lastPeakDbfs.store(20.0f * std::log10(peak), std::memory_order_relaxed);
    }

    static float lerp_f(float a, float b, float t) noexcept { return a + (b - a) * std::clamp(t, 0.0f, 1.0f); }
};

inline SpatialFdn8SynthV70& GlobalFdn8AudioV70() noexcept {
    static SpatialFdn8SynthV70 s_audio;
    return s_audio;
}

inline bool WriteStereoWav16V70(const char* path, const std::vector<int16_t>& pcmLR, uint32_t sr = 48000u) {
    FILE* f = std::fopen(path, "wb");
    if (!f) return false;
    const uint32_t dataBytes = static_cast<uint32_t>(pcmLR.size() * sizeof(int16_t));
    const uint32_t riffSize = 36u + dataBytes;
    const uint32_t byteRate = sr * 4u;
    const uint16_t fmtPcm = 1u, chans = 2u, blockAlign = 4u, bits = 16u;
    const uint32_t fmtChunk = 16u;
    std::fwrite("RIFF", 1, 4, f); std::fwrite(&riffSize, 4, 1, f); std::fwrite("WAVEfmt ", 1, 8, f);
    std::fwrite(&fmtChunk, 4, 1, f); std::fwrite(&fmtPcm, 2, 1, f); std::fwrite(&chans, 2, 1, f);
    std::fwrite(&sr, 4, 1, f); std::fwrite(&byteRate, 4, 1, f); std::fwrite(&blockAlign, 2, 1, f);
    std::fwrite(&bits, 2, 1, f); std::fwrite("data", 1, 4, f); std::fwrite(&dataBytes, 4, 1, f);
    std::fwrite(pcmLR.data(), 1, dataBytes, f);
    std::fclose(f);
    return true;
}

#if defined(_WIN32) && !defined(RAW_SIM_PURE_TEST)
inline void EnsureLiveWinMmAudioStreamV70() {
    static std::atomic<bool> s_started{false};
    if (s_started.exchange(true)) return;
    std::thread([]() {
        WAVEFORMATEX wfx{};
        wfx.wFormatTag = WAVE_FORMAT_PCM; wfx.nChannels = 2; wfx.nSamplesPerSec = 48000;
        wfx.wBitsPerSample = 16; wfx.nBlockAlign = 4; wfx.nAvgBytesPerSec = 48000 * 4;
        HWAVEOUT hWave = nullptr;
        if (waveOutOpen(&hWave, WAVE_MAPPER, &wfx, 0, 0, CALLBACK_NULL) != MMSYSERR_NOERROR) return;
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_HIGHEST);
        constexpr size_t kFrames = 512;
        std::array<std::array<int16_t, kFrames * 2>, 4> bufs{};
        std::array<WAVEHDR, 4> hdrs{};
        for (size_t i = 0; i < 4; ++i) {
            hdrs[i].lpData = reinterpret_cast<LPSTR>(bufs[i].data());
            hdrs[i].dwBufferLength = DWORD(kFrames * 4);
            waveOutPrepareHeader(hWave, &hdrs[i], sizeof(WAVEHDR));
            hdrs[i].dwFlags |= WHDR_DONE;
        }
        size_t idx = 0;
        for (;;) {
            if (hdrs[idx].dwFlags & WHDR_DONE) {
                GlobalFdn8AudioV70().RenderFrames(bufs[idx].data(), kFrames);
                waveOutWrite(hWave, &hdrs[idx], sizeof(WAVEHDR));
                idx = (idx + 1) & 3u;
            } else {
                Sleep(2);
            }
        }
    }).detach();
}
#else
inline void EnsureLiveWinMmAudioStreamV70() {}
#endif

} // namespace raw::v70
