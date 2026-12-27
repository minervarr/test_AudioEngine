/* AudioEngine x86-64 AVX2 kernels in hand-written assembly: one function per intrinsic kernel of
   src_AudioEngine/include/core/dsp/simd.h, same contract (they return the items they did; a scalar tail follows).
   GAS, Intel syntax, SysV ABI. Experiment only: it lives in test_AudioEngine and never in src_. */
.intel_syntax noprefix
.section .rodata
.balign 16
.Lp24:  .byte 1,2,3,5,6,7,9,10,11,13,14,15,-1,-1,-1,-1
.Lp32:  .byte -1,0,1,2,-1,3,4,5,-1,6,7,8,-1,9,10,11
.Lrev:  .byte 0x0,0x8,0x4,0xC,0x2,0xA,0x6,0xE,0x1,0x9,0x5,0xD,0x3,0xB,0x7,0xF
.Ldidx: .byte 1,0,-1,3,2,-1,5,4,-1,7,6,-1,-1,-1,-1,-1
.Ldmke: .byte 0,0,0x05,0,0,0x05,0,0,0xFA,0,0,0xFA,0,0,0,0
.Ldmko: .byte 0,0,0xFA,0,0,0xFA,0,0,0x05,0,0,0x05,0,0,0,0
.Lpc:   .byte 0,1,1,2,1,2,2,3,1,2,2,3,2,3,3,4
.text

/* int aeasm_pack24(const int32_t* src /rdi/, int n /esi/, uint8_t* dst /rdx/) */
.globl aeasm_pack24
.type aeasm_pack24, @function
aeasm_pack24:
    xor     eax, eax
    vbroadcasti128 ymm2, [rip + .Lp24]
1:  mov     ecx, esi
    sub     ecx, eax
    lea     ecx, [rcx + rcx*2]
    cmp     ecx, 28
    jl      2f
    vmovdqu ymm0, [rdi + rax*4]
    vpshufb ymm0, ymm0, ymm2
    lea     r8, [rax + rax*2]
    vmovdqu [rdx + r8], xmm0
    vextracti128 [rdx + r8 + 12], ymm0, 1
    add     eax, 8
    jmp     1b
2:  vzeroupper
    ret

/* int aeasm_pack32(const uint8_t* src /rdi/, int n /esi/, uint8_t* dst /rdx/) */
.globl aeasm_pack32
.type aeasm_pack32, @function
aeasm_pack32:
    xor     eax, eax
    vbroadcasti128 ymm2, [rip + .Lp32]
1:  mov     ecx, esi
    sub     ecx, eax
    lea     ecx, [rcx + rcx*2]
    cmp     ecx, 28
    jl      2f
    lea     r8, [rax + rax*2]
    vmovdqu xmm0, [rdi + r8]
    vinserti128 ymm0, ymm0, [rdi + r8 + 12], 1
    vpshufb ymm0, ymm0, ymm2
    vmovdqu [rdx + rax*4], ymm0
    add     eax, 8
    jmp     1b
2:  vzeroupper
    ret

/* int aeasm_requantize(const double* in /rdi/, int32_t* out /rsi/, int n /edx/, double step /xmm0/, double lo /xmm1/,
                        double hi /xmm2/, int shift /ecx/) */
.globl aeasm_requantize
.type aeasm_requantize, @function
aeasm_requantize:
    vbroadcastsd ymm0, xmm0
    vbroadcastsd ymm1, xmm1
    vbroadcastsd ymm2, xmm2
    vmovd   xmm3, ecx
    xor     eax, eax
1:  lea     r8d, [rax + 4]
    cmp     r8d, edx
    jg      2f
    vmulpd  ymm4, ymm0, [rdi + rax*8]
    vcmppd  ymm5, ymm4, ymm4, 7
    vandpd  ymm4, ymm4, ymm5
    vmaxpd  ymm4, ymm4, ymm1
    vminpd  ymm4, ymm4, ymm2
    vcvtpd2dq xmm4, ymm4
    vpslld  xmm4, xmm4, xmm3
    vmovdqu [rsi + rax*4], xmm4
    add     eax, 4
    jmp     1b
2:  vzeroupper
    ret

/* int aeasm_dither(const float* src /rdi/, int16_t* dst /rsi/, int n /edx/, uint32_t* state /rcx/) */
.globl aeasm_dither
.type aeasm_dither, @function
aeasm_dither:
    mov     r8d, [rcx]
    lea     r9, [rsp - 40]
    .irp j, 0, 4, 8, 12, 16, 20, 24, 28
    mov     [r9 + \j], r8d
    imul    r8d, r8d, 389569705
    add     r8d, 1196435762
    .endr
    vmovdqu ymm0, [r9]
    mov     eax, 1664525
    vmovd   xmm8, eax
    vpbroadcastd ymm8, xmm8
    mov     eax, 1013904223
    vmovd   xmm9, eax
    vpbroadcastd ymm9, xmm9
    mov     eax, 389569705
    vmovd   xmm10, eax
    vpbroadcastd ymm10, xmm10
    mov     eax, 1196435762
    vmovd   xmm11, eax
    vpbroadcastd ymm11, xmm11
    mov     eax, 2001863745
    vmovd   xmm12, eax
    vpbroadcastd ymm12, xmm12
    mov     eax, 2210837584
    vmovd   xmm13, eax
    vpbroadcastd ymm13, xmm13
    mov     eax, 0x33800000            /* 2^-24 */
    vmovd   xmm14, eax
    vbroadcastss ymm14, xmm14
    mov     eax, 0x3f000000            /* 0.5f */
    vmovd   xmm15, eax
    vbroadcastss ymm15, xmm15
    mov     eax, 0x46fffe00            /* 32767.0f */
    vmovd   xmm7, eax
    vbroadcastss ymm7, xmm7
    mov     eax, 32767
    vmovd   xmm6, eax
    vpbroadcastd ymm6, xmm6
    mov     eax, -32768
    vmovd   xmm5, eax
    vpbroadcastd ymm5, xmm5
    xor     eax, eax
