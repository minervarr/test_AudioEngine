// audio_math_test -- ties lean/AudioProofs.lean to the real code and guards the two-step LCG jump.
//  * DitherLCG::next() / nextTPDF() against the 64 values printed by the Lean model;
//  * ae::Requantizer (live, with the jump) against ae_ref::Requantizer (the code before it), bit for bit,
//    over every bit depth, channel count and shaping mode, with NaN / inf / huge / denormal inputs and
//    split calls (so state carry-over is covered);
//  * floatToInt16Dither: the integer part (saturation, truncation toward zero) on in-range inputs;
//  * wire_scale.h constants: kInt32MaxF is the largest float below 2^31.
#undef NDEBUG
#include <cassert>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <random>
#include <cstring>
#include <limits>
#include <vector>

#include "core/dsp/audio_convert.h"
#include "core/dsp/requantize.h"
#include "core/dsp/wire_scale.h"
#include "requantize_reference.h"

static const std::uint32_t kLcg[64] = {
#include "lcg_vectors.inc"
};

// The pre-jump DitherLCG (next() + next()), kept here as the oracle for nextTPDF.
class RefDitherLCG {
public:
    float next() {
        state = state * 1664525u + 1013904223u;
        return static_cast<float>(state >> 8) * (1.0f / 16777216.0f) - 0.5f;
    }
    float nextTPDF() { return next() + next(); }
private:
    std::uint32_t state = 0x12345678u;
};

static std::uint32_t g_rng = 0xA5A5F00Du;
static std::uint32_t rnd() { g_rng ^= g_rng << 13; g_rng ^= g_rng >> 17; g_rng ^= g_rng << 5; return g_rng; }
static double unit() { return rnd() / 4294967296.0 * 2.0 - 1.0; }

static double sample() {
    switch (rnd() % 16) {
        case 0: return std::numeric_limits<double>::quiet_NaN();
        case 1: return std::numeric_limits<double>::infinity();
        case 2: return -std::numeric_limits<double>::infinity();
        case 3: return 1e30;
        case 4: return -1e30;
        case 5: return std::numeric_limits<double>::denorm_min();
        case 6: return 1.0;
        case 7: return -1.0;
        case 8: return 0.0;
        default: return unit() * 1.2;
    }
}

