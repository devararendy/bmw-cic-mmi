/* Rewritten scalar functions of libsse.so (hooked by aec_sse_fast.c). Each function produces
 * bit-identical floating-point and integer results to the library's compiled code while reducing
 * instructions, cache misses, and call overhead. SH-4A assembly loops live in aec_sse_lib_sh4.S. */
#include "aec_sse_lib.h"

#include <math.h>
#include <stdint.h>
#include <string.h>

#include "aec_sse_fuse.h"

#define MAX_BLOCKS 64

static uint8_t *g_lib_base;
static float g_scratch[520] __attribute__((aligned(32)));
static const float *g_nr_alias_key;
static const float *g_nr_alias_buf;
static const float *g_st4_alias_key;
static const float *g_st4_alias_buf;
static const void *g_rae_ones_st;
static uint32_t g_rae_ones_fc;

static inline uint32_t f2u(float f) { uint32_t u; memcpy(&u, &f, 4); return u; }
static inline float u2f(uint32_t u) { float f; memcpy(&f, &u, 4); return f; }

void aec_sse_lib_init(uint8_t *base)
{
    g_lib_base = base;
    g_nr_alias_key = NULL;
    g_nr_alias_buf = NULL;
    g_st4_alias_key = NULL;
    g_st4_alias_buf = NULL;
    g_rae_ones_st = NULL;
    g_rae_ones_fc = 0;
}

struct nr_gain_args {
    const float *sig_pow;
    const float *mic_spec;
    const float *noise_pow;
    const float *prev_gain;
    float *cur_gain;
    float *out_gain;
    uint32_t cutoff_bin;
    uint32_t n_bins;
    int warm;
    float over_sub;
    float slope;
    float ceil_val;
    float gain_floor;
};

struct rae_gain_args {
    const float *in1c;
    const float *in04;
    const float *in14;
    float *rae_buf1;
    float *rae_buf2;
    int n_bins;
    int flag_s;
    float clip_val;
    float rae_mult;
    float f0;
    float f11;
    float f7;
    float f10;
};

/* SH-4A assembly kernels (aec_sse_lib_sh4.S) or host C equivalents below. */
void aec_k_vmul(float *dst, const float *a, const float *b, int n);
void aec_k_vmac(float *dst, const float *a, const float *b, int n);
void aec_k_csub(float *dst, const float *a, const float *b, int n);
void aec_k_cpow(float *dst, const float *x, int n);
void aec_k_cpow_add(float *dst, const float *x, int n);
void aec_k_fastlog(const float *src, float *dst, int n);
void aec_k_fastexp(const float *src, float *dst, int n);
void aec_k_band_ramp(int start, int end, const float *a, const float *b,
                     float *out, int flag, float f1, float f2, float f3, float f4, float f5, float step);
int aec_k_rms16(const int16_t *x, int n);
void aec_k_clip_stats(const int16_t *x, int n, int16_t thresh, int16_t *out_clips, int32_t *stats);
void aec_k_ref_update(float *x_old, const float *x_new, float *power_sum, float *inv_power, int n, int do_inv);
void aec_k_sparse_filter(float *out, const float *const *xs, const float *const *ws,
                         const int *bins, int n, int blocks);
void aec_k_sparse_adapt_bin(const float *const *xs, float *const *ws, int idx8, int j8,
                            int blocks, float er, float ei);
void aec_k_f2s16_zero(float *ring, int pos, int n1, int total, int16_t *out, float lim);
void aec_k_spec_stats(const float *X, float *power, float *mag, float *log_power,
                      int n, int init_flag, float up, float down);
void aec_k_nr_gain(const struct nr_gain_args *a);
void aec_k_rae_gain(const struct rae_gain_args *a);
struct nr_apply_args {
    const float *in_spec;
    float *out_spec;
    const float *rae_buf2;
    const float *nr_src;
    const float *post_gain;
    const float *in_04;
    const float *in_10;
    uint32_t *seed_ptr;
    int start_bin;
    int end_bin;
    int total_bins;
    int flags;
    float min_comb;
    float cng_f0;
    float cng_f11;
    float cng_f10;
};

void aec_k_cng_bin(uint32_t *seed_ptr, float *out_pair, float amp);
void aec_k_nr_post_smooth(const float *in_04, float *work, int n_bins,
                          float a_fwd, float b_fwd, float a_bwd, float b_bwd);
struct ana_ingest_args {
    const int16_t *in_pcm;
    float *ring_p1;
    float *ring_p2;
    int n1;
    int n2;
    int thresh;
    int16_t *out_clips;
    int32_t *stats;
};

void aec_k_nr_apply_fast(const struct nr_apply_args *a);
int aec_k_ana_ingest(const struct ana_ingest_args *a);
int aec_k_ana_dc_check(float *spec, int n_bins, float dc_thresh);
struct dtd_p1_args {
    const float *spec_a;
    const float *spec_b;
    const float *spec_c;
    const float *noise_floor;
    float *cur_a;
    float *cur_b;
    int *out_last_j;
    int start_bin;
    int end_bin;
    float nf_scale;
    float nf_min;
    float th_b;
    float smooth_a;
};

struct dtd_p2_args {
    const float *cur_a;
    const float *cur_b;
    const float *prev_a;
    const float *prev_b;
    float *peak_arr;
    int count;
    float ratio_hi;
    float ratio_lo;
    float peak_decay;
    float th0;
    float th1;
    float th2;
    float th3;
};

struct far_vad_mag_args {
    const float *ref_spec;
    float *mag1;
    float *inv_mag;
    float *mag2;
    int n_bins;
    int do_inv;
    float u1;
    float d1;
    float u2;
    float d2;
};

struct aec_err_smooth_args {
    const float *mic;
    const float *echo_spec;
    float *err_spec;
    float *err_mag;
    float *mic_mag;
    float *mic_nf;
    int n_bins;
    int total_bins;
    int frame_cnt;
    float u_err;
    float d_err;
    float u_mic;
    float d_mic;
    float nf_up;
    float nf_dn;
};

struct aec_post_args {
    float *out_4;
    const float *echo_spec;
    const float *erle;
    const float *ref_mag;
    const float *echo_gain;
    float *err_spec;
    const float *mic_spec;
    const float *ref_nf;
    int32_t *div_cnt;
    int n_bins;
};

int aec_k_syn_out(float *ring_p1, int n1, float *ring_p2, int n2, int16_t *out_pcm, float scale, float lim);
void aec_k_step_size(const float *a, const float *b, const float *c, float *out, int n, int extra);
void aec_k_far_vad_mag(const struct far_vad_mag_args *a);
void aec_k_far_vad_bwd_sum(const float *mag1, float *work, const float *nf, int n,
                           int b0, int b1, float *sums, float alpha);
void aec_k_far_vad_nf(const float *work, float *nf, int n, float up_mult, float dn_alpha);
int aec_k_dtd_pass1(const struct dtd_p1_args *a);
struct noise_tail_args {
    float *st_0;
    const float *st_c;
    float *out_log;
    float *st_4;
    float *st_8;
    float *st_10;
    const float *in_14;
    int n_bins;
};

struct noise_ramp_tail_args {
    float *st_0;
    float *out_log;
    float *st_4;
    float *st_8;
    float *st_10;
    const float *in_14;
    int start;
    int end;
    int flag;
    float f1;
    float f2;
    float f3;
    float f4;
    float f5;
    float step;
};

void aec_k_dtd_pass2(const struct dtd_p2_args *a, int counts[5]);
void aec_k_mic_nf(const float *a, const float *b, float *nf, int frame_cnt, int n, float up_mult, float dn_alpha);
void aec_k_aec_gain(const float *ref_mag, const float *echo_mag, const float *ref_scaled,
                    const float *inv_ref_mag, const float *err_mag, const float *mic_nf,
                    const float *ref_nf, float *echo_gain, float *erle_arr, const int *cnt_ptr,
                    int n, const void *cfg, float up_mult, float dn_alpha, float dtd_val);
void aec_k_subband_stats(const void *st, const void *bands_hdr, uint32_t frame_idx,
                         const float *in_14, const float *in_10, const float *st_0, const float *st_8);
void aec_k_noise_tail(const struct noise_tail_args *a);
void aec_k_noise_ramp_tail(const struct noise_ramp_tail_args *a);
void aec_k_scale_inplace(float *dst, int n, float scale);
void aec_k_scale_copy(float *dst, const float *src, int n, float scale);
void aec_k_aec_echo_smooth_vad(const float *echo_spec, float *echo_mag, const float *erle,
                               const float *mic_mag, const float *mic_nf, int n,
                               float u, float d, float *sums);
void aec_k_aec_err_smooth_nf(const struct aec_err_smooth_args *a);
void aec_k_aec_sh_err_smooth(const float *mic, const float *sh_echo, float *sh_err,
                             float *sh_err_mag, const int *sh_bins, int sh_n, float u, float d);
void aec_k_aec_post(const struct aec_post_args *a);

typedef void (*tap_fn_t)(uint32_t id, int ch, uint32_t count, int type, void *data, void *user);

static void call_tap(void *tap, uint32_t count, int type, void *data)
{
    if (!tap)
        return;
    {
        uint16_t id = *(const uint16_t *)((const uint8_t *)tap + 8);
        void *user = *(void *const *)((const uint8_t *)tap + 4);
        tap_fn_t fn = *(const tap_fn_t *)tap;
        fn((uint32_t)id, 0, count, type, data, user);
    }
}

/* Hook 0x10b74: update reference spectrum ring, running power_sum, rotating bin, and inv_power. */
void aec_lib_ref_update(const float *x_new, float *const *x_ring, float *power_sum, float *inv_power,
                        int *rot_bin, int slot, int n, int blocks, int do_inv)
{
    float *x_old = x_ring[slot];
    int k, b;
    float s = 0.0f;

    if (n > 0) {
        aec_fuse_before_ref_overwrite(x_old);
        aec_k_ref_update(x_old, x_new, power_sum, inv_power, n, do_inv);
    }

    k = *rot_bin - 1;
    if (k < 0 || k >= n)
        k = n - 1;
    *rot_bin = k;
    for (b = 0; b < blocks; b++) {
        const float *xb = x_ring[b] + 2 * k;
        s += xb[0] * xb[0] + xb[1] * xb[1];
    }
    power_sum[k] = s;
    if (do_inv && n > 0)
        inv_power[k] = (s < 1.0f) ? 0.0f : (1.0f / s);
}

/* Hook 0x10cbc: sparse sub-filter convolution over ring buffer. */
void aec_lib_sparse_filter(const float *const *x_ring, const float *const *w_arr, float *out,
                           const int *bins, int slot, int n, int blocks)
{
    const float *xs[MAX_BLOCKS];
    int b, i;
    if (n <= 0)
        return;
    if (blocks <= MAX_BLOCKS) {
        for (b = 0, i = slot; b < blocks; b++, i = i ? i - 1 : blocks - 1)
            xs[b] = x_ring[i];
        aec_k_sparse_filter(out, xs, w_arr, bins, n, blocks);
        return;
    }
    for (i = 0; i < 2 * n; i++)
        out[i] = 0.0f;
    for (b = 0, i = slot; b < blocks; b++, i = i ? i - 1 : blocks - 1) {
        const float *x = x_ring[i], *w = w_arr[b];
        int j;
        for (j = 0; j < n; j++) {
            int idx = bins[j];
            float xr = x[2 * idx], xi = x[2 * idx + 1];
            float wr = w[2 * j], wi = w[2 * j + 1];
            out[2 * j] += xr * wr - xi * wi;
            out[2 * j + 1] += xi * wr + xr * wi;
        }
    }
}

/* Hook 0x0ffe0: sparse sub-filter adaptation. */
void aec_lib_sparse_adapt(const float *const *x_ring, float *const *w_arr, const float *err,
                          const float *arr_cmp2, const float *arr_cmp1, const float *arr_thresh2,
                          const float *arr_thresh1, const float *inv_power, const int *bins,
                          int slot, int n, const void *cfg)
{
    const float *xs[MAX_BLOCKS];
    int blocks = *(const int *)cfg;
    float th1_scale = *(const float *)((const uint8_t *)cfg + 0xc);
    float th2_scale = *(const float *)((const uint8_t *)cfg + 0x10);
    int b, i, j;

    if (blocks <= 0 || n <= 0)
        return;
    if (blocks <= MAX_BLOCKS) {
        for (b = 0, i = slot; b < blocks; b++, i = i ? i - 1 : blocks - 1)
            xs[b] = x_ring[i];
        for (j = 0; j < n; j++) {
            int idx = bins[j];
            float er = 0.0f, ei = 0.0f;
            if (arr_cmp1[idx] > arr_thresh1[idx] * th1_scale ||
                arr_cmp2[idx] > arr_thresh2[idx] * th2_scale) {
                float g = inv_power[idx];
                er = err[2 * j] * g;
                ei = err[2 * j + 1] * g;
            }
            aec_k_sparse_adapt_bin(xs, w_arr, idx * 8, j * 8, blocks, er, ei);
        }
        return;
    }
    for (j = 0; j < n; j++) {
        int idx = bins[j];
        float er = 0.0f, ei = 0.0f;
        if (arr_cmp1[idx] > arr_thresh1[idx] * th1_scale ||
            arr_cmp2[idx] > arr_thresh2[idx] * th2_scale) {
            float g = inv_power[idx];
            er = err[2 * j] * g;
            ei = err[2 * j + 1] * g;
        }
        for (b = 0, i = slot; b < blocks; b++, i = i ? i - 1 : blocks - 1) {
            const float *x = x_ring[i] + 2 * idx;
            float *w = w_arr[b] + 2 * j;
            w[0] += er * x[0] + ei * x[1];
            w[1] += ei * x[0] - er * x[1];
        }
    }
}

/* Hook 0x28308: single-pass |X|^2 + mag smooth + fastlog. */
int aec_lib_spec_stats(const float *X, const void *state, const void *cfg, void **out_ptrs)
{
    const uint8_t *c = (const uint8_t *)cfg;
    int n = *(const int *)c;
    float up = *(const float *)(c + 4);
    float down = *(const float *)(c + 8);
    float *power = *(float *const *)(c + 0x0c);
    float *mag = *(float *const *)(c + 0x10);
    float *log_power = *(float *const *)(c + 0x14);
    void *const *taps = *(void *const *const *)(c + 0x18);
    int init_flag = *(const int *)((const uint8_t *)state + 0x28);

    if (!taps && n <= 130) {
        power = g_scratch;
        log_power = g_scratch + 130;
    }
    aec_k_spec_stats(X, power, mag, log_power, n, init_flag, up, down);
    out_ptrs[0] = power;
    out_ptrs[1] = mag;
    out_ptrs[2] = log_power;
    if (taps) {
        call_tap(taps[0], (uint32_t)n, 6, power);
        call_tap(taps[1], (uint32_t)n, 6, mag);
        call_tap(taps[9], (uint32_t)n, 6, log_power);
    }
    return 0;
}

