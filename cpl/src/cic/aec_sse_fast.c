/* aec_sse_fast.h. Selected functions of the library are entered at a jump through a word each, which lie behind its data:
 * the second segment's size in memory is raised by them, so the loader maps them as zeros. */
#include "aec_sse_fast.h"

#include <string.h>

#include "aec_fast.h"
#include "aec_sse_fuse.h"
#include "aec_sse_lib.h"

#define FILE_SIZE 278528
#define FILE_SUM 0x1c18addau               /* SSE (float) 2.7.2.10001, all but PADDR */
#define PADDR0 0x40                        /* p_paddr of the two loaded segments: differs from one CIC version to another */
#define PADDR1 0x60
#define DATA_VADDR 0x42d14
#define DATA_MEMSZ_AT 0x68
#define DATA_SIZE 0x45c
#define SLOTS (DATA_VADDR + DATA_SIZE)
#define STUB 16

enum {
    FORWARD, INVERSE, MAC, MAC_CONJ, FILTER, SMOOTH, COPY, ADAPT, PEAK, FILL,
    VMUL, VMAC, CSUB, CPOW, CPOW_ADD, FASTLOG, FASTEXP, BAND_RAMP,
    RMS16, CLIP_STATS, REF_UPDATE, SPARSE_FILTER, SPARSE_ADAPT,
    F2S16_ZERO, SPEC_STATS, NR_RAE, ANALYSIS, SYNTHESIS,
    STEP_SIZE, FAR_VAD, DTD,
    MIC_NF, AEC_GAIN, SUBBAND_STATS, NOISE_EST, AEC_PROCESS, PROCESS,
    COUNT
};
static const uint32_t entry[COUNT] = {
    0x36410, 0x364a4, 0x35ef4, 0x35ffc, 0x10da4, 0x10e24, 0x35d60, 0x10140, 0x10530, 0x35f80,
    0x136c4, 0x13b78, 0x35d92, 0x35c68, 0x35cb8, 0x24f0c, 0x2509c, 0x28edc,
    0x26900, 0x260d8, 0x10b74, 0x10cbc, 0x0ffe0,
    0x13d44, 0x28308, 0x22848, 0x11c00, 0x12838,
    0x11484, 0x0fd5c, 0x10eac,
    0x10acc, 0x10400, 0x28f94, 0x29268, 0x0e828, 0x0c0c0
};

static uint32_t get32(const uint8_t *p)
{
    return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static void put32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16);
    p[3] = (uint8_t)(v >> 24);
}

/* 4-byte aligned: mova 1f,r0; mov.l 1f,r1; mov.l @(r0,r1),r0; jmp @r0; nop; nop; 1: .long slot - 1b (16 bytes)
 * 2-byte aligned: mova @(8,pc),r0; mov.l @(4,pc),r1; mov.l @(r0,r1),r0; jmp @r0; nop; .long slot - (entry + 10) (14 bytes) */
static void stub(uint8_t *p, int i)
{
    if (entry[i] & 2) {
        static const uint8_t code2[10] = {0x02, 0xc7, 0x01, 0xd1, 0x1e, 0x00, 0x2b, 0x40, 0x09, 0x00};
        memcpy(p, code2, sizeof(code2));
        put32(p + sizeof(code2), SLOTS + 4 * (uint32_t)i - (entry[i] + (uint32_t)sizeof(code2)));
    } else {
        static const uint8_t code[STUB - 4] = {0x02, 0xc7, 0x02, 0xd1, 0x1e, 0x00, 0x2b, 0x40, 0x09, 0x00, 0x09, 0x00};
        memcpy(p, code, sizeof(code));
        put32(p + sizeof(code), SLOTS + 4 * (uint32_t)i - (entry[i] + (uint32_t)sizeof(code)));
    }
}

int aec_sse_fast_patch(uint8_t *file, size_t size)
{
    uint32_t sum = 2166136261u;
    size_t i;
    if (size != FILE_SIZE)
        return -1;
    for (i = 0; i < size; i++)
        sum = (sum ^ ((i & ~(size_t)3) == PADDR0 || (i & ~(size_t)3) == PADDR1 ? 0 : file[i])) * 16777619u;
    if (sum != FILE_SUM)
        return -1;
    put32(file + PADDR0, 0);                /* as in a file the linker wrote: the virtual addresses */
    put32(file + PADDR1, DATA_VADDR);
    put32(file + DATA_MEMSZ_AT, DATA_SIZE + 4 * COUNT);
    for (i = 0; i < COUNT; i++)
        stub(file + entry[i], (int)i);      /* the first segment lies in the file as in memory */
    return 0;
}

static int g_failed;

int aec_sse_fast_failed(void)
{
    return g_failed;
}

void aec_sse_fast_forget(void)
{
    aec_fuse_forget();
}

