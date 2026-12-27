// asm_dsp_test -- the hand-written AVX2 assembly kernels (asm/dsp_avx2.S) against the intrinsic kernels of core/dsp/simd.h and
// against the scalar twins: same items done, same bytes, nothing written outside the buffer (guard bytes), every length 0..300,
// random data and edge cases (NaN, +-inf, huge, exact .5 ties, saturation).
#undef NDEBUG
#include <cmath>
#include <cstdio>
#include <cstring>
#include <limits>
#include <random>
#include <vector>

#include "aeasm.h"
#include "core/dsp/simd.h"

using namespace ae::simd;

static std::mt19937_64 rng(77);
static long g_fail = 0;
#define CHECK(c, ...) do { if (!(c)) { if (++g_fail < 25) { std::printf("FAIL %d %s ", __LINE__, #c); std::printf(__VA_ARGS__); std::printf("\n"); } } } while (0)
static constexpr int G = 64; // guard bytes after every output
static std::vector<uint8_t> rb(size_t n) { std::vector<uint8_t> v(n); for (auto& b : v) b = (uint8_t)rng(); return v; }

int main() {
    if (!available(Isa::Avx2)) { std::printf("no AVX2: skipped\n"); return 0; }
    for (int n = 0; n <= 300; ++n) {
        // pack24
        {
            std::vector<int32_t> s(n + 8);
            for (auto& x : s) x = (int32_t)rng();
            if (n > 2) { s[0] = INT32_MIN; s[1] = INT32_MAX; }
            std::vector<uint8_t> a(n * 3 + G, 0xAB), b(n * 3 + G, 0xAB), c(n * 3 + G, 0xAB);
            const int da = aeasm_pack24(s.data(), n, a.data()), db = pack24_from_i32_avx2(s.data(), n, b.data());
            CHECK(da == db && a == b, "pack24 n=%d %d %d", n, da, db);
            pack24_from_i32_scalar(s.data() + da, n - da, a.data() + da * 3);
            pack24_from_i32_scalar(s.data(), n, c.data());
            CHECK(a == c, "pack24 vs scalar n=%d", n);
        }
        // pack32
        {
            auto s = rb(n * 3 + 32);
            std::vector<uint8_t> a(n * 4 + G, 0xAB), b(n * 4 + G, 0xAB), c(n * 4 + G, 0xAB);
            const int da = aeasm_pack32(s.data(), n, a.data()), db = pack32_from_i24_avx2(s.data(), n, b.data());
            CHECK(da == db && a == b, "pack32 n=%d", n);
            pack32_from_i24_scalar(s.data() + da * 3, n - da, a.data() + da * 4);
            pack32_from_i24_scalar(s.data(), n, c.data());
            CHECK(a == c, "pack32 vs scalar n=%d", n);
        }
        // requantize, every bits in a few widths
        for (int bits : {8, 20, 24, 31}) {
            std::vector<double> s(n + 4);
            for (auto& x : s) x = std::uniform_real_distribution<double>(-1.2, 1.2)(rng);
            const double ed[] = {std::nan(""), INFINITY, -INFINITY, 1e300, -1e300, 0.5, 1.5, -0.5, -1.5, 2.5, 0.0, -0.0, 1.0, -1.0};
            for (int i = 0; i < n && i < 14; ++i) s[i] = ed[i] / ((i >= 5 && i <= 9) ? (double)(1u << (bits - 1)) : 1.0);
            const double step = (double)(1u << (bits - 1)), lo = -step, hi = step - 1.0;
            const int shift = 32 - bits;
            std::vector<int32_t> a(n + G / 4, 0x5A5A5A5A), b(n + G / 4, 0x5A5A5A5A), c(n + G / 4, 0x5A5A5A5A);
            const int da = aeasm_requantize(s.data(), a.data(), n, step, lo, hi, shift);
            const int db = requantize_plain_avx2(s.data(), b.data(), n, step, lo, hi, shift);
            CHECK(da == db && a == b, "requantize n=%d bits=%d", n, bits);
            requantize_plain_scalar(s.data() + da, a.data() + da, n - da, step, lo, hi, shift);
            requantize_plain_scalar(s.data(), c.data(), n, step, lo, hi, shift);
            CHECK(a == c, "requantize vs scalar n=%d bits=%d", n, bits);
        }
        // dither (the state must also come out the same)
        for (int t = 0; t < 3; ++t) {
            std::vector<float> s(n + 8);
            for (auto& x : s) x = std::uniform_real_distribution<float>(-1.3f, 1.3f)(rng);
            if (n > 5) { s[0] = NAN; s[1] = INFINITY; s[2] = -INFINITY; s[3] = 1e30f; s[4] = -1e30f; }
            // NaN / huge are undefined for the scalar float->int cast; compare asm with the intrinsic kernel only there
            const uint32_t st0 = (uint32_t)rng();
            uint32_t sa = st0, sb = st0, sc = st0;
            std::vector<int16_t> a(n + G / 2, 0x5A5A), b(n + G / 2, 0x5A5A), c(n + G / 2, 0x5A5A);
            const int da = aeasm_dither(s.data(), a.data(), n, &sa), db = float_to_int16_dither_avx2(s.data(), b.data(), n, sb);
            CHECK(da == db && a == b && sa == sb, "dither n=%d da=%d db=%d", n, da, db);
            if (n <= 5 || t > 0) {  // scalar compare only when no UB inputs: clear the specials
                for (int i = 0; i < 5 && i < n; ++i) s[i] = 0.25f;
                uint32_t sa2 = st0, sc2 = st0;
                std::vector<int16_t> a2(n + G / 2, 0x5A5A), c2(n + G / 2, 0x5A5A);
                const int d2 = aeasm_dither(s.data(), a2.data(), n, &sa2);
                float_to_int16_dither_scalar(s.data() + d2, a2.data() + d2, n - d2, sa2);
                float_to_int16_dither_scalar(s.data(), c2.data(), n, sc2);
                CHECK(a2 == c2 && sa2 == sc2, "dither vs scalar n=%d", n);
            }
            (void)sc; (void)c;
        }
        // DSD
        {
            auto s = rb(n + 40);
            std::vector<uint8_t> a(n + G, 0xAB), b(n + G, 0xAB), c(n + G, 0xAB);
            const int da = aeasm_dsd_bitreverse(s.data(), a.data(), n), db = dsd_bitreverse_avx2(s.data(), b.data(), n);
            CHECK(da == db && a == b, "bitreverse n=%d", n);
            dsd_bitreverse_scalar(s.data() + da, a.data() + da, n - da);
            dsd_bitreverse_scalar(s.data(), c.data(), n);
            CHECK(a == c, "bitreverse vs scalar n=%d", n);
        }
        {
            auto l = rb(n * 4 + 40), r = rb(n * 4 + 40);
            std::vector<uint8_t> a(n * 8 + G, 0xAB), b(n * 8 + G, 0xAB), c(n * 8 + G, 0xAB);
            const int da = aeasm_dsd_native(l.data(), r.data(), n, a.data()), db = dsd_pack_native_avx2(l.data(), r.data(), n, b.data());
            CHECK(da == db && a == b, "native n=%d", n);
            dsd_pack_native_scalar(l.data() + da * 4, r.data() + da * 4, n - da, a.data() + da * 8);
            dsd_pack_native_scalar(l.data(), r.data(), n, c.data());
            CHECK(a == c, "native vs scalar n=%d", n);
        }
        for (int counter : {0, 1, 7, 100}) {
            auto l = rb(n * 2 + 40), r = rb(n * 2 + 40);
            std::vector<uint8_t> a(n * 8 + G, 0xAB), b(n * 8 + G, 0xAB), c(n * 8 + G, 0xAB);
            int da = aeasm_dsd_dop4(l.data(), r.data(), n, a.data(), counter), db = dsd_pack_dop4_avx2(l.data(), r.data(), n, b.data(), counter);
            CHECK(da == db && a == b, "dop4 n=%d c=%d", n, counter);
            dsd_pack_dop_scalar(l.data(), r.data(), da, n - da, a.data() + da * 8, counter + da, true);
            dsd_pack_dop_scalar(l.data(), r.data(), 0, n, c.data(), counter, true);
            CHECK(a == c, "dop4 vs scalar n=%d c=%d", n, counter);
            std::vector<uint8_t> a3(n * 6 + G, 0xAB), b3(n * 6 + G, 0xAB), c3(n * 6 + G, 0xAB);
            da = aeasm_dsd_dop3(l.data(), r.data(), n, a3.data(), counter);
            db = dsd_pack_dop3_avx2(l.data(), r.data(), n, b3.data(), counter);
            CHECK(da == db && a3 == b3, "dop3 n=%d c=%d da=%d db=%d", n, counter, da, db);
            dsd_pack_dop_scalar(l.data(), r.data(), da, n - da, a3.data() + da * 6, counter + da, false);
            dsd_pack_dop_scalar(l.data(), r.data(), 0, n, c3.data(), counter, false);
            CHECK(a3 == c3, "dop3 vs scalar n=%d c=%d", n, counter);
        }
        {
            auto l = rb(n * 2 + 40), r = rb(n * 2 + 40);
            std::vector<uint8_t> a(n * 4 + G, 0xAB), b(n * 4 + G, 0xAB), c(n * 4 + G, 0xAB);
            const int da = aeasm_dsd_decimate16(l.data(), r.data(), n, a.data()), db = dsd_decimate16_avx2(l.data(), r.data(), n, b.data());
            CHECK(da == db && a == b, "decimate n=%d", n);
            dsd_decimate16_scalar(l.data() + da * 2, r.data() + da * 2, n - da, a.data() + da * 4);
            dsd_decimate16_scalar(l.data(), r.data(), n, c.data());
            CHECK(a == c, "decimate vs scalar n=%d", n);
        }
    }
    if (g_fail) { std::printf("asm_dsp_test: %ld failures\n", g_fail); return 1; }
    std::printf("asm_dsp_test: ok\n");
    return 0;
}