static inline float rd_f(const uint8_t *p, int off) { return *(const float *)(p + off); }
static inline uint32_t rd_u32(const uint8_t *p, int off) { return *(const uint32_t *)(p + off); }
static inline int rd_i32(const uint8_t *p, int off) { return *(const int *)(p + off); }
static inline void *rd_p(const uint8_t *p, int off) { return *(void *const *)(p + off); }

static void __attribute__((noinline))
aec_lib_nr_post_cold(uint8_t *st, const float *in_04, float *post_gain, uint32_t n_bins)
{
    float *work = (float *)rd_p(st, 0xb4);
    uint32_t frame_cnt = rd_u32(st, 0xc0);
    uint32_t *rot_p = (uint32_t *)(st + 0xc4);
    uint32_t rot = *rot_p;
    float a_fwd = rd_f(st, 0x20), b_fwd = 1.0f - a_fwd;
    float a_bwd = rd_f(st, 0x24), b_bwd = 1.0f - a_bwd;
    int i;

    if (n_bins >= 2)
        aec_k_nr_post_smooth(in_04, work, (int)n_bins, a_fwd, b_fwd, a_bwd, b_bwd);
    else if (n_bins == 1)
        work[0] = in_04[0] * 0.5f;

    if (frame_cnt > rd_u32(st, 0x08)) {
        float c_up = rd_f(st, 0x28), om_up = 1.0f - c_up;
        float c_dn = rd_f(st, 0x2c), om_dn = 1.0f - c_dn;
        post_gain[0] = 1.0f;
        for (i = 0; i < 20; i++) {
            float r, g;
            rot++;
            if (rot >= n_bins)
                rot = 1;
            r = work[rot] / (in_04[rot] + 1e-10f);
            if (r > 3.0f)
                r = 3.0f;
            g = post_gain[rot];
            g = (r > g) ? (g * om_up + r * c_up) : (g * om_dn + r * c_dn);
            if (!(g > 1.0f))
                g = 1.0f;
            post_gain[rot] = g;
        }
        *rot_p = rot;
    } else {
        for (i = 0; i < 20; i++) {
            rot++;
            if (rot >= n_bins)
                rot = 0;
            post_gain[rot] = 1.0f;
        }
        *rot_p = rot;
    }
}

static void __attribute__((noinline))
aec_lib_nr_apply_taps(const float *in_spec, float *out_spec, const float *rae_buf2,
                      const float *nr_src, const float *post_gain, const float *in_04,
                      const float *in_10, uint32_t *seed_ptr, uint8_t *cng_flags,
                      int start_bin, int end_bin, int total_bins, uint32_t n_bins,
                      int flag_1c, int has_post, int do_cng, int rae_on, int both_on,
                      float min_comb, float cng_f0, float cng_f11, float cng_f10)
{
    int i;
    for (i = start_bin; i < end_bin; i++) {
        float r2 = rae_buf2[i];
        float g = r2 * nr_src[i];
        if (!flag_1c && !(g > min_comb))
            g = min_comb;
        if (has_post)
            g *= post_gain[i];
        if (do_cng) {
            int trig = 0;
            if (rae_on) {
                if (0.01f > r2)
                    trig = 1;
                else if (0.1f > r2 && (in_04[i] * cng_f11) > (in_10[i] * r2))
                    trig = 1;
            }
            if (!trig && both_on && cng_f10 > g && (in_04[i] * cng_f10) > (in_10[i] * g))
                trig = 1;
            cng_flags[i] = (uint8_t)trig;
            if (trig) {
                float amp = (in_04[i] * post_gain[i]) * cng_f0;
                aec_k_cng_bin(seed_ptr, out_spec + 2 * i, amp);
                continue;
            }
        }
        out_spec[2 * i] = in_spec[2 * i] * g;
        out_spec[2 * i + 1] = in_spec[2 * i + 1] * g;
    }
    if (!do_cng)
        memset(cng_flags, 0, n_bins);
    for (i = 0; i < 2 * start_bin; i++)
        out_spec[i] = 0.0f;
    for (i = 2 * end_bin; i < 2 * total_bins; i++)
        out_spec[i] = 0.0f;
}

static void __attribute__((noinline))
aec_lib_nr_taps_cold(void *const *taps, uint8_t *st, uint32_t n_bins, float *out_spec,
                     float *rae_buf1, float *rae_buf2, float *gain_floor, float *gain_scale)
{
    call_tap(taps[2], rd_u32(st, 4), 9, out_spec);
    if (rae_buf1)
        call_tap(taps[1], n_bins, 6, rae_buf1);
    call_tap(taps[6], n_bins, 6, rae_buf2);
    call_tap(taps[3], 1, 6, gain_floor);
    call_tap(taps[4], n_bins, 1, rd_p(st, 0xe0));
    call_tap(taps[5], 1, 6, gain_scale);
}

static void __attribute__((noinline))
aec_lib_nr_rae_small_cold(const float *in1c, const float *in_04, const float *sig_pow,
                          float *rae_buf1, float *rae_buf2, int n_bins, int flag_s,
                          float clip_val, float f6)
{
    int i;
    for (i = 0; i < n_bins; i++) {
        float rb = (rae_buf1[i] > 0.25f) ? rae_buf1[i] : 0.25f;
        float v = in1c[i];
        float g;
        if (flag_s && v > in_04[i])
            v = clip_val;
        g = 1.0f - ((v * v) / (sig_pow[i] * rb + 1e-10f)) * f6;
        if (0.001f > g)
            g = 0.001f;
        else if (g > 0.7f)
            g = 1.0f;
        rae_buf1[i] = g;
        rae_buf2[i] = rb;
    }
}

/* Hook 0x22848: NR + RAE gain computation, spectral gain apply, and comfort noise. */
int aec_lib_nr_rae(const float *mic_spec, const float *in_spec, int flag_r6, int nr_on,
                   int rae_on, const void *in_info_v, void *st_v, float **out_spec_ptr)
{
    const uint8_t *in_info = (const uint8_t *)in_info_v;
    uint8_t *st = (uint8_t *)st_v;
    float gain_floor = 1.0f, gain_scale = 1.0f, over_sub = 1.0f;
    int both_on = (rae_on != 0 && nr_on != 0);
    int flag_1c = 0;
    int rae_is_one = 0;
    uint32_t n_bins = rd_u32(st, 0);
    int start_bin = rd_i32(st, 0xc8);
    int end_bin;
    int i;
    float *out_nr_gain = (float *)rd_p(st, 0xa0);
    float *post_gain = (float *)rd_p(st, 0xa8);
    float *rae_buf1 = (float *)rd_p(st, 0xac);
    float *rae_buf2 = (float *)rd_p(st, 0xb0);
    float *out_spec = *out_spec_ptr;
    const float *in_04 = (const float *)rd_p(in_info, 0x04);
    const float *in_10 = (const float *)rd_p(in_info, 0x10);
    const float *sig_pow = (const float *)rd_p(in_info, 0x14);
    int bypassed = (*(const int8_t *)(in_info + 0x62) != 0);

    if (in_04 == g_st4_alias_key && g_st4_alias_buf) {
        in_04 = g_st4_alias_buf;
        g_st4_alias_key = NULL;
        g_st4_alias_buf = NULL;
    }

    /* Section 1: NR parameter clamping */
    if (nr_on) {
        float x = rd_f(in_info, 0x50) * 0.01f;
        float t = (x - 25.0f) * rd_f(st, 0x34) + rd_f(st, 0x30);
        float lo = rd_f(st, 0x38);
        if (lo > t)
            gain_floor = lo;
        else if (t > 1.0f)
            gain_floor = 1.0f;
        else
            gain_floor = t;
        {
            float u = (x - 25.0f) * rd_f(st, 0x58) + rd_f(st, 0x54);
            float ulo = rd_f(st, 0x5c);
            if (ulo > u)
                over_sub = ulo;
            else if (u > 1.0f)
                over_sub = 1.0f;
            else
                over_sub = u;
        }
        /* Section 2: NR per-bin gains (in-place on gain_ring[0] eliminates ping-pong Dst misses) */
        if (!bypassed) {
            uint32_t frame_cnt = rd_u32(st, 0xc0);
            uint32_t min_frames = rd_u32(st, 0x08);
            uint32_t cutoff_bin = rd_u32(st, 0x64);
            const float *noise_pow = (const float *)rd_p(in_info, 0x08);
            float *const *gain_ring = (float *const *)rd_p(st, 0xa4);
            float *gain_buf = gain_ring[0];
            float *peak_ratio = (float *)(st + 0xcc);
            float ceil_val = flag_r6 ? 1.0f : rd_f(st, 0x50);
            const float *mic_for_peak = NULL;
            struct nr_gain_args na;

            if (mic_spec) {
                if (frame_cnt > min_frames) {
                    uint32_t b0 = rd_u32(st, 0x48), b1 = rd_u32(st, 0x4c), b;
                    float sum_sig = 0.0f, sum_noise = 1e-10f, r;
                    *peak_ratio *= rd_f(st, 0x3c);
                    for (b = b0; b < b1; b++)
                        sum_sig += sig_pow[b];
                    for (b = b0; b < b1; b++)
                        sum_noise += noise_pow[b];
                    r = sum_sig / sum_noise;
                    if (r > rd_f(st, 0x40))
                        r = rd_f(st, 0x40);
                    if (r > *peak_ratio)
                        *peak_ratio = r;
                } else {
                    *peak_ratio = 1.0f;
                }
                if (rd_f(st, 0x44) > *peak_ratio && n_bins > 1)
                    mic_for_peak = mic_spec;
            }
            na.sig_pow = sig_pow;
            na.mic_spec = mic_for_peak;
            na.noise_pow = noise_pow;
            na.prev_gain = gain_buf;
            na.cur_gain = gain_buf;
            na.out_gain = out_nr_gain;
            na.cutoff_bin = cutoff_bin;
            na.n_bins = n_bins;
            na.warm = (frame_cnt >= min_frames);
            na.over_sub = over_sub;
            na.slope = rd_f(st, 0x60);
            na.ceil_val = ceil_val;
            na.gain_floor = gain_floor;
            aec_k_nr_gain(&na);
        }
    }

    /* Section 3: optional helper at 0x350dc when *(st + 0xd8) != 0 */
    if (rd_p(st, 0xd8) && g_lib_base) {
        typedef void (*fn450dc_t)(float *, const void *, uint32_t, void *, void *, float);
        fn450dc_t fn = (fn450dc_t)(void *)(g_lib_base + 0x350dc);
        void *p_d4 = rd_p(st, 0xd4);
        fn(out_nr_gain, in_info, rd_u32(st, 0xc0), rd_p(st, 0xd8), p_d4, rd_f(st, 0x50));
        flag_1c = (*(const int16_t *)p_d4 != 0 && flag_r6 != 0);
    }

    /* Section 4: RAE gains */
    if (rae_on && !bypassed) {
        if (*(const int8_t *)(in_info + 0x5b) == 0) {
            uint32_t fc = rd_u32(st, 0xc0);
            if (!(g_rae_ones_st == st && fc > 0 && fc <= 0x7cffu && g_rae_ones_fc + 1 == fc)) {
                for (i = 0; i < (int)n_bins; i++) {
                    rae_buf1[i] = 1.0f;
                    rae_buf2[i] = 1.0f;
                }
            }
            g_rae_ones_st = st;
            g_rae_ones_fc = fc;
            rae_is_one = 1;
            gain_scale = 0.0f;
        } else {
            int flag_s = (*(const int16_t *)(in_info + 0x40) > 0);
            float st_84 = rd_f(st, 0x84);
            float f0 = (0.8f * st_84) * 0.01f;
            float f7 = (0.5f * st_84) * 0.01f;
            float f11 = 1.0f - f0;
            float f10 = 1.0f - f7;
            float f6 = 1.0f;
            float f5 = 5.0f;
            float in_30 = rd_f(in_info, 0x30);
            float in_34 = rd_f(in_info, 0x34);
            float t1, c1, m1, t2, c2, u2, m2;

            g_rae_ones_st = NULL;

            if (*(const int8_t *)(in_info + 0x61) != 0 || rd_i32(st, 0x9c) != 0)
                f6 *= 100.0f;
            if (flag_s)
                f6 *= rd_f(st, 0x94);
            if (rd_i32(st, 0x74) != 0) {
                if (0.0f > in_34)
                    f5 = 0.0f;
                else if (in_34 > 5.0f)
                    f5 = 5.0f;
                else
                    f5 = in_34;
            }
            t1 = (in_30 * in_30 + (-0.5f));
            t1 = t1 + t1;
            c1 = (-1.0f > t1) ? -1.0f : (t1 > 1.0f ? 1.0f : t1);
            m1 = (c1 * 0.5f + 0.5f) * rd_f(st, 0x7c);
            t2 = (f5 + (-2.0f)) * (-0.8f);
            c2 = (-1.0f > t2) ? -1.0f : (t2 > 1.0f ? 1.0f : t2);
            u2 = c2 * 0.5f + 0.5f;
            m2 = (rd_f(st, 0x80) - 0.5f) * u2 + 0.5f;
            f6 = f6 * ((rd_f(st, 0x78) * m1) * m2);

            if ((int)n_bins >= 3) {
                struct rae_gain_args ra;
                ra.in1c = (const float *)rd_p(in_info, 0x1c);
                ra.in04 = in_04;
                ra.in14 = sig_pow;
                ra.rae_buf1 = rae_buf1;
                ra.rae_buf2 = rae_buf2;
                ra.n_bins = (int)n_bins;
                ra.flag_s = flag_s;
                ra.clip_val = rd_f(st, 0x98);
                ra.rae_mult = f6;
                ra.f0 = f0;
                ra.f11 = f11;
                ra.f7 = f7;
                ra.f10 = f10;
                aec_k_rae_gain(&ra);
            } else if ((int)n_bins > 0) {
                aec_lib_nr_rae_small_cold((const float *)rd_p(in_info, 0x1c), in_04, sig_pow,
                                          rae_buf1, rae_buf2, (int)n_bins, flag_s, rd_f(st, 0x98), f6);
            }
            gain_scale = f6;
        }
    } else {
        g_rae_ones_st = NULL;
    }

    /* Section 5: optional post-gain smoothing when *(st + 0x1c) != 0 */
    if (rd_i32(st, 0x1c) != 0)
        aec_lib_nr_post_cold(st, in_04, post_gain, n_bins);

    /* Sections 6 + 7 fused: combine gains, apply to spectrum, and generate comfort noise */
    end_bin = rd_i32(st, 4) - start_bin;
    if (end_bin > (int)n_bins)
        end_bin = (int)n_bins;
    {
        int has_post = (rd_i32(st, 0x1c) != 0);
        int do_cng = (rae_on != 0 || flag_1c != 0 || *(const int8_t *)(st + 0xd0) != 0);
        const float *nr_src = flag_1c ? *(const float *const *)((const uint8_t *)rd_p(st, 0xd4) + 4) : out_nr_gain;
        float min_comb = rd_f(st, 0x68);
        float cng_f0 = 0.0f, cng_f11 = 0.0f, cng_f10 = 0.0f;
        void *const *taps = (void *const *)rd_p(st, 0xdc);
        uint8_t *cng_flags = (taps && taps[4]) ? (uint8_t *)rd_p(st, 0xe0) : NULL;
        uint32_t *seed_ptr = (uint32_t *)(st + 0xb8);
        int total_bins = rd_i32(st, 4);

        if (do_cng) {
            cng_f0 = rd_f(st, 0x6c) * gain_floor;
            cng_f11 = gain_floor + gain_floor;
            cng_f10 = gain_floor;
            if (flag_1c != 0 || *(const int8_t *)(st + 0xd0) != 0) {
                both_on = 1;
                cng_f10 = cng_f0;
            }
        }

        if (!cng_flags) {
            union { uint32_t u; float f; } ninf;
            struct nr_apply_args aa;
            float *dst_spec = (!taps) ? (float *)in_spec : out_spec;
            ninf.u = 0xff800000u;
            aa.in_spec = in_spec;
            aa.out_spec = dst_spec;
            aa.rae_buf2 = rae_is_one ? NULL : rae_buf2;
            aa.nr_src = nr_src;
            aa.post_gain = post_gain;
            aa.in_04 = in_04;
            aa.in_10 = in_10;
            aa.seed_ptr = seed_ptr;
            aa.start_bin = start_bin;
            aa.end_bin = end_bin;
            aa.total_bins = total_bins;
            aa.flags = (has_post ? 1 : 0) | ((do_cng && rae_on && !rae_is_one) ? 2 : 0);
            aa.min_comb = flag_1c ? ninf.f : min_comb;
            aa.cng_f0 = cng_f0;
            aa.cng_f11 = cng_f11;
            aa.cng_f10 = (do_cng && both_on) ? cng_f10 : ninf.f;
            aec_k_nr_apply_fast(&aa);
            if (!taps) {
                g_nr_alias_key = out_spec;
                g_nr_alias_buf = dst_spec;
            }
        } else {
            aec_lib_nr_apply_taps(in_spec, out_spec, rae_buf2, nr_src, post_gain, in_04, in_10,
                                  seed_ptr, cng_flags, start_bin, end_bin, total_bins, n_bins,
                                  flag_1c, has_post, do_cng, rae_on, both_on,
                                  min_comb, cng_f0, cng_f11, cng_f10);
        }
    }

    /* Optional signal taps (all NULL in normal hands-free use) */
    {
        void *const *taps = (void *const *)rd_p(st, 0xdc);
        if (taps)
            aec_lib_nr_taps_cold(taps, st, n_bins, out_spec, rae_buf1, rae_buf2, &gain_floor, &gain_scale);
    }

    /* Advance frame counter and double-buffer ring index */
    {
        uint32_t fc = rd_u32(st, 0xc0);
        uint32_t ri = rd_u32(st, 0xbc) + 1;
        if (fc <= 0x7cffu)
            *(uint32_t *)(st + 0xc0) = fc + 1;
        *(uint32_t *)(st + 0xbc) = (ri == 2) ? 0 : ri;
    }
    return 0;
}

