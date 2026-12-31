/* The echo canceller's arithmetic for the SH4's FPU: the transforms and loops that take most of libsse's time
 * (aec_sse_fast.c puts them in the place of its own) and of the echo delay tracker's (aec_delay.c). */
#ifndef CIC_AEC_FAST_H
#define CIC_AEC_FAST_H

/* The twiddles of a complex FFT of n = 4^p points with exp(+2 pi i j k / n), unscaled, whose passes are aac_k_r4 and
 * aac_k_r4_last (aac_fb_kernels.h); its arrays from aac_fb_alloc (aac_fb.h). */
#define AEC_FFT_PASSES 7
struct aec_fft {
    int n, passes;
    float *w[AEC_FFT_PASSES - 1];          /* the twiddles of every pass but the last */
};
int aec_fft_open(struct aec_fft *f, int n);          /* 0, or -1: not a power of 4 from 16 to 16384, or no memory */
void aec_fft_close(struct aec_fft *f);

/* libsse's real transform of 512 values. One thread at a time. */
#define AEC_REAL 512
int aec_real_open(void);                             /* 0, or -1: no memory. Once, before the others; kept */
void aec_real_forward(const float *x, float *spec);  /* spec: 257 complex values */
void aec_real_inverse(const float *spec, float *x);  /* x: half the sum over the whole spectrum */

/* The loops: aec_fast_sh4.S on the SH4, aec_fast.c's own C elsewhere. Complex values are (re, im). mac and mac_conj:
 * every array at 8 bytes. */
void aec_k_mac(float *sum, const float *a, const float *b, int n);        /* sum += a b */
void aec_k_mac_conj(float *sum, const float *a, const float *b, int n);   /* sum += a conj(b) */
/* For aec_sse_fast.c: libsse's filter, y = the sum of x[k] w[k], and its follower of a spectrum's magnitude */
void aec_k_filter(float *y, const float *const *x, const float *const *w, int blocks, int n);
void aec_k_smooth(const float *x, float *y, int n, float up, float down);
void aec_k_copy(float *dst, const float *src, int n);                      /* n pairs, bit for bit; at 4 bytes will do */
void aec_k_dot2(float *sum, const float *x, const float *y, const float *h, int n4);   /* sum[0]: x h, sum[1]: y h; 4 n4 each */

/* Column steps of the tracker's 16 x 1024 forward and 16 x 512 inverse transforms, and its fused band GCC-PHAT + Hermitian pack.
 * col16_fwd: n columns, 8 inputs from rows[0..7] (rows[7] may be NULL for zero) with rows 8..15 zero -> 16-pt DFT,
 *   multiplied by tl[c]^r (tl is (sin, cos) of 2 pi c / 16384), scattered to out[r * rs + c] (rs in complex values).
 * col16_inv: n columns, 16 inputs gathered from in[r * rs + c], multiplied by tl[c]^r (tl is (sin, cos) of 2 pi c / 8192),
 *   16-pt DFT -> outputs 0, 1, 2, 13, 14, 15 written contiguously to out[6 * c + 0..5].
 * phat_pack: n conjugate bin pairs; ptrs = {z1(+1, in-place U1), z1b(+1), z2n(-1), z2(-1, in-place U2), s1(+1), s2(-1)};
 *   hm and hr are (sin, cos). Every array at 8 bytes (hr at 4 bytes will do). */
void aec_k_col16_fwd(float *out, const float *const rows[8], const float *tl, int rs, int n);
void aec_k_col16_inv(float *out, const float *in, const float *tl, int rs, int n);
void aec_k_phat_pack(float *const ptrs[6], const float *hm, const float hr[2], int have_s, int n);

/* Fused in-place 256-point real FFT kernels for libsse's 512-point real transforms (zero scratch buffer, 1 KB quarter-wave
 * table tab: 64 pairs of (sin, cos) for W_256[0..63] followed by 64 pairs of 0.5*(cos, sin) for h[1..64]).
 * Every array at 8 bytes; dst and src must not alias. */
void aec_k_r256_fwd(float *spec, const float *x, const float *tab);
void aec_k_r256_inv(float *x, const float *spec, const float *tab);

#endif
