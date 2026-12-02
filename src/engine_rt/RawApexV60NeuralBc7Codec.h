#pragma once
// RawApexV60NeuralBc7Codec.h: Bit-Exact 128-Bit DXGI_FORMAT_BC7_UNORM Mode-6 Hardware Block
// Encoder & Decoder (mode bit 6 = 0x40, RGB777+A7, 2xP1 parity bits, 63-bit 4-bit weight4 indices).
// Original work, MIT. Zero UTF-8 em/en dashes.

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace raw::v60 {

inline constexpr int32_t kBc7Mode6Weight4[16] = {
    0, 4, 9, 13, 17, 21, 26, 30, 34, 38, 43, 47, 51, 55, 60, 64
};

struct Bc7Block128 {
    uint64_t lo = 0ull;
    uint64_t hi = 0ull;
};

inline void PutBits128(Bc7Block128& b, uint32_t& bitPos, uint64_t val, uint32_t width) noexcept {
    for (uint32_t i = 0u; i < width; ++i) {
        const uint64_t bit = (val >> i) & 1ull;
        if (bitPos < 64u) b.lo |= (bit << bitPos);
        else b.hi |= (bit << (bitPos - 64u));
        ++bitPos;
    }
}

inline uint64_t GetBits128(const Bc7Block128& b, uint32_t& bitPos, uint32_t width) noexcept {
    uint64_t out = 0ull;
    for (uint32_t i = 0u; i < width; ++i) {
        const uint64_t bit = (bitPos < 64u) ? ((b.lo >> bitPos) & 1ull) : ((b.hi >> (bitPos - 64u)) & 1ull);
        out |= (bit << i);
        ++bitPos;
    }
    return out;
}

inline uint8_t DecodeBc7Mode6Chan(uint8_t e0_7, uint8_t e1_7, uint8_t p0, uint8_t p1, uint8_t idx4) noexcept {
    const int32_t e0 = (int32_t(e0_7 & 0x7Fu) << 1) | int32_t(p0 & 1u);
    const int32_t e1 = (int32_t(e1_7 & 0x7Fu) << 1) | int32_t(p1 & 1u);
    const int32_t w = kBc7Mode6Weight4[idx4 & 15u];
    return static_cast<uint8_t>(std::clamp(((64 - w) * e0 + w * e1 + 32) >> 6, 0, 255));
}

inline void DecodeBc7Mode6Block4x4(const Bc7Block128& blk, uint8_t outRgba[16][4]) noexcept {
    uint32_t pos = 7u;
    uint8_t e7[4][2]{};
    for (int c = 0; c < 4; ++c) {
        e7[c][0] = static_cast<uint8_t>(GetBits128(blk, pos, 7u));
        e7[c][1] = static_cast<uint8_t>(GetBits128(blk, pos, 7u));
    }
    const uint8_t p0 = static_cast<uint8_t>(GetBits128(blk, pos, 1u));
    const uint8_t p1 = static_cast<uint8_t>(GetBits128(blk, pos, 1u));
    for (int px = 0; px < 16; ++px) {
        const uint8_t idx = static_cast<uint8_t>(GetBits128(blk, pos, px == 0 ? 3u : 4u));
        for (int c = 0; c < 4; ++c)
            outRgba[px][c] = DecodeBc7Mode6Chan(e7[c][0], e7[c][1], p0, p1, idx);
    }
}

inline Bc7Block128 EncodeBc7Mode6Block4x4(const float rgba01[16][4]) noexcept {
    float mu[4]{};
    for (int i = 0; i < 16; ++i)
        for (int c = 0; c < 4; ++c) mu[c] += std::clamp(rgba01[i][c], 0.0f, 1.0f) * 0.0625f;
    float ax[4] = {0.577f, 0.577f, 0.577f, 0.0f};
    for (int it = 0; it < 4; ++it) {
        float nx[4]{};
        for (int i = 0; i < 16; ++i) {
            float d = 0.0f;
            for (int c = 0; c < 4; ++c) d += (rgba01[i][c] - mu[c]) * ax[c];
            for (int c = 0; c < 4; ++c) nx[c] += d * (rgba01[i][c] - mu[c]);
        }
        const float nrm = std::sqrt(nx[0]*nx[0] + nx[1]*nx[1] + nx[2]*nx[2] + nx[3]*nx[3]) + 1e-6f;
        for (int c = 0; c < 4; ++c) ax[c] = nx[c] / nrm;
    }
    float tLo = 1e9f, tHi = -1e9f, proj[16]{};
    for (int i = 0; i < 16; ++i) {
        for (int c = 0; c < 4; ++c) proj[i] += (rgba01[i][c] - mu[c]) * ax[c];
        tLo = std::min(tLo, proj[i]); tHi = std::max(tHi, proj[i]);
    }
    float ep0[4]{}, ep1[4]{};
    for (int c = 0; c < 4; ++c) {
        ep0[c] = std::clamp(mu[c] + tLo * ax[c], 0.0f, 1.0f);
        ep1[c] = std::clamp(mu[c] + tHi * ax[c], 0.0f, 1.0f);
    }
    uint8_t idx[16]{};
    float den = 0.0f;
    for (int c = 0; c < 4; ++c) den += (ep1[c] - ep0[c]) * (ep1[c] - ep0[c]);
    for (int i = 0; i < 16; ++i) {
        float num = 0.0f;
        for (int c = 0; c < 4; ++c) num += (rgba01[i][c] - ep0[c]) * (ep1[c] - ep0[c]);
        const float t = (den > 1e-6f) ? std::clamp(num / den, 0.0f, 1.0f) : 0.0f;
        idx[i] = static_cast<uint8_t>(std::clamp(int(std::lround(t * 15.0f)), 0, 15));
    }
    if (idx[0] >= 8u) {
        for (int c = 0; c < 4; ++c) std::swap(ep0[c], ep1[c]);
        for (int i = 0; i < 16; ++i) idx[i] = static_cast<uint8_t>(15u - idx[i]);
    }
    Bc7Block128 best{}; float bestErr = 1e30f;
    for (uint8_t p0 = 0u; p0 < 2u; ++p0) {
        for (uint8_t p1 = 0u; p1 < 2u; ++p1) {
            Bc7Block128 cand{}; uint32_t bp = 0u;
            PutBits128(cand, bp, 0x40ull, 7u);
            for (int c = 0; c < 4; ++c) {
                const int q0 = std::clamp(int(std::lround((ep0[c] * 255.0f - float(p0)) * 0.5f)), 0, 127);
                const int q1 = std::clamp(int(std::lround((ep1[c] * 255.0f - float(p1)) * 0.5f)), 0, 127);
                PutBits128(cand, bp, uint64_t(q0), 7u); PutBits128(cand, bp, uint64_t(q1), 7u);
            }
            PutBits128(cand, bp, p0, 1u); PutBits128(cand, bp, p1, 1u);
            for (int i = 0; i < 16; ++i) PutBits128(cand, bp, idx[i], i == 0 ? 3u : 4u);
            uint8_t dec[16][4]{}; DecodeBc7Mode6Block4x4(cand, dec);
            float err = 0.0f;
            for (int i = 0; i < 16; ++i)
                for (int c = 0; c < 4; ++c) {
                    const float df = float(dec[i][c]) / 255.0f - std::clamp(rgba01[i][c], 0.0f, 1.0f);
                    err += df * df;
                }
            if (err < bestErr) { bestErr = err; best = cand; }
        }
    }
    return best;
}

} // namespace raw::v60