static void __attribute__((noinline))
aec_lib_ana_win_multi(float *dst, const float *win, const float *ring,
                      int win_len, int fft_len, int ring_len, int p0)
{
    if (win_len == 2 * fft_len) {
        int p1 = p0 + fft_len;
        int n1, n2;
        if (p1 >= ring_len) {
            p1 -= ring_len;
            n1 = ring_len - p0;
        } else {
            n1 = ring_len - p1;
            if (n1 > fft_len)
                n1 = fft_len;
        }
        n2 = fft_len - n1;
        aec_k_vmul(dst, win, ring + p0, n1);
        aec_k_vmac(dst, win + fft_len, ring + p1, n1);
        if (n2 > 0) {
            p0 += n1;
            p1 += n1;
            if (p0 == ring_len)
                p0 = 0;
            else
                p1 = 0;
            aec_k_vmul(dst + n1, win + n1, ring + p0, n2);
            aec_k_vmac(dst + n1, win + n1 + fft_len, ring + p1, n2);
        }
    } else {
        int p1 = p0 + fft_len;
        int p2 = p1 + fft_len;
        int n1, n2;
        if (p1 >= ring_len) {
            p1 -= ring_len;
            p2 = p1 + fft_len;
            n1 = ring_len - p0;
        } else if (p2 >= ring_len) {
            p2 -= ring_len;
            n1 = ring_len - p1;
        } else {
            n1 = ring_len - p2;
            if (n1 > fft_len)
                n1 = fft_len;
        }
        n2 = fft_len - n1;
        aec_k_vmul(dst, win, ring + p0, n1);
        aec_k_vmac(dst, win + fft_len, ring + p1, n1);
        aec_k_vmac(dst, win + 2 * fft_len, ring + p2, n1);
        if (n2 > 0) {
            p0 += n1;
            p1 += n1;
            p2 += n1;
            if (p0 == ring_len)
                p0 = 0;
            else if (p1 == ring_len)
                p1 = 0;
            else
                p2 = 0;
            aec_k_vmul(dst + n1, win + n1, ring + p0, n2);
            aec_k_vmac(dst + n1, win + n1 + fft_len, ring + p1, n2);
            aec_k_vmac(dst + n1, win + n1 + 2 * fft_len, ring + p2, n2);
        }
    }
}

static int __attribute__((noinline))
aec_lib_ana_ingest_cold(const int16_t *in_pcm, int ring_pos, int hop, int extra_len, int win_len,
                        int first_frame, int16_t thresh, int16_t *clips, int32_t *stats,
                        void *hpf_cfg, void *hpf_st, float *ring)
{
    typedef void (*push_fn_t)(const int16_t *, int, int, int, int, int, void *, void *, float *);
    int rms = aec_k_rms16(in_pcm, hop);
    aec_k_clip_stats(in_pcm, hop, thresh, clips, stats);
    if (g_lib_base)
        ((push_fn_t)(void *)(g_lib_base + 0x13758))(
            in_pcm, ring_pos, hop, extra_len, win_len, first_frame, hpf_cfg, hpf_st, ring);
    return rms;
}

/* Hook 0x11c00: WOLA analysis filterbank.
 * Fuses RMS16 + clip_stats + int16->float ring write, shares cache-warm scratch buffer g_scratch,
 * and replaces the DC/energy check loop with a tight fabs asm loop. */
int aec_lib_analysis(const int16_t *in_pcm, int use_hpf, void *st_v, void *out_v)
{
    uint8_t *st = (uint8_t *)st_v;
    int32_t *out = (int32_t *)out_v;
    int hop = rd_i32(st, 0x04);
    int fft_len = rd_i32(st, 0x08);
    int n_bins = rd_i32(st, 0x0c);
    int win_len = rd_i32(st, 0x10);
    int ring_pos = rd_i32(st, 0x14);
    float *ring = (float *)rd_p(st, 0x18);
    const float *win = (const float *)rd_p(st, 0x1c);
    void *hpf_cfg = use_hpf ? rd_p(st, 0x20) : NULL;
    void *hpf_st = rd_p(st, 0x24);
    void *fft_plan = rd_p(st, 0x28);
    int extra_len = rd_i32(st, 0x3c);
    int ring_len = win_len + extra_len;
    int16_t thresh = *(const int16_t *)(st + 0x44);
    int8_t first_frame = *(const int8_t *)(st + 0x4c);
    int16_t clips = 0;
    int rms;
    float *wbuf = (fft_len + 1 <= 520) ? g_scratch : (float *)rd_p(st, 0x2c);
    float *spec = *(float *const *)out_v;

    if (!first_frame && hop > 0 && thresh >= 0) {
        int n1 = ring_len - ring_pos;
        int n2;
        struct ana_ingest_args ia;
        if (n1 > hop)
            n1 = hop;
        n2 = hop - n1;
        ia.in_pcm = in_pcm;
        ia.ring_p1 = ring + ring_pos;
        ia.ring_p2 = ring;
        ia.n1 = n1;
        ia.n2 = n2;
        ia.thresh = (int)thresh;
        ia.out_clips = &clips;
        ia.stats = (int32_t *)(st + 0x30);
        rms = aec_k_ana_ingest(&ia);
        if (hpf_cfg && g_lib_base) {
            typedef void (*hpf_fn_t)(void *, void *, float *, int);
            hpf_fn_t fn = (hpf_fn_t)(void *)(g_lib_base + 0x25300);
            fn(hpf_st, hpf_cfg, ring + ring_pos, n1);
            if (n2 > 0)
                fn(hpf_st, hpf_cfg, ring, n2);
        }
    } else {
        rms = aec_lib_ana_ingest_cold(in_pcm, ring_pos, hop, extra_len, win_len, (int)first_frame,
                                      thresh, &clips, (int32_t *)(st + 0x30), hpf_cfg, hpf_st, ring);
    }
    *(int16_t *)(st + 0x46) = (int16_t)rms;
    out[2] = ((int)clips * 100 + (hop >> 1)) / hop;
    if (clips > 0)
        out[1] = 4;
    else if (out[1] > 0)
        out[1]--;

    /* Windowing into wbuf[1..fft_len] + circular wrap wbuf[0] = wbuf[fft_len] (matches 0x23914) */
    {
        int p0 = ring_pos + hop - ring_len;
        float *dst = wbuf + 1;
        if (p0 < 0)
            p0 += ring_len;
        if (win_len == fft_len) {
            int n1 = ring_len - p0;
            int n2;
            if (n1 > fft_len)
                n1 = fft_len;
            n2 = fft_len - n1;
            aec_k_vmul(dst, win, ring + p0, n1);
            if (n2 > 0)
                aec_k_vmul(dst + n1, win + n1, ring, n2);
        } else {
            aec_lib_ana_win_multi(dst, win, ring, win_len, fft_len, ring_len, p0);
        }
        wbuf[0] = wbuf[fft_len];
    }

    /* Forward real FFT (jumps through hook at 0x36410 to aec_sse_fast.c forward()) */
    if (g_lib_base) {
        typedef void (*fft_fn_t)(void *, int, const float *, float *);
        ((fft_fn_t)(void *)(g_lib_base + 0x36410))(fft_plan, fft_len, wbuf, spec);
    }

    /* DC-only energy check + zero DC bin */
    out[3] = aec_k_ana_dc_check(spec, n_bins, rd_f(st, 0x48));

    /* Advance ring position and clear first_frame flag */
    ring_pos += hop;
    if (ring_pos >= ring_len)
        ring_pos -= ring_len;
    *(int32_t *)(st + 0x14) = ring_pos;
    *(int8_t *)(st + 0x4c) = 0;

    {
        void *const *taps = (void *const *)rd_p(st, 0x50);
        if (taps)
            call_tap(taps[0], 1, 4, out + 1);
    }
    return 0;
}

static int16_t __attribute__((noinline))
aec_lib_syn_out_cold(uint8_t *st, float *ring, int ring_len, int ring_pos, int out_pos,
                     int n1, int n2, int hop, int use_agc, int write_out, int mode,
                     void *lpf_cfg, void *lpf_st, void *agc_arg, int16_t *out_pcm, float scale)
{
    float agc_scale = 1.0f;
    if (use_agc) {
        float db = **(const float *const *)(st + 0x6c);
        if (db != 0.0f) {
            float x = db * 0.1660964047f;
            int16_t ip = (int16_t)(int)x;
            float frac;
            union { uint32_t u; float f; } e;
            if (x < 0.0f)
                ip--;
            frac = x - (float)ip;
            e.f = (frac * 0.34270835f + 0.65202171f) * frac + 1.00239146f;
            e.u = (e.u & 0xffffu) | (((e.u >> 16) & 0x407fu) | (uint32_t)((ip + 0x7f) << 7)) << 16;
            scale *= e.f;
        }
    }
    if (g_lib_base) {
        typedef void (*sc_fn_t)(float *, int, int, int, void *, void *, float);
        ((sc_fn_t)(void *)(g_lib_base + 0x13c80))(ring, out_pos, n1, hop, lpf_cfg, lpf_st, scale);
    }
    if (use_agc && g_lib_base) {
        typedef void (*pk_fn_t)(const float *, int, float *);
        typedef void (*agc_fn_t)(void *, void *, void *, float);
        float pk1 = 0.0f;
        ((pk_fn_t)(void *)(g_lib_base + 0x26156))(ring + out_pos, n1, &pk1);
        if (n2 > 0) {
            float pk2 = 0.0f;
            ((pk_fn_t)(void *)(g_lib_base + 0x26156))(ring, n2, &pk2);
            if (pk2 >= pk1)
                pk1 = pk2;
        }
        ((agc_fn_t)(void *)(g_lib_base + 0x2c474))(agc_arg, rd_p(st, 0x68), rd_p(st, 0x6c), pk1 / rd_f(st, 0x7c));
    }
    if (mode == 2 && g_lib_base) {
        typedef void (*lim_fn_t)(float *, int, int, int, float *, void *);
        ((lim_fn_t)(void *)(g_lib_base + 0x276f8))(ring, ring_len, ring_pos, hop, &agc_scale, rd_p(st, 0x3c));
    }
    {
        int zn1 = ring_len - ring_pos;
        if (zn1 > hop)
            zn1 = hop;
        if (write_out != 0) {
            aec_k_f2s16_zero(ring, ring_pos, zn1, hop, out_pcm, rd_f(st, 0x84));
        } else {
            int i;
            for (i = 0; i < zn1; i++)
                ring[ring_pos + i] = 0.0f;
            for (i = 0; i < hop - zn1; i++)
                ring[i] = 0.0f;
        }
    }
    return (int16_t)aec_k_rms16(out_pcm, hop);
}

/* Hook 0x12838: WOLA synthesis filterbank.
 * Reuses cache-warm g_scratch for IFFT output and fuses scale + clamp/f2s16/zero + RMS16 into one pass. */
