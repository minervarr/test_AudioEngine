// asm_dsp_bench -- hand-written AVX2 assembly against the intrinsic kernels of core/dsp/simd.h, same buffers, same process.
// Median of 11 repetitions of >= 40 ms per variant; prints ns per element and the ratio intrinsics/assembly (>1 = assembly faster).
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <random>
#include <vector>

#include "aeasm.h"
#include "core/dsp/simd.h"

using namespace ae::simd;
using Clock = std::chrono::steady_clock;

template <class F> static double median_ns(F f, size_t items) {
    std::vector<double> v;
    for (int rep = 0; rep < 11; ++rep) {
        long it = 0;
        const auto t0 = Clock::now();
        double el;
        do { for (int i = 0; i < 4; ++i) f(); it += 4; el = std::chrono::duration<double>(Clock::now() - t0).count(); } while (el < 0.040);
        v.push_back(el * 1e9 / ((double)it * (double)items));
    }
    std::sort(v.begin(), v.end());
    return v[5];
}
static void row(const char* name, size_t n, double intr, double as) {
    std::printf("%-26s %8zu | intrinsics %7.4f ns | asm %7.4f ns | x%.3f\n", name, n, intr, as, intr / as);
}

int main() {
    if (!available(Isa::Avx2)) { std::printf("no AVX2\n"); return 0; }
    std::mt19937_64 g(3);
    std::printf("# ns per element, median of 11; ratio = intrinsics / assembly\n");
    for (const int N : {4096, 1 << 20}) {
        std::vector<int32_t> i32(N + 8); for (auto& x : i32) x = (int32_t)g();
        std::vector<uint8_t> b8(N * 8 + 64); for (auto& x : b8) x = (uint8_t)g();
        std::vector<uint8_t> b8b(N * 8 + 64); for (auto& x : b8b) x = (uint8_t)g();
        std::vector<uint8_t> out(N * 8 + 64);
        std::vector<double> d(N + 4); for (auto& x : d) x = std::uniform_real_distribution<double>(-1, 1)(g);
        std::vector<int32_t> o32(N + 8);
        std::vector<float> f(N + 8); for (auto& x : f) x = std::uniform_real_distribution<float>(-1, 1)(g);
        std::vector<int16_t> o16(N + 8);
        uint32_t st = 1;
        row("pack24", N, median_ns([&] { pack24_from_i32_avx2(i32.data(), N, out.data()); }, N), median_ns([&] { aeasm_pack24(i32.data(), N, out.data()); }, N));
        row("pack32", N, median_ns([&] { pack32_from_i24_avx2(b8.data(), N, out.data()); }, N), median_ns([&] { aeasm_pack32(b8.data(), N, out.data()); }, N));
        row("requantize 24", N, median_ns([&] { requantize_plain_avx2(d.data(), o32.data(), N, 8388608.0, -8388608.0, 8388607.0, 8); }, N),
            median_ns([&] { aeasm_requantize(d.data(), o32.data(), N, 8388608.0, -8388608.0, 8388607.0, 8); }, N));
        row("dither", N, median_ns([&] { float_to_int16_dither_avx2(f.data(), o16.data(), N, st); }, N), median_ns([&] { aeasm_dither(f.data(), o16.data(), N, &st); }, N));
        row("dsd bitreverse", N, median_ns([&] { dsd_bitreverse_avx2(b8.data(), out.data(), N); }, N), median_ns([&] { aeasm_dsd_bitreverse(b8.data(), out.data(), N); }, N));
        row("dsd native pack", N, median_ns([&] { dsd_pack_native_avx2(b8.data(), b8b.data(), N, out.data()); }, N), median_ns([&] { aeasm_dsd_native(b8.data(), b8b.data(), N, out.data()); }, N));
        row("dsd dop 4-byte", N, median_ns([&] { dsd_pack_dop4_avx2(b8.data(), b8b.data(), N, out.data(), 0); }, N), median_ns([&] { aeasm_dsd_dop4(b8.data(), b8b.data(), N, out.data(), 0); }, N));
        row("dsd dop 3-byte", N, median_ns([&] { dsd_pack_dop3_avx2(b8.data(), b8b.data(), N, out.data(), 0); }, N), median_ns([&] { aeasm_dsd_dop3(b8.data(), b8b.data(), N, out.data(), 0); }, N));
        row("dsd decimate16", N, median_ns([&] { dsd_decimate16_avx2(b8.data(), b8b.data(), N, out.data()); }, N), median_ns([&] { aeasm_dsd_decimate16(b8.data(), b8b.data(), N, out.data()); }, N));
    }
}
