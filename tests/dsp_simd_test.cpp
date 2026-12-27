// dsp_simd_test -- every SIMD kernel of core/dsp/simd.h must return exactly the bits of the frozen scalar loop it replaces.
// The frozen loops below are copies of the code as it stood before the kernels existed (usb_pack.h, requantize.h,
// audio_convert.h); they are NOT the live functions, which now dispatch to the kernels.
#undef NDEBUG
#include <cassert>
#include <cmath>
#include <cstdint>
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <limits>
#include <random>
#include <vector>

#include "core/dsp/simd.h"
#include "core/dsp/dsd/dsd_packager.h"

static std::mt19937_64 rng(2026);
static long g_fail = 0;
#define CHECK(c, ...) do { if (!(c)) { if (++g_fail < 15) { std::printf("FAIL %s:%d %s ", __FILE__, __LINE__, #c); std::printf(__VA_ARGS__); std::printf("\n"); } } } while (0)

// ---- frozen originals ------------------------------------------------------------------------------------------------
static void ref_pack24_from_i32(const int32_t* src, int n, uint8_t* dst) {         // usbpack::packInt32<3>, gain >= unity
    for (int i = 0; i < n; ++i) {
        const int32_t wire = static_cast<int32_t>(src[i] >> 8);
        const uint32_t v = static_cast<uint32_t>(wire);
        dst[i * 3] = static_cast<uint8_t>(v); dst[i * 3 + 1] = static_cast<uint8_t>(v >> 8); dst[i * 3 + 2] = static_cast<uint8_t>(v >> 16);
    }
}
static int32_t ref_load24(const uint8_t* p) {
    const int32_t v = static_cast<int32_t>((uint32_t(p[0]) << 8) | (uint32_t(p[1]) << 16) | (uint32_t(p[2]) << 24));
    return v >> 8;
}
static void ref_pack32_from_i24(const uint8_t* src, int n, uint8_t* dst) {         // usbpack::packInt24<4>, gain >= unity
    for (int i = 0; i < n; ++i) {
        const uint32_t v = static_cast<uint32_t>(static_cast<int32_t>(static_cast<uint32_t>(ref_load24(src + i * 3)) << 8));
        std::memcpy(dst + i * 4, &v, 4);
    }
}
static int64_t ref_round_half_even(double x) { return static_cast<int64_t>(std::nearbyint(x)); }
static void ref_requantize(const double* in, int32_t* out, int n, int bits) {      // Requantizer::process, bits != 16, < 32
    const double step = (double)(1u << (bits - 1)), lo = -step, hi = step - 1.0;
    const int shift = 32 - bits;
    for (int i = 0; i < n; i++) {
        double v = in[i] * step;
        int32_t q;
        if (v != v) q = 0;
        else { if (v < lo) v = lo; if (v > hi) v = hi; q = (int32_t)ref_round_half_even(v); }
        out[i] = (int32_t)((uint32_t)q << shift);
    }
}
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC optimize("fp-contract=off")
#endif
struct RefLcg {                                                                     // DitherLCG, as it was
    uint32_t state = 0x12345678u;
    float nextTPDF() {
        const uint32_t s1 = state * 1664525u + 1013904223u;
        const uint32_t s2 = state * 389569705u + 1196435762u;
        state = s2;
        return (static_cast<float>(s1 >> 8) * (1.0f / 16777216.0f) - 0.5f) + (static_cast<float>(s2 >> 8) * (1.0f / 16777216.0f) - 0.5f);
    }
};
static void ref_dither(const float* src, int16_t* dst, int n, RefLcg& r) {
#if defined(__clang__)
#pragma clang fp contract(off)
#endif
    for (int i = 0; i < n; i++) {
        float dither = r.nextTPDF();
        float scaled = src[i] * 32767.0f + dither;
        int32_t c = static_cast<int32_t>(scaled);
        if (c > 32767) c = 32767; else if (c < -32768) c = -32768;
        dst[i] = static_cast<int16_t>(c);
    }
}