int aec_lib_synthesis(const float *in_spec, int use_lpf, int use_agc, int write_out,
                      void *agc_arg, void *st_v, int16_t **out_pcm_ptr)
{
    uint8_t *st = (uint8_t *)st_v;
    int hop = rd_i32(st, 0x04);
    int fft_len = rd_i32(st, 0x08);
    int n_bins = rd_i32(st, 0x0c);
    int win_len = rd_i32(st, 0x10);
    int ring_len = rd_i32(st, 0x14);
    int ring_pos = rd_i32(st, 0x18);
    void *fft_plan = rd_p(st, 0x1c);
    void *lpf_st = rd_p(st, 0x20);
    const float *win = (const float *)rd_p(st, 0x24);
    void *lpf_cfg = use_lpf ? rd_p(st, 0x28) : NULL;
    float *ring = (float *)rd_p(st, 0x2c);
    float *sbuf = (fft_len + 1 <= 520 && n_bins * 2 <= 520) ? g_scratch : (float *)rd_p(st, 0x30);
    int mode = rd_i32(st, 0x34);
    const float *fft_in;
    int out_pos, n1, n2;
    float scale;
    int16_t rms;

    if (in_spec == g_nr_alias_key && g_nr_alias_buf) {
        in_spec = g_nr_alias_buf;
        g_nr_alias_key = NULL;
        g_nr_alias_buf = NULL;
    }
    fft_in = in_spec;

    /* Optional EQ pre-multiply */
    if (rd_i32(st, 0x64) != 0 && n_bins > 0) {
        const float *eq = (const float *)rd_p(st, 0x40);
        int i;
        for (i = 0; i < n_bins; i++) {
            float e = eq[i];
            sbuf[2 * i] = in_spec[2 * i] * e;
            sbuf[2 * i + 1] = in_spec[2 * i + 1] * e;
        }
        fft_in = sbuf;
    }

    /* Inverse real FFT (jumps through hook at 0x364a4 to aec_sse_fast.c inverse()) */
    if (g_lib_base) {
        typedef void (*ifft_fn_t)(void *, int, const float *, float *);
        ((ifft_fn_t)(void *)(g_lib_base + 0x364a4))(fft_plan, fft_len, fft_in, sbuf);
    }

    /* Overlap-add into ring (matches 0x23bc4) */
    {
        int pos = ring_pos - win_len;
        int w = 0;
        sbuf[fft_len] = sbuf[0];
        if (pos < 0)
            pos += ring_len;
        while (w < win_len) {
            int c1, c2;
            if (pos == ring_len)
                pos = 0;
            c1 = ring_len - pos;
            if (c1 > fft_len)
                c1 = fft_len;
            aec_k_vmac(ring + pos, sbuf + 1, win + w, c1);
            pos += c1;
            w += c1;
            c2 = fft_len - c1;
            if (c2 > 0) {
                aec_k_vmac(ring, sbuf + 1 + c1, win + w, c2);
                pos = c2;
                w += c2;
            }
        }
    }

    out_pos = ring_pos;
    if (mode == 2) {
        out_pos += rd_i32(st, 0x38) - 1;
        if (out_pos >= ring_len)
            out_pos -= ring_len;
    }
    n1 = ring_len - out_pos;
    if (n1 > hop)
        n1 = hop;
    n2 = hop - n1;
    scale = rd_f(st, 0x7c) * rd_f(st, 0x80);

    if (!lpf_cfg && !(n2 > 0 && lpf_st) && !use_agc && mode != 2 && write_out != 0) {
        /* Hot path: fused scale + clamp/f2s16/zero + RMS16 in one pass */
        rms = (int16_t)aec_k_syn_out(ring + out_pos, n1, ring, n2, *out_pcm_ptr, scale, rd_f(st, 0x84));
    } else {
        rms = aec_lib_syn_out_cold(st, ring, ring_len, ring_pos, out_pos, n1, n2, hop,
                                   use_agc, write_out, mode, lpf_cfg, lpf_st, agc_arg, *out_pcm_ptr, scale);
    }

    *(int16_t *)(st + 0x88) = rms;
    ring_pos += hop;
    if (ring_pos >= ring_len)
        ring_pos -= ring_len;
    *(int32_t *)(st + 0x18) = ring_pos;

    {
        void *const *taps = (void *const *)rd_p(st, 0x8c);
        if (taps) {
            call_tap(taps[0], (uint32_t)n_bins, 9, (void *)in_spec);
            call_tap(taps[1], (uint32_t)hop, 2, *out_pcm_ptr);
        }
    }
    return 0;
}

/* Hook 0x0fd5c: sse_AECFarEndVAD.
 * Replaces 1/mag1, bidirectional smoothing, band energy sums, and noise-floor update with tight SH4 asm
 * using cache-warm g_scratch instead of cold work_buf. */
void aec_lib_far_vad(const float *ref_spec, float *mag1, float *inv_mag, float *mag2,
                     float *noise_floor, int16_t *vad_cnt, int16_t *sil_cnt, float *out_energy,
                     int n_bins, int frame_cnt, int frame_ms_i, const void *cfg_v,
                     const void *ref_info_v, float *work_buf)
{
    const uint8_t *cfg = (const uint8_t *)cfg_v;
    const uint8_t *ref_info = (const uint8_t *)ref_info_v;
    int16_t frame_ms = (int16_t)frame_ms_i;
    struct far_vad_mag_args ma;

    ma.ref_spec = ref_spec;
    ma.mag1 = mag1;
    ma.inv_mag = inv_mag;
    ma.mag2 = mag2;
    ma.n_bins = n_bins;
    ma.do_inv = (*(const int8_t *)(ref_info + 0x66) == 0) ? 1 : 0;
    ma.u1 = rd_f(cfg, 0x18);
    ma.d1 = rd_f(cfg, 0x1c);
    ma.u2 = rd_f(cfg, 0x20);
    ma.d2 = rd_f(cfg, 0x24);
    aec_k_far_vad_mag(&ma);
    *out_energy = 0.0f;

    if (frame_cnt > 10) {
        float *work = (work_buf >= g_scratch && work_buf < g_scratch + 520) ? work_buf
                      : ((n_bins <= 520) ? g_scratch : work_buf);
        float sums[2];
        int b0 = rd_i32(cfg, 0x34);
        int b1 = rd_i32(cfg, 0x38);
        aec_k_far_vad_bwd_sum(mag1, work, noise_floor, n_bins, b0, b1, sums, rd_f(cfg, 0x14));
        if (sums[0] > sums[1] * rd_f(cfg, 0xe4)) {
            int vc = (int)*vad_cnt;
            if (vc <= 0x7cff)
                *vad_cnt = (int16_t)(vc + (int)frame_ms);
        } else {
            *vad_cnt = 0;
        }
        {
            float up_mult = (*vad_cnt > 2000) ? rd_f(cfg, 0x28) : rd_f(cfg, 0x2c);
            if ((int)*(const int16_t *)(ref_info + 0x46) > (int)*(const int16_t *)(cfg + 0x04) + 130)
                aec_k_far_vad_nf(work, noise_floor, n_bins, up_mult, rd_f(cfg, 0x30));
        }
        *out_energy = sums[0];
    }

    if (*vad_cnt > 0) {
        *sil_cnt = 0;
    } else {
        int sc = (int)*sil_cnt;
        if (sc <= 0x7cff)
            *sil_cnt = (int16_t)(sc + (int)frame_ms);
    }
}

/* Hook 0x10eac: sse_AECDoubleTalkDetect.
 * Replaces 3 branchy L1-norm loops with fabs and fuses the 3 sequential decision loops into one pass
 * with zero flag_arr memory traffic. */
void aec_lib_dtd(const float *spec_a, const float *spec_b, const float *spec_c, float *peak_arr,
                 float *out_dtd, float *out_f6c, const float *noise_floor, int16_t *dtd_timer,
                 int frame_ms_i, float *const *ring_a, float *const *ring_b, int *ring_idx,
                 int start_bin, int end_bin, const void *cfg_v, uint8_t *flag_arr, float f_arg)
{
    const uint8_t *cfg = (const uint8_t *)cfg_v;
    int16_t frame_ms = (int16_t)frame_ms_i;
    int cur_idx, prev_idx;
    float *cur_a, *cur_b;
    const float *prev_a, *prev_b;
    int last_j = start_bin;
    int c5;
    int counts[5];
    struct dtd_p1_args p1;
    struct dtd_p2_args p2;

    (void)flag_arr;
    if (*ring_idx == 0) {
        *ring_idx = 1;
        cur_idx = 1;
        prev_idx = 0;
    } else {
        *ring_idx = 0;
        cur_idx = 0;
        prev_idx = 1;
    }
    cur_a = ring_a[cur_idx];
    cur_b = ring_b[cur_idx];
    prev_a = ring_a[prev_idx];
    prev_b = ring_b[prev_idx];

    p1.spec_a = spec_a;
    p1.spec_b = spec_b;
    p1.spec_c = spec_c;
    p1.noise_floor = noise_floor;
    p1.cur_a = cur_a;
    p1.cur_b = cur_b;
    p1.out_last_j = &last_j;
    p1.start_bin = start_bin;
    p1.end_bin = end_bin;
    p1.nf_scale = rd_f(cfg, 0x84);
    p1.nf_min = rd_f(cfg, 0x88);
    p1.th_b = rd_f(cfg, 0x9c);
    p1.smooth_a = rd_f(cfg, 0xbc);
    c5 = aec_k_dtd_pass1(&p1);

    p2.cur_a = cur_a + start_bin;
    p2.cur_b = cur_b + start_bin;
    p2.prev_a = prev_a + start_bin;
    p2.prev_b = prev_b + start_bin;
    p2.peak_arr = peak_arr + start_bin;
    p2.count = last_j - start_bin + 1;
    p2.ratio_hi = rd_f(cfg, 0xb4);
    p2.ratio_lo = rd_f(cfg, 0xb8);
    p2.peak_decay = rd_f(cfg, 0xc0);
    p2.th0 = rd_f(cfg, 0x8c);
    p2.th1 = rd_f(cfg, 0x90);
    p2.th2 = rd_f(cfg, 0x94);
    p2.th3 = rd_f(cfg, 0x98);
    aec_k_dtd_pass2(&p2, counts);

    if (counts[0] > 2)
        *out_dtd = -1.0f;
    {
        int16_t t = (int16_t)((int)*dtd_timer + (int)frame_ms);
        if (t > 0x7d00)
            t = 0x7d00;
        *dtd_timer = t;
    }
    if (0.0f > *out_dtd) {
        *out_dtd += rd_f(cfg, 0xc8);
        return;
    }
    {
        float score = (float)counts[1] * rd_f(cfg, 0xa0)
                    + (float)counts[2] * rd_f(cfg, 0xa4)
                    + (float)counts[3] * rd_f(cfg, 0xa8)
                    + (float)counts[4] * rd_f(cfg, 0xac)
                    + (float)c5 * rd_f(cfg, 0xb0);
        float s = (0.0f > score) ? 0.0f : (score > 5.0f ? 5.0f : score);
        float cur = *out_dtd;
        union { uint32_t u; float f; } c498;
        c498.u = 0x409f5c29u;
        if (s > cur) {
            *out_dtd = cur + (s - cur) * rd_f(cfg, 0xc4);
            if (s > c498.f) {
                *dtd_timer = 0;
                *out_f6c = rd_f(cfg, 0xdc);
            }
            return;
        }
        if (s > c498.f)
            *dtd_timer = 0;
        if (s > 1.0f) {
            float v = *out_f6c - rd_f(cfg, 0xcc);
            if (s > 3.0f)
                v -= rd_f(cfg, 0xd0);
            if (rd_f(cfg, 0xdc) > v)
                v = rd_f(cfg, 0xdc);
            *out_f6c = v;
        } else {
            float v = *out_f6c + rd_f(cfg, 0xd4);
            if (v > rd_f(cfg, 0xd8))
                v = rd_f(cfg, 0xd8);
            *out_f6c = v;
        }
        if (*dtd_timer > 220)
            *out_dtd -= (*out_f6c * 128.0f);
        else
            *out_dtd -= *out_f6c;
        if (f_arg > 0.75f)
            *out_dtd -= (*out_f6c + *out_f6c);
        if (0.0f > *out_dtd)
            *out_dtd = 0.0f;
    }
}

static inline float eval_lorentz(const uint8_t *p, float x)
{
    float t = x * rd_f(p, 0x14);
    float d = 1.0f + rd_f(p, 0x10) * (t * t);
    return rd_f(p, 0x04) + rd_f(p, 0x0c) / d;
}

static void __attribute__((noinline))
aec_lib_noise_init_cold(uint8_t *st, uint8_t *bands, int n_bands, int n_bins,
                        uint32_t frame_idx, float *st_0, float *st_8,
                        const float *in_10, const float *in_14)
{
    float alpha;
    int k, i;
    if (frame_idx <= 1u) {
        for (k = 0; k < n_bands; k++) {
            uint8_t *b = bands + k * 0x40;
            *(float *)(b + 0x24) = 0.0f;
            *(float *)(b + 0x14) = 0.0f;
            *(float *)(b + 0x04) = 0.0f;
        }
        memcpy(st_8, in_10, (size_t)n_bins * sizeof(float));
        alpha = 1.0f;
    } else {
        alpha = rd_f(st, 0x40);
    }
    for (i = 0; i < n_bins; i++)
        st_0[i] += (in_14[i] - st_0[i]) * alpha;
    if (g_lib_base) {
        typedef void (*ma_fn_t)(void *, float *);
        ma_fn_t ma = (ma_fn_t)(void *)(g_lib_base + 0x28e54);
        ma(st, st_0);
        ma(st, st_0);
    }
    aec_k_subband_stats(st, st + 0x14, frame_idx, in_14, in_10, st_0, st_8);
}

/* Hook 0x29268: subband noise-floor estimator driver.
 * Inlines 0x3920c, keeps band decisions compact, and fuses the 6 tail loops + 2 memcpys + fastexp
 * into a single pass via aec_k_noise_tail. */
