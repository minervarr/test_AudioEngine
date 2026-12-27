// Declarations of the hand-written AVX2 kernels in dsp_avx2.S (experiment; same contract as the *_avx2 kernels of core/dsp/simd.h).
#pragma once
#include <cstdint>
extern "C" {
int aeasm_pack24(const int32_t* src, int n, uint8_t* dst);
int aeasm_pack32(const uint8_t* src, int n, uint8_t* dst);
int aeasm_requantize(const double* in, int32_t* out, int n, double step, double lo, double hi, int shift);
int aeasm_dither(const float* src, int16_t* dst, int n, uint32_t* state);
int aeasm_dsd_bitreverse(const uint8_t* src, uint8_t* dst, int n);
int aeasm_dsd_native(const uint8_t* l, const uint8_t* r, int frames, uint8_t* out);
int aeasm_dsd_dop4(const uint8_t* l, const uint8_t* r, int frames, uint8_t* out, int counter);
int aeasm_dsd_dop3(const uint8_t* l, const uint8_t* r, int frames, uint8_t* out, int counter);
int aeasm_dsd_decimate16(const uint8_t* l, const uint8_t* r, int frames, uint8_t* out);
}