1:  lea     r8d, [rax + 8]
    cmp     r8d, edx
    jg      2f
    vpmulld ymm1, ymm0, ymm8
    vpaddd  ymm1, ymm1, ymm9
    vpmulld ymm2, ymm0, ymm10
    vpaddd  ymm2, ymm2, ymm11
    vpsrld  ymm1, ymm1, 8
    vpsrld  ymm2, ymm2, 8
    vcvtdq2ps ymm1, ymm1
    vcvtdq2ps ymm2, ymm2
    vmulps  ymm1, ymm1, ymm14
    vmulps  ymm2, ymm2, ymm14
    vsubps  ymm1, ymm1, ymm15
    vsubps  ymm2, ymm2, ymm15
    vaddps  ymm1, ymm1, ymm2
    vmovups ymm3, [rdi + rax*4]
    vmulps  ymm3, ymm3, ymm7
    vaddps  ymm3, ymm3, ymm1
    vcvttps2dq ymm3, ymm3
    vpmaxsd ymm3, ymm3, ymm5
    vpminsd ymm3, ymm3, ymm6
    vpackssdw ymm3, ymm3, ymm3
    vpermq  ymm3, ymm3, 8
    vmovdqu [rsi + rax*2], xmm3
    vpmulld ymm0, ymm0, ymm12
    vpaddd  ymm0, ymm0, ymm13
    add     eax, 8
    jmp     1b
2:  test    eax, eax
    jz      3f
    vmovd   r8d, xmm0
    mov     [rcx], r8d
3:  vzeroupper
    ret

/* int aeasm_dsd_bitreverse(const uint8_t* src /rdi/, uint8_t* dst /rsi/, int n /edx/) */
.globl aeasm_dsd_bitreverse
.type aeasm_dsd_bitreverse, @function
aeasm_dsd_bitreverse:
    vbroadcasti128 ymm0, [rip + .Lrev]
    vpsllw  ymm1, ymm0, 4
    mov     ecx, 0x0f0f0f0f
    vmovd   xmm2, ecx
    vpbroadcastd ymm2, xmm2
    xor     eax, eax
1:  lea     r8d, [rax + 32]
    cmp     r8d, edx
    jg      2f
    vmovdqu ymm3, [rdi + rax]
    vpand   ymm4, ymm3, ymm2
    vpsrlw  ymm5, ymm3, 4
    vpand   ymm5, ymm5, ymm2
    vpshufb ymm4, ymm1, ymm4
    vpshufb ymm5, ymm0, ymm5
    vpor    ymm4, ymm4, ymm5
    vmovdqu [rsi + rax], ymm4
    add     eax, 32
    jmp     1b
2:  vzeroupper
    ret

/* int aeasm_dsd_native(const uint8_t* l /rdi/, const uint8_t* r /rsi/, int frames /edx/, uint8_t* out /rcx/) */
.globl aeasm_dsd_native
.type aeasm_dsd_native, @function
aeasm_dsd_native:
    xor     eax, eax
1:  lea     r8d, [rax + 8]
    cmp     r8d, edx
    jg      2f
    vmovdqu ymm0, [rdi + rax*4]
    vmovdqu ymm1, [rsi + rax*4]
    vpunpckldq ymm2, ymm0, ymm1
    vpunpckhdq ymm3, ymm0, ymm1
    vperm2i128 ymm4, ymm2, ymm3, 0x20
    vperm2i128 ymm5, ymm2, ymm3, 0x31
    vmovdqu [rcx + rax*8], ymm4
    vmovdqu [rcx + rax*8 + 32], ymm5
    add     eax, 8
    jmp     1b
2:  vzeroupper
    ret

/* int aeasm_dsd_dop4(const uint8_t* l /rdi/, const uint8_t* r /rsi/, int frames /edx/, uint8_t* out /rcx/, int counter /r8d/) */
.globl aeasm_dsd_dop4
.type aeasm_dsd_dop4, @function
aeasm_dsd_dop4:
    mov     r9d, 0x05000000
    mov     r10d, 0xFA000000
    test    r8d, 1
    jz      3f
    xchg    r9d, r10d