int aec_lib_noise_est(uint32_t frame_idx, const void *in_info_v, void *st_v, float **out_ptrs)
{
    const uint8_t *in_info = (const uint8_t *)in_info_v;
    uint8_t *st = (uint8_t *)st_v;
    float *st_0 = (float *)rd_p(st, 0x00);
    float *st_4_orig = (float *)rd_p(st, 0x04);
    float *st_8 = (float *)rd_p(st, 0x08);
    float *st_10 = (float *)rd_p(st, 0x10);
    int n_bands = rd_i32(st, 0x14);
    uint8_t *bands = (uint8_t *)rd_p(st, 0x18);
    int n_bins = rd_i32(st, 0x1c);
    const float *in_10 = (const float *)rd_p(in_info, 0x10);
    const float *in_14 = (const float *)rd_p(in_info, 0x14);
    void *const *taps = (void *const *)rd_p(st, 0x9c);
    float *st_4 = (!taps && n_bins <= 130) ? (g_scratch + 260) : st_4_orig;
    float *out_log = taps ? out_ptrs[0] : NULL;
    int k, i;

    if (!taps && n_bins <= 130) {
        g_st4_alias_key = st_4_orig;
        g_st4_alias_buf = st_4;
    }

    if (frame_idx <= rd_u32(st, 0x28)) {
        struct noise_tail_args ta;
        aec_lib_noise_init_cold(st, bands, n_bands, n_bins, frame_idx, st_0, st_8, in_10, in_14);
        ta.st_0 = st_0;
        ta.st_c = NULL;
        ta.out_log = out_log;
        ta.st_4 = st_4;
        ta.st_8 = st_8;
        ta.st_10 = st_10;
        ta.in_14 = in_14;
        ta.n_bins = n_bins;
        aec_k_noise_tail(&ta);
    } else {
        float base_step = rd_f(st, 0x38);
        float max_step = rd_f(st, 0x3c);
        float th_neg = rd_f(st, 0x48);
        float k_neg = rd_f(st, 0x4c);
        float c58 = rd_f(st, 0x58);
        float c5c = rd_f(st, 0x5c);
        float th_diff = rd_f(st, 0x60);
        float th_hold = rd_f(st, 0x64);
        float th_var = rd_f(st, 0x74);
        float ref_max = -3000.0f;
        float acc = 0.0f;
        int cnt = 0;
        float f12;

        aec_k_subband_stats(st, st + 0x14, frame_idx, in_14, in_10, st_0, st_8);

        for (k = 0; k < n_bands; k++) {
            uint8_t *b = bands + k * 0x40;
            float diff = rd_f(b, 0x0c);
            float step;
            if (th_neg > diff) {
                float v = -(diff * k_neg) * base_step;
                float nd = -diff;
                step = (v > nd) ? nd : v;
            } else {
                float v1 = eval_lorentz(st + 0x6c, rd_f(b, 0x10));
                float v2 = eval_lorentz(st + 0x84, rd_f(b, 0x24));
                float h = rd_f(b, 0x14) * c5c;
                float r = ((v1 * v2) * (h * h + c58)) * base_step;
                step = (max_step > r) ? r : max_step;
            }
            *(float *)(b + 0x18) = step;
        }

        for (k = 0; k < n_bands; k++) {
            uint8_t *b = bands + k * 0x40;
            *(float *)(b + 0x1c) = 0.0f;
            *(float *)(b + 0x20) = 1.0f;
            if (th_diff > rd_f(b, 0x0c) && th_var > rd_f(b, 0x10)) {
                float rl = rd_f(b, 0x08);
                int s0 = rd_i32(b, 0x30);
                int s1 = rd_i32(b, 0x34);
                float stp = rd_f(b, 0x18);
                float s = 0.0f;
                if (!(ref_max > rl))
                    ref_max = rl;
                for (i = s0; i < s1; i++)
                    s = (in_14[i] > st_0[i]) ? (s + stp) : (s - stp);
                acc += s * rd_f(b, 0x3c);
                cnt++;
            }
        }
        *(float *)(st + 0x34) = ref_max;

        if (cnt > 0 && cnt < n_bands) {
            float f5 = acc / (float)cnt;
            float f3 = (float)cnt / (float)(n_bands - 1);
            for (k = 0; k < n_bands; k++) {
                uint8_t *b = bands + k * 0x40;
                if (rd_f(b, 0x0c) > th_diff && rd_f(b, 0x14) > th_hold) {
                    *(float *)(b + 0x20) = f5;
                    *(float *)(b + 0x1c) = f3;
                }
            }
        }

        f12 = ref_max + rd_f(st, 0x68);
        {
            struct noise_ramp_tail_args ra;
            ra.st_0 = st_0;
            ra.out_log = out_log;
            ra.st_4 = st_4;
            ra.st_8 = st_8;
            ra.st_10 = st_10;
            ra.in_14 = in_14;
            ra.f3 = f12;
            for (k = 0; k < n_bands; k++) {
                uint8_t *b = bands + k * 0x40;
                int start = (k == 0) ? 0 : rd_i32(b, 0x30);
                int end = (k == n_bands - 1) ? n_bins : rd_i32(b, 0x34);
                int mid = (start + end + 1) >> 1;
                int prev_k = (k > 0) ? (k - 1) : 0;
                int next_k = (k + 1 < n_bands) ? (k + 1) : (n_bands - 1);
                float f18 = rd_f(b, 0x18);
                ra.f4 = rd_f(b, 0x20);
                ra.f5 = rd_f(b, 0x1c);
                ra.step = rd_f(b, 0x3c);
                ra.start = start;
                ra.end = mid;
                ra.flag = 1;
                ra.f1 = rd_f(bands + prev_k * 0x40, 0x18);
                ra.f2 = f18;
                aec_k_noise_ramp_tail(&ra);
                ra.start = mid;
                ra.end = end;
                ra.flag = 0;
                ra.f1 = f18;
                ra.f2 = rd_f(bands + next_k * 0x40, 0x18);
                aec_k_noise_ramp_tail(&ra);
            }
        }
    }

    if (taps) {
        call_tap(taps[0], (uint32_t)n_bins, 6, out_ptrs[2]);
        call_tap(taps[1], (uint32_t)n_bins, 6, out_ptrs[1]);
        call_tap(taps[2], (uint32_t)n_bins, 6, out_ptrs[0]);
    }
    return 0;
}

static void __attribute__((noinline))
aec_lib_process_taps_pre(void *const *taps, float *const *mic_specs, float *const *ref_specs,
                         int n_ch, int n_ref_ch, int total_bins)
{
    typedef void (*tap_ch_t)(uint32_t, int, uint32_t, int, void *, void *);
    if (taps[0]) {
        const uint8_t *t = (const uint8_t *)taps[0];
        (*(const tap_ch_t *)t)(*(const uint16_t *)(t + 8), n_ch, (uint32_t)total_bins, 9,
                               (void *)mic_specs, *(void *const *)(t + 4));
    }
    if (taps[1]) {
        const uint8_t *t = (const uint8_t *)taps[1];
        (*(const tap_ch_t *)t)(*(const uint16_t *)(t + 8), n_ref_ch, (uint32_t)total_bins, 9,
                               (void *)ref_specs, *(void *const *)(t + 4));
    }
}

static void __attribute__((noinline))
aec_lib_process_taps(void *const *taps, float *const *mic_specs, float *const *ref_specs,
                     uint8_t *st, uint8_t *out_info, float *erle_mean_ptr, float *vad_energy_ptr)
{
    int n_bins = rd_i32(st, 0x1c0);
    int total_bins = rd_i32(st, 0x1c4);
    int n_ch = rd_i32(st, 0x1c8);
    int n_ref_ch = rd_i32(st, 0x1cc);
    int sh_n = rd_i32(st, 0x1b0);
    typedef void (*tap_ch_t)(uint32_t id, int ch, uint32_t count, int type, void *data, void *user);
#define TAP_CH(idx, ch, cnt, typ, ptr) do { \
    void *t = taps[(idx)]; \
    if (t) { \
        uint16_t id = *(const uint16_t *)((const uint8_t *)t + 8); \
        void *u = *(void *const *)((const uint8_t *)t + 4); \
        (*(const tap_ch_t *)t)((uint32_t)id, (ch), (uint32_t)(cnt), (typ), (void *)(ptr), u); \
    } \
} while (0)
    TAP_CH(2, n_ch, total_bins, 9, rd_p(st, 0x138));
    TAP_CH(3, n_ch, total_bins, 9, rd_p(st, 0x130));
    TAP_CH(4, 0, n_bins, 6, rd_p(st, 0x15c));
    TAP_CH(5, n_ch, n_bins, 6, rd_p(st, 0x160));
    TAP_CH(6, n_ch, n_bins, 6, rd_p(st, 0x154));
    TAP_CH(7, n_ch, n_bins, 6, rd_p(st, 0x170));
    TAP_CH(8, n_ch, n_bins, 6, rd_p(st, 0x174));
    TAP_CH(9, 0, n_bins, 6, rd_p(st, 0x16c));
    TAP_CH(10, n_ch, n_bins, 6, rd_p(st, 0x17c));
    TAP_CH(11, n_ch, n_bins, 6, rd_p(st, 0x180));
    TAP_CH(12, n_ch, n_bins, 6, rd_p(st, 0x18c));
    TAP_CH(13, 0, n_bins, 6, rd_p(st, 0x164));
    TAP_CH(14, 0, 1, 6, vad_energy_ptr);
    TAP_CH(15, 0, 1, 6, rd_p(st, 0x194));
    TAP_CH(16, 0, 1, 6, rd_p(st, 0x190));
    TAP_CH(17, 0, 1, 6, rd_p(st, 0x198));
    TAP_CH(18, 0, 1, 6, rd_p(st, 0x19c));
    TAP_CH(19, 0, n_bins, 6, *(float *const *)rd_p(st, 0x178));
    TAP_CH(20, n_ch, sh_n, 6, rd_p(st, 0x158));
    TAP_CH(21, 0, n_bins, 6, rd_p(out_info, 0x04));
    TAP_CH(26, 0, 1, 1, out_info + 0x2c);
    (void)mic_specs; (void)ref_specs; (void)n_ref_ch; (void)erle_mean_ptr;
#undef TAP_CH
}

static void __attribute__((noinline))
aec_lib_aec_energy_cold(uint8_t *base, uint8_t *st, const uint8_t *in_info,
                        uint8_t *out_info, float max_ch_e)
{
    typedef float (*log_fn_t)(float);
    log_fn_t log_fn = (log_fn_t)(void *)(base + 0x24e58);
    float l1 = log_fn(max_ch_e * rd_f(st, 0x20c));
    float cur_e = l1 + l1;
    if (*(const int8_t *)(in_info + 0x5d) != 0) {
        int b0 = rd_i32(st, 0x64), b1 = rd_i32(st, 0x68), i;
        const float *in04 = (const float *)rd_p(in_info, 0x04);
        float s = 0.0f;
        float l2, mn;
        for (i = b0; i < b1; i++)
            s += in04[i];
        l2 = log_fn(s * rd_f(st, 0x20c));
        mn = rd_f(st, 0x208);
        if (mn > cur_e)
            mn = cur_e;
        *(uint8_t *)(out_info + 0x2b) = ((mn - (l2 + l2)) > 2000.0f) ? 1 : 0;
    }
    *(float *)(st + 0x208) = cur_e;
}

/* Hook 0x0e828: sse_AECProcessFrame.
 * Replaces the 5 inline scalar loops with tight SH4 asm kernels and collapses 20 tap checks into
 * one branch, while routing all sub-calls through g_lib_base so other hooks compose cleanly. */
