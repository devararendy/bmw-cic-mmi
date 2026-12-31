/* Rewritten scalar functions of libsse.so (hooked by aec_sse_fast.c).
 * Each function produces bit-identical results to the library's compiled code. */
#ifndef CIC_AEC_SSE_LIB_H
#define CIC_AEC_SSE_LIB_H

#include <stdint.h>

/* Set the loaded libsse.so base address (call from aec_sse_fast_bind). */
void aec_sse_lib_init(uint8_t *base);

/* Direct SH-4A assembly hooks (aec_sse_lib_sh4.S on SH4, C equivalents in aec_sse_lib.c elsewhere). */
void aec_k_vmul(float *dst, const float *a, const float *b, int n);                                   /* 0x136c4 */
void aec_k_vmac(float *dst, const float *a, const float *b, int n);                                   /* 0x13b78 */
void aec_k_csub(float *dst, const float *a, const float *b, int n);                                   /* 0x35d92 */
void aec_k_cpow(float *dst, const float *x, int n);                                                   /* 0x35c68 */
void aec_k_cpow_add(float *dst, const float *x, int n);                                               /* 0x35cb8 */
void aec_k_fastlog(const float *src, float *dst, int n);                                              /* 0x24f0c */
void aec_k_fastexp(const float *src, float *dst, int n);                                              /* 0x2509c */
void aec_k_band_ramp(int start, int end, const float *a, const float *b,                              /* 0x28edc */
                     float *out, int flag, float f1, float f2, float f3, float f4, float f5, float step);
int aec_k_rms16(const int16_t *x, int n);                                                             /* 0x26900 */
void aec_k_clip_stats(const int16_t *x, int n, int16_t thresh, int16_t *out_clips, int32_t *stats);   /* 0x260d8 */
void aec_k_f2s16_zero(float *ring, int pos, int n1, int total, int16_t *out, float lim);              /* 0x13d44 */
void aec_k_step_size(const float *a, const float *b, const float *c, float *out, int n, int extra);   /* 0x11484 */
void aec_k_mic_nf(const float *a, const float *b, float *nf, int frame_cnt, int n,                    /* 0x10acc */
                  float up_mult, float dn_alpha);
void aec_k_aec_gain(const float *ref_mag, const float *echo_mag, const float *ref_scaled,             /* 0x10400 */
                    const float *inv_ref_mag, const float *err_mag, const float *mic_nf,
                    const float *ref_nf, float *echo_gain, float *erle_arr, const int *cnt_ptr,
                    int n, const void *cfg, float up_mult, float dn_alpha, float dtd_val);
void aec_k_subband_stats(const void *st, const void *bands_hdr, uint32_t frame_idx,                   /* 0x28f94 */
                         const float *in_14, const float *in_10, const float *st_0, const float *st_8);

/* C + SH-4A assembly hooks (aec_sse_lib.c). */
void aec_lib_ref_update(const float *x_new, float *const *x_ring, float *power_sum,                   /* 0x10b74 */
                        float *inv_power, int *rot_bin, int slot, int n, int blocks, int do_inv);
void aec_lib_sparse_filter(const float *const *x_ring, const float *const *w_arr, float *out,         /* 0x10cbc */
                           const int *bins, int slot, int n, int blocks);
void aec_lib_sparse_adapt(const float *const *x_ring, float *const *w_arr, const float *err,          /* 0x0ffe0 */
                          const float *arr_cmp2, const float *arr_cmp1, const float *arr_thresh2,
                          const float *arr_thresh1, const float *inv_power, const int *bins,
                          int slot, int n, const void *cfg);
int aec_lib_spec_stats(const float *X, const void *state, const void *cfg, void **out_ptrs);          /* 0x28308 */
int aec_lib_nr_rae(const float *mic_spec, const float *in_spec, int flag_r6, int nr_on,               /* 0x22848 */
                   int rae_on, const void *in_info_v, void *st_v, float **out_spec_ptr);
int aec_lib_analysis(const int16_t *in_pcm, int use_hpf, void *st_v, void *out_v);                    /* 0x11c00 */
int aec_lib_synthesis(const float *in_spec, int use_lpf, int use_agc, int write_out,                  /* 0x12838 */
                      void *agc_arg, void *st_v, int16_t **out_pcm_ptr);
void aec_lib_far_vad(const float *ref_spec, float *mag1, float *inv_mag, float *mag2,                 /* 0x0fd5c */
                     float *noise_floor, int16_t *vad_cnt, int16_t *sil_cnt, float *out_energy,
                     int n_bins, int frame_cnt, int frame_ms_i, const void *cfg_v,
                     const void *ref_info_v, float *work_buf);
void aec_lib_dtd(const float *spec_a, const float *spec_b, const float *spec_c, float *peak_arr,      /* 0x10eac */
                 float *out_dtd, float *out_f6c, const float *noise_floor, int16_t *dtd_timer,
                 int frame_ms_i, float *const *ring_a, float *const *ring_b, int *ring_idx,
                 int start_bin, int end_bin, const void *cfg_v, uint8_t *flag_arr, float f_arg);
int aec_lib_noise_est(uint32_t frame_idx, const void *in_info_v, void *st_v, float **out_ptrs);       /* 0x29268 */
int aec_lib_aec_process(float *const *mic_specs, float *const *ref_specs,                             /* 0x0e828 */
                        const void *in_info_v, void *st_v, void *out_info_v);

#endif