/* The library's signatures; ctx holds its own work array, n is the transform's size. */
static void forward(void *ctx, unsigned n, const float *x, float *spec)
{
    (void)ctx;
    if (n == AEC_REAL) {
        aec_real_forward(x, spec);
    } else {
        g_failed = 1;
        memset(spec, 0, sizeof(float) * (n + 2));
    }
}

static void inverse(void *ctx, unsigned n, const float *spec, float *x)
{
    (void)ctx;
    if (n == AEC_REAL) {
        aec_real_inverse(spec, x);
    } else {
        g_failed = 1;
        memset(x, 0, sizeof(float) * n);
    }
}

static int at8(const float *a, const float *b, const float *c)
{
    return (((uintptr_t)a | (uintptr_t)b | (uintptr_t)c) & 7) == 0;
}

static void mac(float *sum, const float *a, const float *b, int n)
{
    if (at8(sum, a, b)) {
        if (n > 0)
            aec_k_mac(sum, a, b, n);
        return;
    }
    for (; n > 0; n--, sum += 2, a += 2, b += 2) {
        sum[0] += a[0] * b[0] - a[1] * b[1];
        sum[1] += a[0] * b[1] + a[1] * b[0];
    }
}

static void mac_conj(float *sum, const float *a, const float *b, int n)
{
    if (at8(sum, a, b)) {
        if (n > 0)
            aec_k_mac_conj(sum, a, b, n);
        return;
    }
    for (; n > 0; n--, sum += 2, a += 2, b += 2) {
        sum[0] += a[0] * b[0] + a[1] * b[1];
        sum[1] += a[1] * b[0] - a[0] * b[1];
    }
}

int aec_sse_fast_bind(uint8_t *base)
{
    uint8_t want[STUB];
    void **slots = (void **)(void *)(base + SLOTS);
    int i;
    for (i = 0; i < COUNT; i++) {
        size_t len = (entry[i] & 2) ? 14 : STUB;
        stub(want, i);
        if (memcmp(base + entry[i], want, len) != 0)
            return -1;
    }
    if (get32(base + DATA_MEMSZ_AT) != DATA_SIZE + 4 * COUNT || aec_real_open() != 0)
        return -1;
    aec_sse_lib_init(base);
    aec_fuse_init(base);
    slots[FORWARD] = (void *)forward;
    slots[INVERSE] = (void *)inverse;
    slots[MAC] = (void *)mac;
    slots[MAC_CONJ] = (void *)mac_conj;
    slots[FILTER] = (void *)aec_fuse_filter;
    slots[SMOOTH] = (void *)aec_k_smooth;
    slots[COPY] = (void *)aec_fuse_copy;
    slots[ADAPT] = (void *)aec_fuse_adapt;
    slots[PEAK] = (void *)aec_fuse_track_peak;
    slots[FILL] = (void *)aec_fuse_fill;
    slots[VMUL] = (void *)aec_k_vmul;
    slots[VMAC] = (void *)aec_k_vmac;
    slots[CSUB] = (void *)aec_k_csub;
    slots[CPOW] = (void *)aec_k_cpow;
    slots[CPOW_ADD] = (void *)aec_k_cpow_add;
    slots[FASTLOG] = (void *)aec_k_fastlog;
    slots[FASTEXP] = (void *)aec_k_fastexp;
    slots[BAND_RAMP] = (void *)aec_k_band_ramp;
    slots[RMS16] = (void *)aec_k_rms16;
    slots[CLIP_STATS] = (void *)aec_k_clip_stats;
    slots[REF_UPDATE] = (void *)aec_lib_ref_update;
    slots[SPARSE_FILTER] = (void *)aec_lib_sparse_filter;
    slots[SPARSE_ADAPT] = (void *)aec_lib_sparse_adapt;
    slots[F2S16_ZERO] = (void *)aec_k_f2s16_zero;
    slots[SPEC_STATS] = (void *)aec_lib_spec_stats;
    slots[NR_RAE] = (void *)aec_lib_nr_rae;
    slots[ANALYSIS] = (void *)aec_lib_analysis;
    slots[SYNTHESIS] = (void *)aec_lib_synthesis;
    slots[STEP_SIZE] = (void *)aec_k_step_size;
    slots[FAR_VAD] = (void *)aec_lib_far_vad;
    slots[DTD] = (void *)aec_lib_dtd;
    slots[MIC_NF] = (void *)aec_k_mic_nf;
    slots[AEC_GAIN] = (void *)aec_k_aec_gain;
    slots[SUBBAND_STATS] = (void *)aec_k_subband_stats;
    slots[NOISE_EST] = (void *)aec_lib_noise_est;
    slots[AEC_PROCESS] = (void *)aec_lib_aec_process;
    slots[PROCESS] = (void *)aec_fuse_process;
    return 0;
}
