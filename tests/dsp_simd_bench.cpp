// dsp_simd_bench -- not a test: ns/sample of every SIMD kernel against its scalar twin (core/dsp/simd.h).
#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <random>
#include <vector>
#include "core/dsp/simd.h"

static double best_ns_per(const std::function<void()>& f, int n, int reps) {
    double best = 1e30;
    for (int r = 0; r < 9; ++r) {
        auto t0 = std::chrono::steady_clock::now();
        for (int i = 0; i < reps; ++i) f();
        auto t1 = std::chrono::steady_clock::now();
        best = std::min(best, std::chrono::duration<double, std::nano>(t1 - t0).count());
    }
    return best / reps / n;
}
int main() {
    using ae::simd::Isa;
    const int N = 4096 * 2; // one call = 4096 stereo frames, like dsp_bench
    std::mt19937_64 g(1);
    std::vector<int32_t> i32(N); for (auto& v : i32) v = (int32_t)g();
    std::vector<uint8_t> i24(N * 3); for (auto& v : i24) v = (uint8_t)g();
    std::vector<double> d(N); for (auto& v : d) v = (double)(int64_t)g() / 9.2e18;
    std::vector<float> f(N); for (auto& v : f) v = (float)(int64_t)g() / 9.2e18f;
    std::vector<uint8_t> o8(N * 4); std::vector<int32_t> o32(N); std::vector<int16_t> o16(N);
    uint32_t st = 0x12345678u;
    std::vector<uint8_t> dl(N * 4), dr(N * 4), dout(N * 16); for (auto& v : dl) v = (uint8_t)g(); for (auto& v : dr) v = (uint8_t)g();
    int dopc = 0;
    struct Case { const char* name; std::function<void()> fn; };
    Case cases[] = {
        {"pack24 from int32 (USB 3-byte subslot)", [&] { ae::simd::pack24_from_i32(i32.data(), N, o8.data()); }},
        {"pack32 from int24 (USB 4-byte subslot)", [&] { ae::simd::pack32_from_i24(i24.data(), N, o8.data()); }},
        {"requantize 24-bit (no dither path)", [&] { ae::simd::requantize_plain(d.data(), o32.data(), N, 24); }},
        {"requantize 20-bit (no dither path)", [&] { ae::simd::requantize_plain(d.data(), o32.data(), N, 20); }},
        {"float -> int16 TPDF dither", [&] { ae::simd::float_to_int16_dither(f.data(), o16.data(), N, st); }},
        {"DSD bit reversal (per byte)", [&] { ae::simd::dsd_bitreverse(dl.data(), dout.data(), N * 4); }},
        {"DSD native 32-bit pack (per frame)", [&] { ae::simd::dsd_pack_native(dl.data(), dr.data(), N, dout.data()); }},
        {"DSD DoP pack, 4-byte subslot (per frame)", [&] { ae::simd::dsd_pack_dop(dl.data(), dr.data(), N, dout.data(), dopc, true); }},
        {"DSD DoP pack, 3-byte subslot (per frame)", [&] { ae::simd::dsd_pack_dop(dl.data(), dr.data(), N, dout.data(), dopc, false); }},
        {"DSD 16x decimation to PCM16 (per frame)", [&] { ae::simd::dsd_decimate16(dl.data(), dr.data(), N, dout.data()); }},
    };
    std::printf("%-42s %12s %20s\n", "kernel", "scalar ns/s", "simd ns/s  (ratio)");
    for (auto& c : cases) {
        ae::simd::force(Isa::Scalar);
        const double s = best_ns_per(c.fn, N, 200);
        ae::simd::reset();
        const Isa a = ae::simd::active();
        if (a == Isa::Scalar) { std::printf("%-42s %12.3f %20s\n", c.name, s, "(no SIMD here)"); continue; }
        const double v = best_ns_per(c.fn, N, 200);
        std::printf("%-42s %12.3f %12.3f  x%.2f\n", c.name, s, v, s / v);
    }
    return (int)(st == 7);
}