int aec_lib_aec_process(float *const *mic_specs, float *const *ref_specs,
                        const void *in_info_v, void *st_v, void *out_info_v)
{
    const uint8_t *in_info = (const uint8_t *)in_info_v;
    uint8_t *st = (uint8_t *)st_v;
    uint8_t *out_info = (uint8_t *)out_info_v;
    uint8_t *base = g_lib_base;
    int blocks = rd_i32(st, 0x30);
    int n_bins = rd_i32(st, 0x1c0);
    int total_bins = rd_i32(st, 0x1c4);
    int n_ch = rd_i32(st, 0x1c8);
    int frame_cnt = rd_i32(st, 0x1bc);
    int slot = rd_i32(st, 0x1b4);
    int sh_n = rd_i32(st, 0x1b0);
    int *sh_bins = (int *)rd_p(st, 0x1ac);
    float inv_n_ch = 1.0f / (float)n_ch;
    void *const *taps = (void *const *)rd_p(st, 0x224);
    int use_gs = (!taps && n_bins <= 130);
    float *scratch0 = use_gs ? (g_scratch + 0) : (float *)rd_p(st, 0x220);
    float *scratch1 = use_gs ? (g_scratch + 130) : (scratch0 + n_bins);
    float *scratch2 = use_gs ? (g_scratch + 130) : (scratch1 + n_bins);
    float *inv_ref_buf = use_gs ? (g_scratch + 260) : (float *)rd_p(st, 0x164);
    int do_adapt = (*(const int8_t *)(in_info + 0x61) == 0 && *(const int8_t *)(in_info + 0x55) != 0);
    float vad_energy = 0.0f;
    float erle_mean = 0.0f;
    float max_ch_e = 0.0f;
    float **x_ring = (float **)rd_p(st, 0x124);
    int ch, i;

    g_nr_alias_key = NULL;
    g_nr_alias_buf = NULL;
    g_st4_alias_key = NULL;
    g_st4_alias_buf = NULL;

    if (taps)
        aec_lib_process_taps_pre(taps, mic_specs, ref_specs, n_ch, rd_i32(st, 0x1cc), total_bins);

    /* Push reference spectrum (routed through base + 0x10b74 so hooked wrapper runs) */
    {
        typedef void (*push_ref_t)(const float *, float *const *, float *, float *, int *, int, int, int, int);
        ((push_ref_t)(void *)(base + 0x10b74))(
            ref_specs[0], x_ring, (float *)rd_p(st, 0x150), scratch0,
            (int *)(st + 0x1b8), slot, n_bins, blocks, 1);
    }

    /* Far-end VAD */
    {
        int ref_slot = slot - rd_i32(st, 0x1f0);
        if (ref_slot < 0)
            ref_slot += blocks;
        *(int32_t *)(st + 0x1fc) = ref_slot;
        aec_lib_far_vad(x_ring[ref_slot], (float *)rd_p(st, 0x15c), inv_ref_buf,
                        (float *)rd_p(st, 0x168), (float *)rd_p(st, 0x16c),
                        (int16_t *)(st + 0x212), (int16_t *)(st + 0x214), &vad_energy,
                        n_bins, frame_cnt, (int)*(const int16_t *)(st + 0x210), st + 0x30,
                        in_info, scratch2);
        *(uint8_t *)(out_info + 0x2a) = (*(const int16_t *)(st + 0x212) > 0) ? 1 : 0;
        *(int16_t *)(out_info + 0x28) = *(const int16_t *)(st + 0x214);
    }

    /* Decay output echo estimate */
    if (n_bins > 0)
        aec_k_scale_inplace((float *)rd_p(out_info, 0x04), n_bins, rd_f(st, 0x110));

    /* Per-channel AEC loop */
    for (ch = 0; ch < n_ch; ch++) {
        typedef void (*flt_main_t)(float *const *, float *const *, float *, int, int, int);
        typedef void (*fn20224_t)(const float *, const float *, float *, float *, const float *, int, int, const void *);
        typedef void (*fn208b8_t)(const float *, const float *, const float *, const float *,
                                  const float *, const float *, const float *, float *, float *, int *,
                                  const int *, int, const void *, float, float, float);
        typedef void (*sync_t)(float *, float *, float *const *, float *const *,
                               const float *, const float *, const float *, const float *,
                               const float *, const float *, const float *, const float *,
                               const float *, int *, int *, const int *, int, int, const void *);
        typedef void (*adapt_main_t)(float *const *, float *const *, const float *, float *,
                                     const float *, const float *, const float *, const float *,
                                     int, int, int);
        typedef void (*peak_t)(float *const *, int, int, int, int *, int, float *, float);
        typedef void (*copy_t)(float *, const float *, int);

        float **w_main = ((float ***)rd_p(st, 0x128))[ch];
        float **w_shad = ((float ***)rd_p(st, 0x12c))[ch];
        float *echo_spec = ((float **)rd_p(st, 0x130))[ch];
        float *sh_echo = (float *)rd_p(st, 0x134);
        float *err_spec = ((float **)rd_p(st, 0x138))[ch];
        float *sh_err = (float *)rd_p(st, 0x13c);
        float *err_mag = ((float **)rd_p(st, 0x154))[ch];
        float *sh_err_mag = ((float **)rd_p(st, 0x158))[ch];
        float *ref_mag = (float *)rd_p(st, 0x15c);
        float *echo_mag = ((float **)rd_p(st, 0x160))[ch];
        float *inv_ref_mag = inv_ref_buf;
        float *mu_buf = use_gs ? (g_scratch + 390) : ((float **)rd_p(st, 0x18c))[ch];
        float *ref_nf = (float *)rd_p(st, 0x16c);
        float *mic_mag = ((float **)rd_p(st, 0x170))[ch];
        float *mic_nf = ((float **)rd_p(st, 0x174))[ch];
        float *echo_gain = ((float **)rd_p(st, 0x17c))[ch];
        float *erle = ((float **)rd_p(st, 0x180))[ch];
        float *arr_62 = (float *)rd_p(st, 0x188);
        float *arr_64 = (float *)rd_p(st, 0x190);
        float *arr_65 = (float *)rd_p(st, 0x194);
        float *dtd_val = (float *)rd_p(st, 0x198);
        float *dtd_f6c = (float *)rd_p(st, 0x19c);
        int32_t *div_cnt = ((int32_t **)rd_p(st, 0x1a8))[ch];
        const float *mic = mic_specs[ch];
        int8_t ch_bypass = *(const int8_t *)(in_info + 0x62 + ch);
        int8_t ref_bypass = *(const int8_t *)(in_info + 0x66);

        /* Main filter (routed through base + 0x10da4 so fused filter+adapt hook composes) */
        ((flt_main_t)(void *)(base + 0x10da4))(x_ring, w_main, echo_spec, slot, n_bins, blocks);

        if (*(const int8_t *)(st + 0x21c) != 0) {
            float sums[2] = {0.0f, 0.0f};
            aec_k_aec_echo_smooth_vad(echo_spec, echo_mag, erle, mic_mag, mic_nf, n_bins,
                                      rd_f(st, 0x00), rd_f(st, 0x04), sums);
            if (sums[1] * rd_f(st, 0x118) > sums[0])
                *(int16_t *)(st + 0x212) = 0;
            if (*(const int16_t *)(st + 0x212) == 0)
                *(uint8_t *)(out_info + 0x2a) = 0;
        } else {
            aec_k_aec_echo_smooth_vad(echo_spec, echo_mag, erle, mic_mag, mic_nf, n_bins,
                                      rd_f(st, 0x00), rd_f(st, 0x04), NULL);
        }

        aec_lib_sparse_filter((const float *const *)x_ring, (const float *const *)w_shad,
                              sh_echo, sh_bins, slot, sh_n, blocks);
        {
            struct aec_err_smooth_args ea;
            ea.mic = mic;
            ea.echo_spec = echo_spec;
            ea.err_spec = err_spec;
            ea.err_mag = err_mag;
            ea.mic_mag = mic_mag;
            ea.mic_nf = (!ch_bypass && !ref_bypass) ? mic_nf : NULL;
            ea.n_bins = n_bins;
            ea.total_bins = total_bins;
            ea.frame_cnt = frame_cnt;
            ea.u_err = rd_f(st, 0x00);
            ea.d_err = rd_f(st, 0x04);
            ea.u_mic = rd_f(st, 0x10);
            ea.d_mic = rd_f(st, 0x14);
            ea.nf_up = rd_f(st, 0x18);
            ea.nf_dn = rd_f(st, 0x1c);
            aec_k_aec_err_smooth_nf(&ea);
        }
        aec_k_aec_sh_err_smooth(mic, sh_echo, sh_err, sh_err_mag, sh_bins, sh_n,
                                rd_f(st, 0x08), rd_f(st, 0x0c));

        if (*(const uint8_t *)(out_info + 0x2a) != 0) {
            ((fn20224_t)(void *)(base + 0x10224))(
                mic, echo_spec, arr_64 + ch, arr_65 + ch, mic_nf,
                rd_i32(st, 0x1d0), rd_i32(st, 0x1d4), st + 0x30);
        } else {
            arr_64[ch] = 0.0f;
            arr_65[ch] = 0.0f;
        }

        aec_lib_dtd(mic, err_spec, echo_spec, ((float **)rd_p(st, 0x178))[ch],
                    dtd_val + ch, dtd_f6c + ch, mic_nf, (int16_t *)rd_p(st, 0x218) + ch,
                    (int)*(const int16_t *)(st + 0x210),
                    ((float ***)rd_p(st, 0x144))[ch], ((float ***)rd_p(st, 0x148))[ch],
                    (int *)rd_p(st, 0x14c) + ch, rd_i32(st, 0x1d0), rd_i32(st, 0x1d4),
                    st + 0x30, (uint8_t *)scratch2, arr_64[ch]);

        if (!ch_bypass && !ref_bypass) {
            ((fn208b8_t)(void *)(base + 0x108b8))(
                ref_mag, inv_ref_mag, (const float *)rd_p(st, 0x168), ref_nf,
                err_mag, mic_mag, mic_nf, ((float **)rd_p(st, 0x184))[ch],
                arr_62 + ch, (int *)rd_p(st, 0x1a4) + ch, sh_bins, sh_n, st + 0x30,
                arr_65[ch], rd_f(st, 0x20), rd_f(st, 0x24));
        }

        if (do_adapt && !ref_bypass) {
            if (n_bins > 0)
                aec_k_scale_copy(scratch1, ref_mag, n_bins, arr_62[ch]);
            aec_k_aec_gain(ref_mag, echo_mag, scratch1, inv_ref_mag, err_mag, mic_nf, ref_nf,
                           echo_gain, erle, (const int *)rd_p(st, 0x1a4) + ch, n_bins, st + 0x30,
                           rd_f(st, 0x28), rd_f(st, 0x2c), arr_64[ch]);
            ((sync_t)(void *)(base + 0x10608))(
                err_spec, sh_err, w_main, w_shad, ref_mag, inv_ref_mag, ref_nf, err_mag,
                sh_err_mag, mic_mag, mic_nf, echo_gain, erle,
                ((int **)rd_p(st, 0x1a0))[ch], (int *)div_cnt, sh_bins, n_bins, sh_n, st + 0x30);
            aec_k_step_size(ref_mag, err_mag, echo_gain, mu_buf,
                            n_bins, (int)*(const int16_t *)(in_info + 0x40));
            aec_lib_sparse_adapt((const float *const *)x_ring, w_shad, sh_err, ref_mag, scratch1,
                                 ref_nf, mic_nf, scratch0, sh_bins, slot, sh_n, st + 0x30);
            /* Main adapt & echo peak (routed through base so hooked filter/adapt compose) */
            ((adapt_main_t)(void *)(base + 0x10140))(
                x_ring, w_main, err_spec, (float *)rd_p(st, 0x140),
                scratch1, mic_nf, scratch0, mu_buf,
                slot, n_bins, blocks);
            ((peak_t)(void *)(base + 0x10530))(
                w_main, rd_i32(st, 0x1dc), rd_i32(st, 0x1e0), rd_i32(st, 0x1e4),
                (int *)rd_p(st, 0x1ec) + ch, rd_i32(st, 0x1e8),
                (float *)rd_p(st, 0x1f4) + ch, rd_f(st, 0x9c));
        }

        if (n_bins > 0) {
            struct aec_post_args pa;
            pa.out_4 = (float *)rd_p(out_info, 0x04);
            pa.echo_spec = echo_spec;
            pa.erle = erle;
            pa.ref_mag = ref_mag;
            pa.echo_gain = echo_gain;
            pa.err_spec = err_spec;
            pa.mic_spec = mic;
            pa.ref_nf = ref_nf;
            pa.div_cnt = div_cnt;
            pa.n_bins = n_bins;
            aec_k_aec_post(&pa);
        }

        if (*(const int8_t *)(in_info + 0x61) != 0) {
            err_spec[0] = 0.0f;
            err_spec[1] = 0.0f;
            ((copy_t)(void *)(base + 0x35d60))(err_spec + 2, mic + 2, total_bins - 1);
        }

        if (*(const int8_t *)(st + 0x21d) != 0) {
            float v = vad_energy * arr_62[ch];
            if (!(max_ch_e > v))
                max_ch_e = v;
        }
    }

    if (*(const int8_t *)(st + 0x21d) != 0)
        aec_lib_aec_energy_cold(base, st, in_info, out_info, max_ch_e);

    /* Channel averages + delay slot update + ERLE mean */
    {
        const float *arr_64 = (const float *)rd_p(st, 0x190);
        const float *dtd_val = (const float *)rd_p(st, 0x198);
        const float *pk_avg = (const float *)rd_p(st, 0x1f4);
        float s20 = 0.0f, s24 = 0.0f, spk = 0.0f;
        float avg_pk, bias, x;
        for (ch = 0; ch < n_ch; ch++) {
            s20 += arr_64[ch];
            s24 += dtd_val[ch];
            spk += pk_avg[ch];
        }
        s20 *= inv_n_ch;
        s24 *= inv_n_ch;
        *(float *)(out_info + 0x20) = s20;
        *(float *)(out_info + 0x24) = s24;
        avg_pk = spk * inv_n_ch;
        *(float *)(st + 0x1f8) = avg_pk;
        x = (rd_f(st, 0x200) + avg_pk) - (float)(int)avg_pk;
        bias = (x > 0.5f) ? u2f(0x3dcccccd) : u2f(0xbdcccccd);
        *(float *)(st + 0x200) = bias;
        *(int32_t *)(st + 0x1f0) = (int)((avg_pk + bias) + 0.5f);
        {
            const float *erle0 = ((const float *const *)rd_p(st, 0x180))[0];
            float es = 0.0f;
            for (i = 3; i < n_bins - 3; i++)
                es += erle0[i];
            erle_mean = es / (float)(n_bins - 6);
        }
        {
            uint8_t b2c = 0;
            if (((1.0f > s24 || erle_mean > rd_f(st, 0x11c)) && *(const uint8_t *)(out_info + 0x2a) != 0) ||
                frame_cnt <= (int)*(const int16_t *)(st + 0x120))
                b2c = 1;
            *(uint8_t *)(out_info + 0x2c) = b2c;
        }
    }

    slot++;
    if (slot == blocks)
        slot = 0;
    *(int32_t *)(st + 0x1b4) = slot;
    if (frame_cnt <= 0x0bb7)
        *(int32_t *)(st + 0x1bc) = frame_cnt + 1;

    if (taps)
        aec_lib_process_taps(taps, mic_specs, ref_specs, st, out_info, &erle_mean, &vad_energy);

    return 0;
}

#ifndef __SH4__
/* Host C equivalents of aec_sse_lib_sh4.S, operation by operation. */

void aec_k_vmul(float *dst, const float *a, const float *b, int n)
{
    int i;
    for (i = 0; i < n; i++)
        dst[i] = a[i] * b[i];
}

void aec_k_vmac(float *dst, const float *a, const float *b, int n)
{
    int i;
    for (i = 0; i < n; i++)
        dst[i] += a[i] * b[i];
}

void aec_k_csub(float *dst, const float *a, const float *b, int n)
{
    int i;
    for (i = 0; i < 2 * n; i++)
        dst[i] = a[i] - b[i];
}

void aec_k_cpow(float *dst, const float *x, int n)
{
    int i;
    for (i = 0; i < n; i++)
        dst[i] = x[2 * i] * x[2 * i] + x[2 * i + 1] * x[2 * i + 1];
}

void aec_k_cpow_add(float *dst, const float *x, int n)
{
    int i;
    for (i = 0; i < n; i++)
        dst[i] += x[2 * i] * x[2 * i] + x[2 * i + 1] * x[2 * i + 1];
}

void aec_k_fastlog(const float *src, float *dst, int n)
{
    int i;
    const float th = u2f(0x3a83126fu), c7 = u2f(0x439683d7u), c6 = u2f(0x444a2248u);
    const float c5 = u2f(0x43d31bfbu), c4 = u2f(0x449999a2u), c3 = u2f(0xc53b8000u);
    for (i = 0; i < n; i++) {
        float x = src[i];
        if (x > th) {
            uint32_t u = f2u(x);
            int16_t e = (int16_t)((int)(u >> 23) - 0x7e);
            float m = u2f((u & 0x807fffffu) | 0x3f000000u);
            dst[i] = ((float)e * c7 - c6) + (c4 - m * c5) * m;
        } else {
            dst[i] = c3;
        }
    }
}

void aec_k_fastexp(const float *src, float *dst, int n)
{
    int i;
    const float c6 = u2f(0x3ad9b4b5u), c4 = u2f(0x3eaf7778u);
    const float c3 = u2f(0x3f26eae5u), c2 = u2f(0x3f804e5du);
    for (i = 0; i < n; i++) {
        float y = src[i] * c6;
        int16_t k = (int16_t)(int)y;
        float f, p;
        uint32_t u;
        if (y < 0.0f)
            k = (int16_t)(k - 1);
        f = y - (float)k;
        p = (f * c4 + c3) * f + c2;
        u = (f2u(p) & 0x407fffffu) | ((uint32_t)((int)k + 0x7f) << 23);
        dst[i] = u2f(u);
    }
}