3:  shl     r10, 32
    or      r9, r10
    vmovq   xmm7, r9
    vpbroadcastq ymm7, xmm7
    mov     eax, 0x00FF0000
    vmovd   xmm5, eax
    vpbroadcastd ymm5, xmm5
    mov     eax, 0xFF00
    vmovd   xmm6, eax
    vpbroadcastd ymm6, xmm6
    xor     eax, eax
1:  lea     r8d, [rax + 8]
    cmp     r8d, edx
    jg      2f
    vpmovzxwd ymm0, [rdi + rax*2]
    vpmovzxwd ymm1, [rsi + rax*2]
    vpslld  ymm2, ymm0, 16
    vpand   ymm2, ymm2, ymm5
    vpand   ymm3, ymm0, ymm6
    vpor    ymm2, ymm2, ymm3
    vpor    ymm2, ymm2, ymm7
    vpslld  ymm3, ymm1, 16
    vpand   ymm3, ymm3, ymm5
    vpand   ymm4, ymm1, ymm6
    vpor    ymm3, ymm3, ymm4
    vpor    ymm3, ymm3, ymm7
    vpunpckldq ymm0, ymm2, ymm3
    vpunpckhdq ymm1, ymm2, ymm3
    vperm2i128 ymm2, ymm0, ymm1, 0x20
    vperm2i128 ymm3, ymm0, ymm1, 0x31
    vmovdqu [rcx + rax*8], ymm2
    vmovdqu [rcx + rax*8 + 32], ymm3
    add     eax, 8
    jmp     1b
2:  vzeroupper
    ret

/* int aeasm_dsd_dop3(const uint8_t* l /rdi/, const uint8_t* r /rsi/, int frames /edx/, uint8_t* out /rcx/, int counter /r8d/) */
.globl aeasm_dsd_dop3
.type aeasm_dsd_dop3, @function
aeasm_dsd_dop3:
    lea     r9, [rip + .Ldmke]
    lea     r10, [rip + .Ldmko]
    test    r8d, 1
    cmovnz  r9, r10
    vmovdqa xmm6, [r9]
    vmovdqa xmm7, [rip + .Ldidx]
    xor     eax, eax
1:  lea     r8d, [rax + 4]
    cmp     r8d, edx
    jg      2f
    vmovq   xmm0, [rdi + rax*2]
    vmovq   xmm1, [rsi + rax*2]
    vpunpcklwd xmm0, xmm0, xmm1
    vpsrldq xmm2, xmm0, 8
    vpshufb xmm0, xmm0, xmm7
    vpshufb xmm2, xmm2, xmm7
    vpor    xmm0, xmm0, xmm6
    vpor    xmm2, xmm2, xmm6
    lea     r9, [rax + rax*2]
    lea     r9, [rcx + r9*2]
    vmovq   [r9], xmm0
    vpextrd [r9 + 8], xmm0, 2
    vmovq   [r9 + 12], xmm2
    vpextrd [r9 + 20], xmm2, 2
    add     eax, 4
    jmp     1b
2:  vzeroupper
    ret

/* one channel, 16 frames: \d = (2*popcount(byte pair) - 16) * 1024 as 16 int16; clobbers ymm10 */
.macro DECCH d, p
    vmovdqu \d, [\p]
    vpand   ymm10, \d, ymm1
    vpsrlw  \d, \d, 4
    vpand   \d, \d, ymm1
    vpshufb ymm10, ymm0, ymm10
    vpshufb \d, ymm0, \d
    vpaddb  \d, \d, ymm10
    vpmaddubsw \d, \d, ymm2
    vpsubw  \d, \d, ymm3
    vpsllw  \d, \d, 11
.endm

/* int aeasm_dsd_decimate16(const uint8_t* l /rdi/, const uint8_t* r /rsi/, int frames /edx/, uint8_t* out /rcx/) */
.globl aeasm_dsd_decimate16
.type aeasm_dsd_decimate16, @function
aeasm_dsd_decimate16:
    vbroadcasti128 ymm0, [rip + .Lpc]
    mov     eax, 0x0f0f0f0f
    vmovd   xmm1, eax
    vpbroadcastd ymm1, xmm1
    mov     eax, 0x01010101
    vmovd   xmm2, eax
    vpbroadcastd ymm2, xmm2
    mov     eax, 0x00080008
    vmovd   xmm3, eax
    vpbroadcastd ymm3, xmm3
    xor     eax, eax
1:  lea     r8d, [rax + 16]
    cmp     r8d, edx
    jg      2f
    lea     r9, [rdi + rax*2]
    lea     r10, [rsi + rax*2]
    DECCH   ymm4, r9
    DECCH   ymm5, r10
    vpunpcklwd ymm6, ymm4, ymm5
    vpunpckhwd ymm7, ymm4, ymm5
    vperm2i128 ymm8, ymm6, ymm7, 0x20
    vperm2i128 ymm9, ymm6, ymm7, 0x31
    vmovdqu [rcx + rax*4], ymm8
    vmovdqu [rcx + rax*4 + 32], ymm9
    add     eax, 16
    jmp     1b
2:  vzeroupper
    ret

.section .note.GNU-stack,"",@progbits