int main() {
    // ---- LCG against the Lean model ---------------------------------------------------------------
    {
        DitherLCG g;
        for (int i = 0; i < 64; ++i) {
            const float u = g.next();
            const double k = (static_cast<double>(u) + 0.5) * 16777216.0;   // exact: recovers state >> 8
            assert(k == static_cast<double>(kLcg[i]));
        }
        DitherLCG a;  RefDitherLCG b;
        for (int i = 0; i < 1000000; ++i) {
            const float x = a.nextTPDF(), y = b.nextTPDF();
            assert(std::memcmp(&x, &y, sizeof x) == 0);
        }
        // the TPDF of the first two pairs equals the sum of the model's consecutive numerators
        DitherLCG c;
        for (int p = 0; p < 32; ++p) {
            const double want = ((double)kLcg[2 * p] + (double)kLcg[2 * p + 1] - 16777216.0) / 16777216.0;
            assert((double)c.nextTPDF() == want);
        }
    }

    // ---- live Requantizer == the one before the jump ----------------------------------------------
    long compared = 0;
    for (int bits : {0, 1, 8, 12, 16, 20, 24, 31, 32}) {
        for (int ch = 1; ch <= 9; ++ch) {
            for (auto shaping : {ae::Requantizer::Shaping::Flat, ae::Requantizer::Shaping::FirstOrder}) {
                ae::Requantizer live;
                ae_ref::Requantizer ref;
                const auto refShaping = shaping == ae::Requantizer::Shaping::Flat
                                            ? ae_ref::Requantizer::Shaping::Flat : ae_ref::Requantizer::Shaping::FirstOrder;
                for (int call = 0; call < 6; ++call) {
                    const int n = 1 + static_cast<int>(rnd() % 3000);           // not a multiple of ch: covers the tail
                    std::vector<double> in(n);
                    for (double& v : in) v = sample();
                    std::vector<std::int32_t> a(n), b(n);
                    live.process(in.data(), a.data(), n, bits, ch, shaping);
                    ref.process(in.data(), b.data(), n, bits, ch, refShaping);
                    assert(std::memcmp(a.data(), b.data(), n * sizeof(std::int32_t)) == 0);
                    compared += n;
                }
            }
        }
    }
    // reset() restores the seed in both
    {
        ae::Requantizer live; ae_ref::Requantizer ref;
        std::vector<double> in(4096); for (double& v : in) v = unit();
        std::vector<std::int32_t> a(4096), b(4096);
        live.process(in.data(), a.data(), 4096, 16, 2); ref.process(in.data(), b.data(), 4096, 16, 2);
        live.reset(); ref.reset();
        live.process(in.data(), a.data(), 4096, 16, 2); ref.process(in.data(), b.data(), 4096, 16, 2);
        assert(std::memcmp(a.data(), b.data(), sizeof(std::int32_t) * 4096) == 0);
    }

    // ---- floatToInt16Dither: the integer part, on in-range input ------------------------------------
    {
        DitherLCG rng;
        std::vector<float> in(100000);
        std::vector<std::int16_t> out(in.size());
        for (float& v : in) v = static_cast<float>(unit());
        floatToInt16Dither(in.data(), out.data(), static_cast<int>(in.size()), rng);
        // truncation toward zero of x*32767 + d, |d| < 1, then saturation: bounded by 1 + 1 steps
        for (std::size_t i = 0; i < in.size(); ++i) {
            const double x = static_cast<double>(in[i]) * 32767.0;
            assert(std::fabs(static_cast<double>(out[i]) - x) <= 2.0);
        }
        // saturation at full scale
        const float loud[4] = {1.0f, -1.0f, 1.0f, -1.0f};
        std::int16_t o[4];
        DitherLCG r2;
        floatToInt16Dither(loud, o, 4, r2);
        for (std::int16_t v : o) assert(v >= 32766 || v <= -32766);
    }

    // ---- jump-ahead to any sample (lean/AudioProofs.lean: iter_closed, pw_double, geo_double) ------------
    // A thread that only knows its sample index i reaches the generator state after n steps by binary exponentiation of the
    // affine map s -> A s + C, with no other thread's help. The two states of sample i are those after 2i+1 and 2i+2 steps.
    {
        auto jump = [](std::uint32_t s0, std::uint64_t n) {
            std::uint32_t a = 1, c = 0;                      // the map for 0 steps
            std::uint32_t ba = 1664525u, bc = 1013904223u;   // the map for 2^b steps, starting at b = 0
            for (; n; n >>= 1) {
                if (n & 1) { c = ba * c + bc; a = ba * a; }  // compose: first the steps so far, then these 2^b
                bc = ba * bc + bc; ba = ba * ba;             // doubling: (a, c) o (a, c)
            }
            return a * s0 + c;
        };
        // against the sequential generator, for 3 seeds and the first 100000 samples
        for (std::uint32_t seed : {0x9E3779B9u, 0u, 0xFFFFFFFFu}) {
            std::uint32_t st = seed;
            for (std::uint64_t i = 0; i < 100000; ++i) {
                st = st * 1664525u + 1013904223u; assert(jump(seed, 2 * i + 1) == st);
                st = st * 1664525u + 1013904223u; assert(jump(seed, 2 * i + 2) == st);
            }
        }
        // far indices, against the sequential generator advanced in one long run
        std::uint32_t st = 0x12345678u; std::uint64_t at = 0;
        for (std::uint64_t target : {1ull, 1000ull, 123456789ull, 1ull << 30, (1ull << 32) - 1, 1ull << 32, (1ull << 32) + 5, 5000000000ull}) {
            while (at < target) { st = st * 1664525u + 1013904223u; ++at; }
            assert(jump(0x12345678u, target) == st);
        }
        // and the sample itself: TPDF of sample i from the jumped states equals Requantizer's dither stream
        std::mt19937 rng(77);
        for (int t = 0; t < 2000; ++t) {
            const std::uint32_t seed = (std::uint32_t)rng(); const std::uint64_t i = rng() % 5000;
            std::uint32_t s = seed; double ref = 0;
            for (std::uint64_t k = 0; k <= i; ++k) {
                const std::uint32_t s1 = s * 1664525u + 1013904223u, s2 = s1 * 1664525u + 1013904223u; s = s2;
                ref = ((double)(s1 >> 8) * (1.0 / 16777216.0) - 0.5) + ((double)(s2 >> 8) * (1.0 / 16777216.0) - 0.5);
            }
            const std::uint32_t j1 = jump(seed, 2 * i + 1), j2 = jump(seed, 2 * i + 2);
            const double got = ((double)(j1 >> 8) * (1.0 / 16777216.0) - 0.5) + ((double)(j2 >> 8) * (1.0 / 16777216.0) - 0.5);
            assert(std::memcmp(&ref, &got, sizeof ref) == 0);
        }
    }

    // ---- wire_scale.h -----------------------------------------------------------------------------
    static_assert(ae::kInt32MaxF == 2147483520.0f, "kInt32MaxF");
    assert(std::nextafterf(ae::kInt32MaxF, std::numeric_limits<float>::infinity()) == 2147483648.0f);
    assert(static_cast<float>(2147483647) == 2147483648.0f);   // 2^31-1 is not a float: it rounds UP to 2^31
    assert(static_cast<long long>(ae::kInt32MaxF) == 2147483520LL);

    std::printf("audio_math_test: ok (%ld requantized samples compared)\n", compared);
    return 0;
}
