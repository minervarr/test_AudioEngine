// requantize_reference.h -- VERBATIM copy of core/dsp/requantize.h as it was BEFORE the two-step LCG jump
// (src-audio-engine), namespace renamed ae -> ae_ref so it can sit next to the live one. It is the oracle of
// audio_math_test: the live ae::Requantizer must return the same int32 words, sample for sample.
#ifndef AE_TEST_REQUANTIZE_REFERENCE_H
#define AE_TEST_REQUANTIZE_REFERENCE_H

// The ONE word-length reduction of the Reference EQ path.
//
// Everything upstream (EQ, resampler) is 64-bit double, normalised so that 1.0
// is full scale. This is where that signal first meets a finite grid, and it
// must happen exactly once: round to the OUTPUT's own N-bit grid, with dither
// where it buys something, and hand the result to the device left-justified in
// an int32 so the adapters' `>> (32 - N)` / sub-slot pack remove only zero bits.
//
// Why this replaces ae::TpdfQuantizer / NoiseShapedQuantizer (dither.h) for
// outputs narrower than 32 bits: those scale by `kIntNNMax * 2^(32-NN)` and
// round to the INT32 grid. The dither is then ~1 int32 step (inert), the low
// bits stay nonzero, and the adapter's shift is the real, undithered
// truncation (measured on a quiet sine: bias -0.47 LSB, rms 0.55 LSB). They
// also lose 32767/32768 of gain. They remain for outputs that need neither.
//
// Conventions, each deliberate:
//   * Grid: step = 2^(N-1); q = round-half-even(x * step), clamped to
//     [-2^(N-1), 2^(N-1) - 1]. Unity gain: a left-justified N-bit source
//     (value v << (32-N), normalised by 1/kInt32Max in EqProcessor) maps back
//     to v exactly when nothing else touched it.
//   * N >= 32: no dither, scale kInt32Max -- the exact inverse of
//     EqProcessor::scaleToDouble, so a bypassed chain is the identity.
//   * N == 24: correct rounding, NO dither. The error sits near -146 dBFS,
//     below any DAC's noise floor; dither would only spend headroom.
//   * N == 16: TPDF dither of +-1 LSB peak (sum of two independent uniform
//     +-0.5 LSB), optionally with first-order error feedback (NTF 1 - z^-1:
//     noise moves away from the ear's most sensitive region, total noise power
//     doubles). The feedback is clamped to +-2 LSB so a clipped sample cannot
//     start a runaway.
//   * Per-channel state (feedback) and one RNG for the whole stream. reset()
//     at every track start and seek; a generator restarted per BUFFER would
//     repeat its noise and be heard as a tone, one that is never restarted
//     carries one track's error into the next.
//   * NaN in -> never a full-scale click. Exactly 0 at 24 bits (and at every
//     depth on the rounding-only path). At 16 bits NaN is replaced by x = 0 and
//     the dither (plus feedback) is still rounded, so the output is dither
//     level, not exact silence: |q| <= 1 LSB without feedback (Flat, and the
//     ragged tail), |q| <= 3 LSB with first-order feedback (|fb| <= 2).
//     Proved in proofs/AeProofs/Requantize.lean (nan_16bit_dither_level),
//     asserted in tests/requantize_test.cpp [7].
//   * `bits` is clamped to [1, 32] (as `channels` <= 0 is treated as 1):
//     bits <= 0 behaves as 1, bits > 32 as 32. Without it `1u << (bits - 1)` is
//     undefined behaviour for bits <= 0.
//
// Header-only and pure so tests/requantize_test.cpp links nothing.

#include <cstdint>

#include "core/dsp/round.h"
#include "core/dsp/wire_scale.h"

namespace ae_ref {
using ae::roundHalfEven; using ae::roundHalfAway;
using ae::kInt32Max; using ae::kInt32Min;

class Requantizer {
public:
    static constexpr int MAX_CHANNELS = 8;
    enum class Shaping { Flat, FirstOrder };

    // Clears the dither generator and every channel's error feedback.
    void reset() {
        state_ = kSeed;
        for (double& f : fb_) f = 0.0;
    }

    // Quantise `n` interleaved samples (n / channels frames) of normalised
    // double to `bits`, left-justified in int32. `channels` <= 0 is treated as
    // 1. `bits` is clamped to [1, 32]. Shaping applies at 16 bits only.
    void process(const double* in, int32_t* out, int n, int bits, int channels,
                 Shaping shaping = Shaping::FirstOrder) {
        if (n <= 0) return;
        if (bits < 1) bits = 1;     // guard: 1u << (bits-1) is UB for bits <= 0
        if (bits >= 32) {
            for (int i = 0; i < n; i++) out[i] = full32(in[i]);
            return;
        }
        const int ch = channels > 0 ? channels : 1;
        const double step = (double)(1u << (bits - 1));
        const double lo = -step, hi = step - 1.0;
        const int shift = 32 - bits;

        if (bits != 16) {
            // 24-bit (and any other depth between): rounding only.
            for (int i = 0; i < n; i++) {
                double v = in[i] * step;
                out[i] = pack(clampRound(v, lo, hi), shift);
            }
            return;
        }

        const bool shape = (shaping == Shaping::FirstOrder);
        const int frames = n / ch;
        int i = 0;
        for (int f = 0; f < frames; f++) {
            for (int c = 0; c < ch; c++, i++) {
                const double d = tpdf();                       // +-1 LSB peak
                double x = in[i] * step;
                if (x != x) x = 0.0;
                const double fb = (shape && c < MAX_CHANNELS) ? fb_[c] : 0.0;
                const double s = x + fb;
                const int32_t q = clampRound(s + d, lo, hi);
                out[i] = pack(q, shift);
                if (shape && c < MAX_CHANNELS) {
                    double e = s - (double)q;                   // error incl. dither
                    if (e >  2.0) e =  2.0;
                    if (e < -2.0) e = -2.0;
                    fb_[c] = e;
                }
            }
        }
        // A ragged tail (n not a multiple of channels) is still quantised.
        for (; i < n; i++) {
            const double x = in[i] != in[i] ? 0.0 : in[i] * step;
            out[i] = pack(clampRound(x + tpdf(), lo, hi), shift);
        }
    }

private:
    static constexpr uint32_t kSeed = 0x9E3779B9u;

    static int32_t full32(double x) {
        if (x != x) return 0;
        if (x >  1.0) x =  1.0;
        if (x < -1.0) x = -1.0;
        long long q = roundHalfAway(x * kInt32Max);
        if (q >  (long long)kInt32Max) q =  (long long)kInt32Max;
        if (q < (long long)kInt32Min) q = (long long)kInt32Min;
        return (int32_t)q;
    }
    static int32_t clampRound(double v, double lo, double hi) {
        if (v != v) return 0;
        if (v < lo) v = lo;
        if (v > hi) v = hi;
        return (int32_t)roundHalfEven(v);
    }
    static int32_t pack(int32_t q, int shift) {
        return (int32_t)((uint32_t)q << shift);   // unsigned: no signed-shift UB
    }

    // One uniform in [-0.5, 0.5) from the HIGH bits of the LCG (its low bits
    // have a short period).
    double uniform() {
        state_ = state_ * 1664525u + 1013904223u;
        return (double)(state_ >> 8) * (1.0 / 16777216.0) - 0.5;
    }
    double tpdf() { return uniform() + uniform(); }

    uint32_t state_ = kSeed;
    double   fb_[MAX_CHANNELS] = {};
};

} // namespace ae_ref

#endif // AE_TEST_REQUANTIZE_REFERENCE_H
