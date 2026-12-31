/* Fused filter + deferred weight adaptation for libsse's acoustic echo canceller.
 * Defers frame n's weight update (W[k] += G * conj(X[at - k])) into frame n+1's filter pass
 * (Y = sum X[at' - k] * W[k]), so X and W stream through cache once per frame instead of twice,
 * with identical floating-point rounding order. */
#ifndef CIC_AEC_SSE_FUSE_H
#define CIC_AEC_SSE_FUSE_H

#include <stdint.h>

/* Fused and masked kernels (aec_sse_fuse_sh4.S on SH4, C reference in aec_sse_fuse.c elsewhere).
 * For k = 0..blocks-1: w[k] += g * conj(xp[k + 1]) (skipped when g_mask bit is 0), then
 * y += xp[k] * w[k] (zeroed without reading X/W when both g_mask and w_mask bits are 0).
 * Every array 8-byte aligned, blocks > 0, 0 < n <= 259. */
void aec_k_filter_adapt(float *y, const float *const *xp, float *const *w, const float *g,
                        int blocks, int n, const uint32_t g_mask[3], const uint32_t w_mask[3]);
void aec_k_filter_masked(float *y, const float *const *x, const float *const *w,
                         int blocks, int n, const uint32_t w_mask[3]);
int aec_k_is_zero(const float *x, int n);

/* Sparse-masked gain spectrum, masked copy, and peak-block helpers. */
int aec_k_calc_g_masked(float *g, const float *e, const float *ref_pow, const float *floor_p,
                        const float *inv_pow, const float *mu, int n, uint32_t mask[3]);
void aec_k_copy_masked(float *dst, const float *src, const uint32_t mask[3], int n);
int aec_k_peak_bin_adapt(float *const *w, const float *const *xa, const float *g_bin, int off_bytes, int max_blocks);
int aec_k_peak_bin(float *const *w, int off_bytes, int max_blocks);

/* Hook implementations bound by aec_sse_fast.c. */
void aec_fuse_filter(float *const *x, float *const *w, float *y, int at, int n, int blocks);
void aec_fuse_adapt(float *const *x, float *const *w, const float *e, float *g,
                    const float *ref_pow, const float *floor_p, const float *inv_pow, const float *mu,
                    int at, int n, int blocks);
void aec_fuse_track_peak(float *const *w, int bin_lo, int bin_hi, int count,
                         int *cur_bin, int max_blocks, float *avg, float alpha);
void aec_fuse_copy(float *dst, const float *src, int n);
void aec_fuse_fill(float *dst, int n, float val);

/* Set the loaded libsse.so base address (call from aec_sse_fast_bind). */
void aec_fuse_init(uint8_t *base);

/* Drop all deferred adaptation slots and tracked zero masks without applying them
 * (call before sseCreate and after sseDeInit). */
void aec_fuse_forget(void);

/* Hook for sseProcess (0x0c0c0): compact 1-mic 1-ref hands-free fast path with full fallback. */
int aec_fuse_process(void *h_v, void *res_v, int16_t **mic_in, int16_t **recv_in, int16_t **ref_in);

/* Call before overwriting reference-ring slot `dst` if a hooked ref-update replaces the library's copy. */
void aec_fuse_before_ref_overwrite(float *dst);

#endif