static double rand_double() {
    switch (rng() % 12) {
    case 0: return std::numeric_limits<double>::quiet_NaN();
    case 1: return std::numeric_limits<double>::infinity();
    case 2: return -std::numeric_limits<double>::infinity();
    case 3: return (double)(int64_t)(rng() % 2001) / 1000.0 - 1.0;                   // [-1,1] in thousandths
    case 4: return ((double)(int64_t)(rng() % 4000001) - 2000000.0) / 2000000.0 + 0.5 / 8388608.0; // near ties
    case 5: return -0.0;
    default: return (double)(int64_t)rng() / 9.2e18 * 1.5;                           // mostly in range, some out
    }
}
static float rand_float() {
    // The scalar original converts with static_cast<int32_t>(float), which is undefined for NaN and for |x| >= 2^31 (the
    // engine feeds samples already within about +-1). So the oracle is only exercised where it is defined: full scale,
    // beyond full scale (clipping), ties and ordinary samples.
    switch (rng() % 8) {
    case 0: return 2.0f;
    case 1: return -3.0f;
    case 2: return (float)(int)(rng() % 65537 - 32768) / 32767.0f;
    case 3: return 1.0f;
    case 4: return -1.0f;
    case 5: return 0.0f;
    default: return ((float)(int64_t)rng() / 9.2e18f) * 1.2f;
    }
}

// ---- DSD: the loops of DsdPackager / DsdDecoder as they stood before the kernels ------------------------------------------
static int ref_pop(uint8_t b) { return __builtin_popcount((unsigned)b) * 2 - 8; }
static int ref_clamp16(int v) { return v > 32767 ? 32767 : (v < -32768 ? -32768 : v); }
static int ref_dop(const uint8_t* left, const uint8_t* right, int srcLen, int channels, uint8_t* out, int& frameCounter, int subslotBytes) {
    int frames = srcLen / 2, pos = 0, counter = frameCounter;
    bool pad = (subslotBytes == 4);
    for (int f = 0; f < frames; f++) {
        int markerByte = ((counter & 1) == 0) ? 0x05 : 0xFA;
        counter++;
        int li = f * 2;
        uint8_t lHi = left[li], lLo = left[li + 1];
        if (pad) out[pos++] = 0;
        out[pos++] = lLo; out[pos++] = lHi; out[pos++] = (uint8_t)markerByte;
        if (channels >= 2) {
            uint8_t rHi = right[li], rLo = right[li + 1];
            if (pad) out[pos++] = 0;
            out[pos++] = rLo; out[pos++] = rHi; out[pos++] = (uint8_t)markerByte;
        }
    }
    frameCounter = counter;
    return pos;
}
static int ref_native(const uint8_t* left, const uint8_t* right, int srcLen, uint8_t* out) {
    int frames = srcLen / 4, pos = 0;
    for (int f = 0; f < frames; f++) {
        int li = f * 4;
        for (int k = 0; k < 4; ++k) out[pos++] = left[li + k];
        for (int k = 0; k < 4; ++k) out[pos++] = right[li + k];
    }
    return pos;
}
static int ref_decimate(const uint8_t* left, const uint8_t* right, int srcLen, uint8_t* out) {
    int frames = srcLen / 2, pos = 0;
    for (int f = 0; f < frames; f++) {
        int li = f * 2;
        int lPcm = ref_clamp16((ref_pop(left[li]) + ref_pop(left[li + 1])) * 1024);
        out[pos++] = (uint8_t)(lPcm & 0xFF); out[pos++] = (uint8_t)((lPcm >> 8) & 0xFF);
        int rPcm = ref_clamp16((ref_pop(right[li]) + ref_pop(right[li + 1])) * 1024);
        out[pos++] = (uint8_t)(rPcm & 0xFF); out[pos++] = (uint8_t)((rPcm >> 8) & 0xFF);
    }
    return pos;
}
static uint8_t ref_rev(uint8_t v) { int r = 0, x = v; for (int b = 0; b < 8; b++) { r = (r << 1) | (x & 1); x >>= 1; } return (uint8_t)r; }

