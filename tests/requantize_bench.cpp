// requantize_bench -- not a ctest. ns per sample of the live ae::Requantizer (two-step LCG jump) against
// ae_ref::Requantizer (the code before it). Equality of their output is asserted in audio_math_test.
#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <vector>
#include "core/dsp/audio_convert.h"
#include "core/dsp/requantize.h"
#include "requantize_reference.h"

template <class R, class Sh> static double ns_per_sample(R& rq, Sh shaping, int bits, const std::vector<double>& in,
                                                         std::vector<std::int32_t>& out) {
    double best = 1e30;
    for (int rep = 0; rep < 9; ++rep) {
        auto t0 = std::chrono::steady_clock::now();
        for (int k = 0; k < 8; ++k) rq.process(in.data(), out.data(), (int)in.size(), bits, 2, shaping);
        auto t1 = std::chrono::steady_clock::now();
        asm volatile("" ::"r"(out[0]));
        best = std::min(best, std::chrono::duration<double>(t1 - t0).count());
    }
    return best * 1e9 / (8.0 * in.size());
}
// The scalar loop of floatToInt16Dither with the pre-jump generator (next() + next()).
struct RefLcg { std::uint32_t state = 0x12345678u;
  float next() { state = state * 1664525u + 1013904223u; return (float)(state >> 8) * (1.0f / 16777216.0f) - 0.5f; }
  float tpdf() { return next() + next(); } };
static void refConvert(const float* src, std::int16_t* dst, int n, RefLcg& rng) {
    for (int i = 0; i < n; i++) {
        float scaled = src[i] * 32767.0f + rng.tpdf();
        std::int32_t c = (std::int32_t)scaled;
        if (c > 32767) c = 32767; else if (c < -32768) c = -32768;
        dst[i] = (std::int16_t)c;
    }
}
static double best_ns(auto&& f, int n) {
    double best = 1e30;
    for (int rep = 0; rep < 9; ++rep) {
        auto t0 = std::chrono::steady_clock::now();
        for (int k = 0; k < 8; ++k) f();
        auto t1 = std::chrono::steady_clock::now();
        best = std::min(best, std::chrono::duration<double>(t1 - t0).count());
    }
    return best * 1e9 / (8.0 * n);
}
int main() {
    {
        std::vector<float> in(1u << 20); std::vector<std::int16_t> o1(in.size()), o2(in.size());
        std::uint32_t x = 7; for (float& v : in) { x ^= x << 13; x ^= x >> 17; x ^= x << 5; v = x / 4294967296.0f * 1.8f - 0.9f; }
        RefLcg a; DitherLCG b;
        const double ra = best_ns([&] { refConvert(in.data(), o1.data(), (int)in.size(), a); asm volatile("" ::"r"(o1[0])); }, (int)in.size());
        const double rb = best_ns([&] { floatToInt16Dither(in.data(), o2.data(), (int)in.size(), b); asm volatile("" ::"r"(o2[0])); }, (int)in.size());
        std::printf("floatToInt16Dither (scalar) original %6.2f ns/sample   optimised %6.2f ns/sample   x%.3f\n", ra, rb, ra / rb);
    }
    std::vector<double> in(1u << 20);
    std::uint32_t x = 1;
    for (double& v : in) { x ^= x << 13; x ^= x >> 17; x ^= x << 5; v = x / 4294967296.0 * 1.8 - 0.9; }
    std::vector<std::int32_t> out(in.size());
    for (int bits : {16, 24}) {
        for (bool fo : {true, false}) {
            ae::Requantizer live; ae_ref::Requantizer ref;
            const double a = ns_per_sample(ref, fo ? ae_ref::Requantizer::Shaping::FirstOrder : ae_ref::Requantizer::Shaping::Flat, bits, in, out);
            const double b = ns_per_sample(live, fo ? ae::Requantizer::Shaping::FirstOrder : ae::Requantizer::Shaping::Flat, bits, in, out);
            std::printf("%2d-bit %-11s original %6.2f ns/sample   optimised %6.2f ns/sample   x%.3f\n", bits,
                        fo ? "first-order" : "flat", a, b, a / b);
        }
    }
}
