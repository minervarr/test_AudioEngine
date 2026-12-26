// SPDX-License-Identifier: AGPL-3.0-only
// gpu_dither_test -- floatToInt16Dither on the GPU (gpu/dither_jump.comp: every thread jumps the LCG to its own sample
// with the binary-exponentiation formula proved in lean/AudioProofs.lean) against the CPU function, bit for bit, on every
// Vulkan device. Skips (77) without Vulkan or without the compiled shader. Needs the optional sibling src-vulkan-compute-engine.
//  * N in {1, 2, 15, 16, 17, 33, 1000, 65539, 1 << 20}, inputs from -1.2 to 1.2 (so clipping is exercised) plus exact 0 and +-1;
//  * a stream split into two buffers: the second continues the first's dither sequence (base index = samples already done),
//    equal to the CPU generator that keeps its state between calls;
//  * a far stream position (base index above 2^32), against the CPU's binary-exponentiation jump, which the sequential
//    generator would need 8 billion steps to reach.
#undef NDEBUG
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <random>
#include <string>
#include <vector>

#include "core/dsp/audio_convert.h"
#include "vkc/context.hh"

static std::vector<uint32_t> g_words;
static bool load(const std::string& p, vkc::Spirv& s) {
    std::ifstream f(p, std::ios::binary | std::ios::ate);
    if (!f) return false;
    const size_t n = f.tellg(); f.seekg(0); g_words.assign(n / 4, 0); f.read(reinterpret_cast<char*>(g_words.data()), n);
    s.words = g_words.data(); s.count = g_words.size(); return true;
}
// the CPU's jump: state after n LCG steps from s0
static uint32_t jump(uint32_t s0, uint64_t n) {
    uint32_t a = 1, c = 0, ba = 1664525u, bc = 1013904223u;
    for (; n; n >>= 1) { if (n & 1) { c = ba * c + bc; a = ba * a; } bc = ba * bc + bc; ba = ba * ba; }
    return a * s0 + c;
}
// floatToInt16Dither for a stream position given by a jump (sample index `first` of the stream), the same float operations
static void cpu_at(const float* src, int16_t* dst, int n, uint32_t seed, uint64_t first) {
    uint32_t s = jump(seed, 2 * first);
    for (int i = 0; i < n; ++i) {
        const uint32_t s1 = s * 1664525u + 1013904223u, s2 = s1 * 1664525u + 1013904223u; s = s2;
        const float d = (static_cast<float>(s1 >> 8) * (1.0f / 16777216.0f) - 0.5f) + (static_cast<float>(s2 >> 8) * (1.0f / 16777216.0f) - 0.5f);
        int32_t q = static_cast<int32_t>(src[i] * 32767.0f + d);
        dst[i] = static_cast<int16_t>(q > 32767 ? 32767 : (q < -32768 ? -32768 : q));
    }
}

int main(int argc, char** argv) {
    std::string spv = AE_GPU_SPV;
    for (int i = 1; i + 1 < argc; ++i) if (std::string(argv[i]) == "--spv") spv = argv[i + 1];
    vkc::Spirv code;
    if (!load(spv, code)) { std::printf("SKIPPED: %s not built\n", spv.c_str()); return 77; }
    auto ctx = vkc::Context::create();
    if (!ctx.ok()) { std::printf("SKIPPED: no Vulkan\n"); return 77; }
    int ran = 0; long compared = 0;
    for (const vkc::Capabilities& cap : ctx.value()->enumerate()) {
        vkc::DeviceRequirements req; req.force_index = (int)cap.index; req.cache_dir = "-";
        auto dr = ctx.value()->create_device(req);
        if (!dr.ok()) continue;
        vkc::Device& dev = *dr.value(); ++ran;
        vkc::KernelSet ks{"dither_jump", {}}; vkc::KernelVariant v; v.name = "d"; v.code = code; v.push_constant_bytes = 16; v.storage_buffers = 2; v.local_size[0] = 256; ks.variants.push_back(v);
        auto k = dev.create_kernel(ks); assert(k.ok());
        auto mk = [&](size_t bytes) { vkc::BufferDesc d; d.size = bytes < 16 ? 16 : bytes; d.memory = vkc::MemoryKind::DeviceLocal; d.usage = vkc::kStorage | vkc::kTransferSrc | vkc::kTransferDst; return std::move(dev.create_buffer(d).value()); };
        // runs the kernel on `in` at stream position `base`, returns the int16 samples
        auto gpu = [&](const std::vector<float>& in, uint32_t seed, uint64_t base) {
            const uint32_t n = (uint32_t)in.size();
            auto bi = mk((size_t)n * 4), bo = mk((size_t)((n + 1) / 2) * 4);
            dev.upload(*bi, in.data(), (size_t)n * 4);
            const uint32_t push[4] = {n, seed, (uint32_t)(base & 0xFFFFFFFFu), (uint32_t)(base >> 32)};
            assert(dev.run(*k.value(), {(n / 16 + 1 + 255) / 256, 1, 1}, {bi.get(), bo.get()}, push, 16).ok());
            std::vector<uint32_t> w((n + 1) / 2); dev.download(*bo, w.data(), w.size() * 4);
            std::vector<int16_t> out(n); for (uint32_t i = 0; i < n; ++i) out[i] = (int16_t)((w[i >> 1] >> ((i & 1) * 16)) & 0xFFFF);
            return out;
        };
        std::mt19937 rng(11);
        auto mkin = [&](size_t n) { std::vector<float> in(n); for (auto& x : in) x = ((float)(rng() & 0xFFFFFF) / 8388608.0f - 1.0f) * 1.2f; if (n > 4) { in[0] = 0.0f; in[1] = 1.0f; in[2] = -1.0f; in[3] = -0.0f; } return in; };
        // 1. single buffers against the CPU function
        for (size_t n : {1u, 2u, 15u, 16u, 17u, 33u, 1000u, 65539u, 1u << 20}) {
            auto in = mkin(n); std::vector<int16_t> cpu(n); DitherLCG g; floatToInt16Dither(in.data(), cpu.data(), (int)n, g);
            auto out = gpu(in, 0x12345678u, 0);
            assert(out == cpu); compared += (long)n;
        }
        // 2. a stream split in two buffers continues the sequence
        for (auto split : {std::pair<size_t, size_t>{1000, 777}, {16, 16}, {17, 1}, {65536, 12345}}) {
            auto a = mkin(split.first), b = mkin(split.second);
            std::vector<int16_t> ca(a.size()), cb(b.size()); DitherLCG g;
            floatToInt16Dither(a.data(), ca.data(), (int)a.size(), g); floatToInt16Dither(b.data(), cb.data(), (int)b.size(), g);
            assert(gpu(a, 0x12345678u, 0) == ca); assert(gpu(b, 0x12345678u, a.size()) == cb);
            compared += (long)(a.size() + b.size());
        }
        // 3. far stream positions, against the CPU jump
        for (uint64_t base : {0xFFFFFFFFull, 1ull << 32, (1ull << 32) + 7, 3000000000ull * 3}) {
            auto in = mkin(5000); std::vector<int16_t> cpu(in.size()); cpu_at(in.data(), cpu.data(), (int)in.size(), 0xCAFEBABEu, base);
            assert(gpu(in, 0xCAFEBABEu, base) == cpu); compared += (long)in.size();
        }
        std::printf("  %s: ok\n", cap.name.c_str());
    }
    if (ran == 0) { std::printf("SKIPPED: no Vulkan device\n"); return 77; }
    std::printf("gpu_dither_test: ok on %d device(s), %ld samples identical to the CPU\n", ran, compared);
    return 0;
}