int main() {
    int covered = 0;
    for (ae::simd::Isa isa : {ae::simd::Isa::Avx2, ae::simd::Isa::Neon}) {
        if (!ae::simd::force(isa)) { std::printf("  isa %d not available here: skipped\n", (int)isa); continue; }
        const long before = g_fail;
        // 1. pack24_from_i32 -------------------------------------------------------------------------------------------
        for (int n = 0; n <= 130; ++n) {
            std::vector<int32_t> src(n + 8);
            for (auto& v : src) v = (int32_t)rng();
            if (n > 3) { src[0] = INT32_MIN; src[1] = INT32_MAX; src[2] = -1; src[3] = 0; }
            std::vector<uint8_t> a(n * 3 + 16, 0xAB), b(n * 3 + 16, 0xAB);                // guard bytes: must stay 0xAB
            ref_pack24_from_i32(src.data(), n, a.data());
            ae::simd::pack24_from_i32(src.data(), n, b.data());
            CHECK(a == b, "pack24 n=%d", n);
        }
        // 2. pack32_from_i24 -------------------------------------------------------------------------------------------
        for (int n = 0; n <= 130; ++n) {
            std::vector<uint8_t> src(n * 3 + 16);
            for (auto& v : src) v = (uint8_t)rng();
            std::vector<uint8_t> a(n * 4 + 16, 0xAB), b(n * 4 + 16, 0xAB);
            ref_pack32_from_i24(src.data(), n, a.data());
            ae::simd::pack32_from_i24(src.data(), n, b.data());
            CHECK(a == b, "pack32 n=%d", n);
        }
        // 3. requantize_plain, every depth except 16 and >= 32 -----------------------------------------------------------
        for (int bits = 1; bits <= 31; ++bits) {
            if (bits == 16) continue;
            for (int n : {0, 1, 2, 3, 4, 5, 7, 8, 33, 257, 1000}) {
                std::vector<double> in(n);
                for (auto& v : in) v = rand_double();
                std::vector<int32_t> a(n + 4, 0x5A5A5A5A), b(n + 4, 0x5A5A5A5A);
                ref_requantize(in.data(), a.data(), n, bits);
                ae::simd::requantize_plain(in.data(), b.data(), n, bits);
                CHECK(a == b, "requantize bits=%d n=%d", bits, n);
            }
        }
        // 4. float -> int16 dither, with the generator state carried across calls of odd sizes ---------------------------------
        {
            RefLcg ref; uint32_t st = ref.state;
            for (int call = 0; call < 60; ++call) {
                const int n = (int)(rng() % 70);
                std::vector<float> src(n + 1);
                for (auto& v : src) v = rand_float();
                std::vector<int16_t> a(n + 4, 0x1234), b(n + 4, 0x1234);
                ref_dither(src.data(), a.data(), n, ref);
                ae::simd::float_to_int16_dither(src.data(), b.data(), n, st);
                CHECK(a == b, "dither call %d n=%d", call, n);
                CHECK(st == ref.state, "dither state after call %d (n=%d)", call, n);
            }
        }
        // 5. DSD kernels (all sizes, so every tail; guard bytes after the exact output must stay untouched) ----------------------
        for (int n = 0; n <= 140; ++n) {
            std::vector<uint8_t> l(n + 8), r(n + 8);
            for (auto& v : l) v = (uint8_t)rng();
            for (auto& v : r) v = (uint8_t)rng();
            // bit reversal, also in place
            std::vector<uint8_t> a(n + 40, 0xAB), b(n + 40, 0xAB);
            for (int i = 0; i < n; ++i) a[i] = ref_rev(l[i]);
            ae::simd::dsd_bitreverse(l.data(), b.data(), n);
            CHECK(a == b, "bitreverse n=%d", n);
            std::vector<uint8_t> inpl(l.begin(), l.begin() + n);
            ae::simd::dsd_bitreverse(inpl.data(), inpl.data(), n);
            CHECK(std::equal(inpl.begin(), inpl.end(), a.begin()), "bitreverse in place n=%d", n);
            // native, decimate: srcLen = n
            std::vector<uint8_t> o1(n * 2 + 80, 0xAB), o2(n * 2 + 80, 0xAB);
            ref_native(l.data(), r.data(), n, o1.data());
            ae::simd::dsd_pack_native(l.data(), r.data(), n / 4, o2.data());
            CHECK(o1 == o2, "native n=%d", n);
            std::fill(o1.begin(), o1.end(), 0xAB); std::fill(o2.begin(), o2.end(), 0xAB);
            ref_decimate(l.data(), r.data(), n, o1.data());
            ae::simd::dsd_decimate16(l.data(), r.data(), n / 2, o2.data());
            CHECK(o1 == o2, "decimate n=%d", n);
            // DoP: both subslot sizes, both starting parities, and through the DsdPackager entry points
            for (int sub : {3, 4})
                for (int c0 : {0, 1, 7}) {
                    std::vector<uint8_t> d1(n * 4 + 80, 0xAB), d2(n * 4 + 80, 0xAB);
                    int k1 = c0, k2 = c0;
                    const int w1 = ref_dop(l.data(), r.data(), n, 2, d1.data(), k1, sub);
                    const int w2 = ae::DsdPackager::packDop(l.data(), r.data(), n, 2, d2.data(), k2, sub);
                    CHECK(w1 == w2 && d1 == d2 && k1 == k2, "dop n=%d sub=%d c0=%d", n, sub, c0);
                }
        }
        std::printf("  isa %d: %s\n", (int)isa, g_fail == before ? "identical to the frozen scalar loops" : "MISMATCH");
        ++covered;
    }
    ae::simd::reset();
    if (g_fail) { std::printf("dsp_simd_test: %ld failures\n", g_fail); return 1; }
    std::printf("dsp_simd_test: ok (%d accelerated ISA(s))\n", covered);
    return 0;
}