void aec_k_band_ramp(int start, int end, const float *a, const float *b,
                     float *out, int flag, float f1, float f2, float f3, float f4, float f5, float step)
{
    int count = end - start, i;
    float t;
    if (count <= 0)
        return;
    t = flag ? ((float)count * step) : ((float)(count - 1) * step + 0.5f);
    for (i = start; i < end; i++) {
        float w = (1.0f > t) ? t : 1.0f;
        float v = w * f1 + (1.0f - w) * f2;
        if (b[i] > a[i])
            v = -v;
        t -= step;
        if (f3 > b[i] && f4 > v)
            v += (f4 - v) * f5;
        out[i] = v;
    }
}

int aec_k_rms16(const int16_t *x, int n)
{
    int32_t acc = 0, mean, r;
    int shift = 0, i;
    if (n <= 0)
        return 0;
    for (i = 0; i < n; i++) {
        int32_t sq = (int32_t)x[i] * (int32_t)x[i];
        acc += sq >> shift;
        if (acc > 0x3fffffff) {
            acc >>= 1;
            shift++;
        }
    }
    mean = acc / n;
    if (shift & 1) {
        mean <<= 1;
        shift--;
    }
    if (mean <= 0)
        return 0;
    r = (int32_t)sqrt((double)mean);
    if (r > 0x7fff)
        r = 0x7fff;
    r = (int16_t)r;
    r <<= (shift >> 1);
    if (r > 0x7fff)
        r = 0x7fff;
    return (int16_t)r;
}

void aec_k_clip_stats(const int16_t *x, int n, int16_t thresh, int16_t *out_clips, int32_t *stats)
{
    int16_t mn = x[0], mx = x[0];
    int clips = 0, i;
    int16_t *s16 = (int16_t *)stats;
    for (i = 0; i < n; i++) {
        int v = x[i];
        if (v < -thresh || v > thresh)
            clips++;
        if (v > mx)
            mx = (int16_t)v;
        else if (v < mn)
            mn = (int16_t)v;
    }
    if (mx > s16[4])
        s16[4] = mx;
    if (mn < s16[5])
        s16[5] = mn;
    *out_clips = (int16_t)clips;
    stats[1] += clips;
    stats[0]++;
}

void aec_k_ref_update(float *x_old, const float *x_new, float *power_sum, float *inv_power, int n, int do_inv)
{
    int i;
    for (i = 0; i < n; i++) {
        float o0 = x_old[2 * i], o1 = x_old[2 * i + 1];
        float n0 = x_new[2 * i], n1 = x_new[2 * i + 1];
        float p = power_sum[i] - (o0 * o0 + o1 * o1);
        x_old[2 * i] = n0;
        x_old[2 * i + 1] = n1;
        p += n0 * n0 + n1 * n1;
        power_sum[i] = p;
        if (do_inv)
            inv_power[i] = (p < 1.0f) ? 0.0f : (1.0f / p);
    }
}

void aec_k_sparse_filter(float *out, const float *const *xs, const float *const *ws,
                         const int *bins, int n, int blocks)
{
    int j, b;
    for (j = 0; j < n; j++) {
        int idx = bins[j];
        float sr = 0.0f, si = 0.0f;
        for (b = 0; b < blocks; b++) {
            const float *x = xs[b] + 2 * idx, *w = ws[b] + 2 * j;
            sr += x[0] * w[0] - x[1] * w[1];
            si += x[1] * w[0] + x[0] * w[1];
        }
        out[2 * j] = sr;
        out[2 * j + 1] = si;
    }
}

void aec_k_sparse_adapt_bin(const float *const *xs, float *const *ws, int idx8, int j8,
                            int blocks, float er, float ei)
{
    int b, idx = idx8 / 4, j = j8 / 4;
    for (b = 0; b < blocks; b++) {
        const float *x = xs[b] + idx;
        float *w = ws[b] + j;
        w[0] += er * x[0] + ei * x[1];
        w[1] += ei * x[0] - er * x[1];
    }
}

void aec_k_f2s16_zero(float *ring, int pos, int n1, int total, int16_t *out, float lim)
{
    int n2 = total - n1, i;
    float *p = ring + pos;
    for (i = 0; i < n1; i++) {
        float v = p[i];
        p[i] = 0.0f;
        *out++ = (int16_t)(int)((-lim > v) ? -lim : (v > lim ? lim : v));
    }
    for (i = 0; i < n2; i++) {
        float v = ring[i];
        ring[i] = 0.0f;
        *out++ = (int16_t)(int)((-lim > v) ? -lim : (v > lim ? lim : v));
    }
}

void aec_k_spec_stats(const float *X, float *power, float *mag, float *log_power,
                      int n, int init_flag, float up, float down)
{
    int i;
    aec_k_cpow(power, X, n);
    for (i = 0; i < n; i++) {
        float a = fabsf(X[2 * i]) + fabsf(X[2 * i + 1]);
        if (!init_flag) {
            mag[i] = a;
        } else {
            float d = a - mag[i];
            if (d > u2f(0x26901d7du))
                mag[i] += d * up;
            else if (d < u2f(0xa6901d7du))
                mag[i] += d * down;
        }
    }
    aec_k_fastlog(power, log_power, n);
}

void aec_k_nr_gain(const struct nr_gain_args *a)
{
    uint32_t i;
    float os = a->over_sub;
    const float eps = u2f(0x2edbe6ffu);
    for (i = 0; i < a->n_bins; i++) {
        float p, m, g_raw, g, pg;
        if (i > a->cutoff_bin)
            os += a->slope;
        p = a->sig_pow[i];
        if (a->mic_spec && i > 0) {
            float mp = a->mic_spec[2 * i] * a->mic_spec[2 * i] + a->mic_spec[2 * i + 1] * a->mic_spec[2 * i + 1];
            if (mp > p)
                p = mp;
        }
        pg = a->prev_gain[i];
        m = (pg > os) ? pg : os;
        g_raw = 1.0f - (a->noise_pow[i] / ((p + eps) * m));
        if (g_raw > a->ceil_val)
            g = 1.0f;
        else if (!a->warm || a->gain_floor > g_raw)
            g = a->gain_floor;
        else
            g = g_raw;
        a->cur_gain[i] = g;
        a->out_gain[i] = (pg > g) ? g : pg;
    }
}

void aec_k_rae_gain(const struct rae_gain_args *a)
{
    int i, n = a->n_bins;
    float g_prev = 0.0f, g_cur = 0.0f, rb_cur = 0.25f, last_o2 = 0.0f;
    for (i = 0; i < n; i++) {
        float v = a->in1c[i];
        float rb = (a->rae_buf1[i] > 0.25f) ? a->rae_buf1[i] : 0.25f;
        float g;
        if (a->flag_s && v > a->in04[i])
            v = a->clip_val;
        g = 1.0f - ((v * v) / (a->in14[i] * rb + u2f(0x2edbe6ffu))) * a->rae_mult;
        if (u2f(0x3a83126fu) > g)
            g = u2f(0x3a83126fu);
        else if (g > u2f(0x3f333333u))
            g = 1.0f;
        if (i == 0) {
            a->rae_buf1[0] = g;
            g_prev = g;
        } else if (i == 1) {
            g_cur = g;
            rb_cur = rb;
        } else {
            float mn = (g > g_prev) ? g_prev : g;
            float s = mn * a->f0 + g_cur * a->f11;
            float m2 = (rb_cur > s) ? s : rb_cur;
            a->rae_buf1[i - 1] = s;
            last_o2 = m2 * a->f7 + s * a->f10;
            a->rae_buf2[i - 1] = last_o2;
            g_prev = g_cur;
            g_cur = g;
            rb_cur = rb;
        }
    }
    a->rae_buf1[n - 1] = g_cur;
    a->rae_buf2[n - 1] = last_o2;
    a->rae_buf2[0] = a->rae_buf2[1];
}

void aec_k_cng_bin(uint32_t *seed_ptr, float *out_pair, float amp)
{
    uint32_t s = *seed_ptr;
    float u[4];
    int k;
    for (k = 0; k < 4; k++) {
        s = s * 0x7ff8a3edu + 0x2aa01d31u;
        u[k] = (float)s * u2f(0x30000000u) - 1.0f;
    }
    *seed_ptr = s;
    out_pair[0] = (u[0] + u[1]) * amp;
    out_pair[1] = (u[2] + u[3]) * amp;
}

void aec_k_nr_post_smooth(const float *in_04, float *work, int n_bins,
                          float a_fwd, float b_fwd, float a_bwd, float b_bwd)
{
    int i;
    work[0] = in_04[0] * 0.5f;
    work[1] = in_04[1] * 0.5f;
    for (i = 2; i < n_bins; i++)
        work[i] = work[i - 1] * b_fwd + in_04[i] * a_fwd;
    for (i = n_bins - 2; i >= 1; i--)
        work[i] = work[i + 1] * b_bwd + work[i] * a_bwd;
}

void aec_k_nr_apply_fast(const struct nr_apply_args *a)
{
    int i;
    int has_post = a->flags & 1;
    int do_rae_cng = a->flags & 2;
    for (i = 0; i < 2 * a->start_bin; i++)
        a->out_spec[i] = 0.0f;
    for (i = a->start_bin; i < a->end_bin; i++) {
        float r2 = a->rae_buf2 ? a->rae_buf2[i] : 1.0f;
        float g = a->rae_buf2 ? (r2 * a->nr_src[i]) : a->nr_src[i];
        int trig = 0;
        if (!(g > a->min_comb))
            g = a->min_comb;
        if (has_post)
            g *= a->post_gain[i];
        if (do_rae_cng && (0.01f > r2 || (0.1f > r2 && (a->in_04[i] * a->cng_f11) > (a->in_10[i] * r2))))
            trig = 1;
        else if (a->cng_f10 > g && (a->in_04[i] * a->cng_f10) > (a->in_10[i] * g))
            trig = 1;
        if (trig) {
            float amp = (a->in_04[i] * a->post_gain[i]) * a->cng_f0;
            aec_k_cng_bin(a->seed_ptr, a->out_spec + 2 * i, amp);
        } else {
            a->out_spec[2 * i] = a->in_spec[2 * i] * g;
            a->out_spec[2 * i + 1] = a->in_spec[2 * i + 1] * g;
        }
    }
    for (i = 2 * a->end_bin; i < 2 * a->total_bins; i++)
        a->out_spec[i] = 0.0f;
}

int aec_k_ana_ingest(const struct ana_ingest_args *a)
{
    int i, hop = a->n1 + a->n2;
    int rms = aec_k_rms16(a->in_pcm, hop);
    aec_k_clip_stats(a->in_pcm, hop, (int16_t)a->thresh, a->out_clips, a->stats);
    for (i = 0; i < a->n1; i++)
        a->ring_p1[i] = (float)a->in_pcm[i];
    for (i = 0; i < a->n2; i++)
        a->ring_p2[i] = (float)a->in_pcm[a->n1 + i];
    return rms;
}

int aec_k_ana_dc_check(float *spec, int n_bins, float dc_thresh)
{
    int i;
    float dc = fabsf(spec[0]) + fabsf(spec[1]);
    float thresh = (dc > 0.0f) ? (dc * dc_thresh) * u2f(0x3f820000u) : 0.0f;
    float sum = 0.0f;
    for (i = 0; i < n_bins; i++)
        sum += fabsf(spec[2 * i]) + fabsf(spec[2 * i + 1]);
    spec[0] = 0.0f;
    spec[1] = 0.0f;
    return (sum > thresh) ? 0 : 1;
}

int aec_k_syn_out(float *ring_p1, int n1, float *ring_p2, int n2, int16_t *out_pcm, float scale, float lim)
{
    int i, hop = n1 + n2;
    for (i = 0; i < n1; i++)
        ring_p1[i] *= scale;
    for (i = 0; i < n2; i++)
        ring_p2[i] *= scale;
    for (i = 0; i < n1; i++) {
        float v = ring_p1[i];
        ring_p1[i] = 0.0f;
        out_pcm[i] = (v < -lim) ? (int16_t)(int)(-lim) : (v > lim ? (int16_t)(int)lim : (int16_t)(int)v);
    }
    for (i = 0; i < n2; i++) {
        float v = ring_p2[i];
        ring_p2[i] = 0.0f;
        out_pcm[n1 + i] = (v < -lim) ? (int16_t)(int)(-lim) : (v > lim ? (int16_t)(int)lim : (int16_t)(int)v);
    }
    return aec_k_rms16(out_pcm, hop);
}

void aec_k_step_size(const float *a, const float *b, const float *c, float *out, int n, int extra)
{
    int i;
    const float eps = u2f(0x2edbe6ffu);
    const float pt1 = u2f(0x3dcccccd);
    for (i = 0; i < n; i++) {
        float num = a[i] * c[i];
        float den = b[i] + eps;
        float v;
        if (num > den)
            v = 1.0f;
        else if (den * pt1 > num)
            v = 0.0f;
        else {
            float q = num / den;
            v = q * q;
        }
        if (extra > 0)
            v = (v * pt1) * v;
        out[i] = v;
    }
}

static float smooth_step_c(float cur, float m, float u, float d)
{
    const float eps = u2f(0x26901d7du), neps = u2f(0xa6901d7du);
    float diff = m - cur;
    if (diff > eps)
        cur += diff * u;
    else if (neps > diff)
        cur += diff * d;
    return cur;
}

void aec_k_far_vad_mag(const struct far_vad_mag_args *a)
{
    int i;
    const float eps = u2f(0x2edbe6ffu);
    for (i = 0; i < a->n_bins; i++) {
        float m = fabsf(a->ref_spec[2 * i]) + fabsf(a->ref_spec[2 * i + 1]);
        float c1 = smooth_step_c(a->mag1[i], m, a->u1, a->d1);
        a->mag1[i] = c1;
        a->mag2[i] = smooth_step_c(a->mag2[i], m, a->u2, a->d2);
        a->inv_mag[i] = a->do_inv ? ((c1 > eps) ? (1.0f / c1) : 1.0f) : 0.0f;
    }
    if (a->n_bins > 1) {
        a->mag1[0] = a->mag1[1];
        if (a->do_inv)
            a->inv_mag[0] = a->inv_mag[1];
    }
}

void aec_k_far_vad_bwd_sum(const float *mag1, float *work, const float *nf, int n,
                           int b0, int b1, float *sums, float alpha)
{
    int i;
    float om = 1.0f - alpha;
    float s0 = 0.0f, s1 = 0.0f;
    work[0] = (mag1[1] + mag1[2]) * 0.5f;
    for (i = 1; i < n; i++)
        work[i] = mag1[i] * alpha + work[i - 1] * om;
    for (i = n - 2; i >= 0; i--)
        work[i] = work[i] + (work[i + 1] - work[i]) * om;
    for (i = b0; i < b1; i++) {
        s0 += work[i];
        s1 += nf[i];
    }
    sums[0] = s0;
    sums[1] = s1;
}

void aec_k_far_vad_nf(const float *work, float *nf, int n, float up_mult, float dn_alpha)
{
    int i;
    for (i = 0; i < n; i++) {
        float diff = work[i] - nf[i];
        if (diff > 0.0f)
            nf[i] *= up_mult;
        else {
            float v = nf[i] + diff * dn_alpha;
            nf[i] = (v > 1.0f) ? v : 1.0f;
        }
    }
}

int aec_k_dtd_pass1(const struct dtd_p1_args *a)
{
    int k = a->start_bin, j = a->start_bin, c5 = 0;
    float om = 1.0f - a->smooth_a;
    int first = 1;
    do {
        float fl = a->noise_floor[k] * a->nf_scale;
        float mc, ma, mb;
        if (!(fl > a->nf_min))
            fl = a->nf_min;
        mc = fabsf(a->spec_c[2 * k]) + fabsf(a->spec_c[2 * k + 1]);
        if (!(mc > fl))
            mc = fl;
        ma = fabsf(a->spec_a[2 * k]) + fabsf(a->spec_a[2 * k + 1]);
        if (!(ma > fl))
            ma = fl;
        mb = fabsf(a->spec_b[2 * k]) + fabsf(a->spec_b[2 * k + 1]);
        if (mb > fl && a->th_b * ma > mb)
            c5++;
        if (first) {
            a->cur_a[j] = mc;
            a->cur_b[j] = ma;
            first = 0;
        } else {
            a->cur_a[j] = a->cur_a[j - 1] * om + mc * a->smooth_a;
            a->cur_b[j] = a->cur_b[j - 1] * om + ma * a->smooth_a;
        }
        k += 2;
        j++;
    } while (k < a->end_bin);
    *a->out_last_j = j - 1;
    for (j = *a->out_last_j; j >= a->start_bin; j--) {
        a->cur_a[j] = a->cur_a[j + 1] * om + a->cur_a[j] * a->smooth_a;
        a->cur_b[j] = a->cur_b[j + 1] * om + a->cur_b[j] * a->smooth_a;
    }
    return c5;
}

void aec_k_dtd_pass2(const struct dtd_p2_args *a, int counts[5])
{
    int i, c0 = 0, c1 = 0, c2 = 0, c3 = 0, c4 = 0;
    const float k_pk = u2f(0x3d01871eu);
    for (i = 0; i < a->count; i++) {
        float ca = a->cur_a[i], cb = a->cur_b[i];
        float p_new = cb * k_pk;
        float p = (p_new > a->peak_arr[i]) ? p_new : (a->peak_arr[i] * a->peak_decay);
        a->peak_arr[i] = p;
        if (!(ca > p))
            continue;
        {
            float pa = a->prev_a[i], pb = a->prev_b[i];
            if (ca > pa * a->ratio_hi || cb > pb * a->ratio_hi ||
                pa * a->ratio_lo > ca || pb * a->ratio_lo > cb)
                continue;
        }
        if (ca > a->th0 * cb) {
            c1++;
            if (ca > a->th1 * cb) {
                c2++;
                c0++;
            }
        }
        if (cb > a->th2 * ca) {
            c3++;
            if (cb > a->th3 * ca)
                c4++;
        }
    }
    counts[0] = c0;
    counts[1] = c1;
    counts[2] = c2;
    counts[3] = c3;
    counts[4] = c4;
}

void aec_k_mic_nf(const float *a, const float *b, float *nf, int frame_cnt, int n, float up_mult, float dn_alpha)
{
    int i;
    for (i = 0; i < n; i++) {
        float m = (a[i] > b[i]) ? b[i] : a[i];
        float d = m - nf[i];
        if (frame_cnt > 9 && d > 0.0f)
            nf[i] *= up_mult;
        else
            nf[i] += d * dn_alpha;
    }
}

void aec_k_aec_gain(const float *ref_mag, const float *echo_mag, const float *ref_scaled,
                    const float *inv_ref_mag, const float *err_mag, const float *mic_nf,
                    const float *ref_nf, float *echo_gain, float *erle_arr, const int *cnt_ptr,
                    int n, const void *cfg_v, float up_mult, float dn_alpha, float dtd_val)
{
    const uint8_t *cfg = (const uint8_t *)cfg_v;
    int i;
    float c0, c1, c2, c3, c4;
    if (*cnt_ptr > rd_i32(cfg, 0x54) && !(dtd_val > u2f(0x3f666666u)))
        return;
    c0 = rd_f(cfg, 0x58);
    c1 = rd_f(cfg, 0x5c);
    c2 = rd_f(cfg, 0x60);
    c3 = rd_f(cfg, 0x64);
    c4 = rd_f(cfg, 0x68);
    for (i = 0; i < n; i++) {
        if (!(ref_scaled[i] > mic_nf[i] * c0)) {
            if (!(ref_scaled[i] > mic_nf[i] * c2) || !(ref_mag[i] > ref_nf[i] * c1))
                continue;
        }
        {
            float d = err_mag[i] * inv_ref_mag[i] - echo_gain[i];
            float ratio = err_mag[i] / (echo_mag[i] + u2f(0x1e3ce508u));
            float rc = (ratio > 1.0f) ? 1.0f : ratio;
            if (u2f(0xa6901d7du) > d)
                echo_gain[i] += d * dn_alpha;
            else if (d > 0.0f)
                echo_gain[i] *= up_mult;
            erle_arr[i] *= (erle_arr[i] > rc) ? c4 : c3;
        }
    }
}

void aec_k_subband_stats(const void *st_v, const void *bands_hdr_v, uint32_t frame_idx,
                         const float *in_14, const float *in_10, const float *st_0, const float *st_8)
{
    const uint8_t *st = (const uint8_t *)st_v;
    const uint8_t *hdr = (const uint8_t *)bands_hdr_v;
    int n_bands = rd_i32(hdr, 0);
    uint8_t *bands = (uint8_t *)rd_p(hdr, 4);
    const float *st_10 = (const float *)rd_p(st, 0x10);
    int k, i;
    for (k = 0; k < n_bands; k++) {
        uint8_t *b = bands + k * 0x40;
        int s0 = rd_i32(b, 0x30), len = rd_i32(b, 0x38);
        float inv_l = rd_f(b, 0x3c);
        float s1 = 0.0f, s2 = 0.0f, cur_log, ref_log, diff;
        for (i = 0; i < len; i++) {
            s1 += in_10[s0 + i];
            s2 += st_8[s0 + i];
        }
        s1 *= inv_l;
        s2 *= inv_l;
        aec_k_fastlog(&s1, &cur_log, 1);
        aec_k_fastlog(&s2, &ref_log, 1);
        diff = cur_log - ref_log;
        *(float *)(b + 0x00) = cur_log;
        *(float *)(b + 0x08) = ref_log;
        *(float *)(b + 0x0c) = diff;
        *(float *)(b + 0x10) = 100000.0f;
        if (diff > 0.0f) {
            float smax = 0.0f, sst0 = 0.0f, ssq = 0.0f, md, v;
            for (i = 0; i < len; i++) {
                float mx = (st_10[s0 + i] > in_14[s0 + i]) ? st_10[s0 + i] : in_14[s0 + i];
                float df = mx - st_0[s0 + i];
                smax += mx;
                sst0 += st_0[s0 + i];
                ssq += df * df;
            }
            md = (smax - sst0) * inv_l;
            v = ssq * inv_l - md * md;
            *(float *)(b + 0x10) = (v > 0.0f) ? v : 0.0f;
        }
        if (frame_idx <= 1u)
            *(float *)(b + 0x04) = cur_log;
        {
            float sm = rd_f(b, 0x04);
            float d2 = cur_log - sm;
            *(float *)(b + 0x04) = sm + d2 * rd_f(st, 0x50);
            *(float *)(b + 0x24) += (d2 * d2 - rd_f(b, 0x24)) * rd_f(st, 0x54);
            {
                float h = rd_f(b, 0x14) + rd_f(st, 0x30);
                if (rd_f(st, 0x44) > diff)
                    h = 0.0f;
                *(float *)(b + 0x14) = h;
            }
        }
    }
}

void aec_k_noise_tail(const struct noise_tail_args *a)
{
    int i;
    for (i = 0; i < a->n_bins; i++) {
        float v = a->st_0[i];
        float o, e;
        if (a->st_c)
            v += a->st_c[i];
        if (0.0f > v)
            v = 0.0f;
        a->st_0[i] = v;
        o = v + 175.0f;
        if (a->out_log)
            a->out_log[i] = o;
        aec_k_fastexp(&o, &e, 1);
        a->st_4[i] = e;
        a->st_8[i] = e * e;
        a->st_10[i] = a->in_14[i];
    }
}

void aec_k_noise_ramp_tail(const struct noise_ramp_tail_args *a)
{
    int count = a->end - a->start, i;
    float t;
    if (count <= 0)
        return;
    t = a->flag ? ((float)count * a->step) : ((float)(count - 1) * a->step + 0.5f);
    for (i = a->start; i < a->end; i++) {
        float w = (1.0f > t) ? t : 1.0f;
        float v = w * a->f1 + (1.0f - w) * a->f2;
        float ai = a->in_14[i];
        float bi = a->st_0[i];
        float s0, o, e;
        if (bi > ai)
            v = -v;
        t -= a->step;
        a->st_10[i] = ai;
        if (a->f3 > bi && a->f4 > v)
            v += (a->f4 - v) * a->f5;
        s0 = bi + v;
        if (0.0f > s0)
            s0 = 0.0f;
        a->st_0[i] = s0;
        o = s0 + 175.0f;
        if (a->out_log)
            a->out_log[i] = o;
        aec_k_fastexp(&o, &e, 1);
        a->st_4[i] = e;
        a->st_8[i] = e * e;
    }
}

void aec_k_scale_inplace(float *dst, int n, float scale)
{
    int i;
    for (i = 0; i < n; i++)
        dst[i] *= scale;
}

void aec_k_scale_copy(float *dst, const float *src, int n, float scale)
{
    int i;
    for (i = 0; i < n; i++)
        dst[i] = src[i] * scale;
}

void aec_k_aec_echo_smooth_vad(const float *echo_spec, float *echo_mag, const float *erle,
                               const float *mic_mag, const float *mic_nf, int n,
                               float u, float d, float *sums)
{
    int i;
    float s0 = 0.0f, s1 = 0.0f;
    for (i = 0; i < n; i++) {
        float m = fabsf(echo_spec[2 * i]) + fabsf(echo_spec[2 * i + 1]);
        float c = smooth_step_c(echo_mag[i], m, u, d);
        echo_mag[i] = c;
        if (sums && (i & 1) == 0) {
            s0 += (u2f(0x3f333333u) > erle[i]) ? c : mic_mag[i];
            s1 += mic_nf[i];
        }
    }
    if (sums && n > 0) {
        sums[0] = s0;
        sums[1] = s1;
    }
}

void aec_k_aec_err_smooth_nf(const struct aec_err_smooth_args *a)
{
    int i;
    for (i = 0; i < a->n_bins; i++) {
        float mr = a->mic[2 * i], mi = a->mic[2 * i + 1];
        float er = (i == 0) ? 0.0f : (mr - a->echo_spec[2 * i]);
        float ei = (i == 0) ? 0.0f : (mi - a->echo_spec[2 * i + 1]);
        float em, mm;
        a->err_spec[2 * i] = er;
        a->err_spec[2 * i + 1] = ei;
        em = smooth_step_c(a->err_mag[i], fabsf(er) + fabsf(ei), a->u_err, a->d_err);
        a->err_mag[i] = em;
        mm = smooth_step_c(a->mic_mag[i], fabsf(mr) + fabsf(mi), a->u_mic, a->d_mic);
        a->mic_mag[i] = mm;
        if (a->mic_nf) {
            float mn = (mm > em) ? em : mm;
            float nf = a->mic_nf[i];
            float diff = mn - nf;
            if (a->frame_cnt > 9 && diff > 0.0f)
                nf *= a->nf_up;
            else
                nf += diff * a->nf_dn;
            a->mic_nf[i] = nf;
        }
    }
    for (i = a->n_bins; i < a->total_bins; i++) {
        a->err_spec[2 * i] = a->mic[2 * i];
        a->err_spec[2 * i + 1] = a->mic[2 * i + 1];
    }
}

void aec_k_aec_sh_err_smooth(const float *mic, const float *sh_echo, float *sh_err,
                             float *sh_err_mag, const int *sh_bins, int sh_n, float u, float d)
{
    int j;
    for (j = 0; j < sh_n; j++) {
        int b = sh_bins[j];
        float er = mic[2 * b] - sh_echo[2 * j];
        float ei = mic[2 * b + 1] - sh_echo[2 * j + 1];
        sh_err[2 * j] = er;
        sh_err[2 * j + 1] = ei;
        sh_err_mag[j] = smooth_step_c(sh_err_mag[j], fabsf(er) + fabsf(ei), u, d);
    }
}

void aec_k_aec_post(const struct aec_post_args *a)
{
    int i;
    const float k = u2f(0x3fb47ae1u);
    for (i = 0; i < a->n_bins; i++) {
        float rm = a->ref_mag[i];
        float o = a->out_4[i];
        float v1 = (fabsf(a->echo_spec[2 * i]) + fabsf(a->echo_spec[2 * i + 1])) * a->erle[i];
        float v2;
        if (v1 > o)
            o = v1;
        v2 = rm * a->echo_gain[i];
        if (v2 > o)
            o = v2;
        a->out_4[i] = o;
        if (rm > a->ref_nf[i]) {
            float e = fabsf(a->err_spec[2 * i]) + fabsf(a->err_spec[2 * i + 1]);
            float m = (fabsf(a->mic_spec[2 * i]) + fabsf(a->mic_spec[2 * i + 1])) * k;
            int32_t c = a->div_cnt[i] - 1;
            if (c < 0)
                c = 0;
            if (e > m) {
                c += 2;
                a->err_spec[2 * i] = a->mic_spec[2 * i];
                a->err_spec[2 * i + 1] = a->mic_spec[2 * i + 1];
            }
            a->div_cnt[i] = c;
        }
    }
}
#endif
