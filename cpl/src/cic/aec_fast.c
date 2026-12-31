/* aec_fast.h. The FFT's passes are the AAC filterbank's (aac_fb_kernels.h). */
#include "aec_fast.h"

#include <math.h>
#include <stdint.h>
#include <string.h>

#include "aac_fb.h"
#include "aac_fb_kernels.h"

#define PI 3.14159265358979323846

int aec_fft_open(struct aec_fft *f, int n)
{
    static const int order[3] = {2, 3, 1};           /* as aac_k_r4 reads them: (sin, cos) of each */
    int p, i, j, l1, ido;
    memset(f, 0, sizeof(*f));
    for (p = 2, i = 16; i < n && p < AEC_FFT_PASSES; p++)
        i *= 4;
    if (i != n)
        return -1;
    f->n = n;
    f->passes = p;
    for (p = 0, l1 = 1, ido = n / 4; p < f->passes - 1; p++, l1 *= 4, ido /= 4) {
        float *o = f->w[p] = aac_fb_alloc(sizeof(float) * 6 * (size_t)ido);
        if (!o) {
            aec_fft_close(f);
            return -1;
        }
        for (i = 0; i < ido; i++)
            for (j = 0; j < 3; j++) {
                const double a = 2.0 * PI * order[j] * l1 * i / n;
                *o++ = (float)sin(a);
                *o++ = (float)cos(a);
            }
    }
    return 0;
}

void aec_fft_close(struct aec_fft *f)
{
    int p;
    for (p = 0; p < AEC_FFT_PASSES - 1; p++)
        aac_fb_free(f->w[p]);
    memset(f, 0, sizeof(*f));
}

enum { HALF = AEC_REAL / 2 };
static struct {
    int ok;
    float *tab, *align;                              /* tab: 64 pairs W_256[0..63] + 64 pairs h[1..64] (1 KB); align: 4-byte/alias fallback */
} real;

int aec_real_open(void)
{
    int k;
    if (real.ok)
        return 0;
    real.tab = aac_fb_alloc(sizeof(float) * 256);
    real.align = aac_fb_alloc(sizeof(float) * 2 * (HALF + 1));
    if (!real.tab || !real.align) {
        aac_fb_free(real.tab);
        aac_fb_free(real.align);
        memset(&real, 0, sizeof(real));
        return -1;
    }
    for (k = 0; k < 64; k++) {
        const double a = 2.0 * PI * k / HALF;
        real.tab[2 * k] = (float)sin(a);
        real.tab[2 * k + 1] = (float)cos(a);
    }
    for (k = 1; k <= 64; k++) {
        const double a = PI * k / HALF;
        real.tab[128 + 2 * (k - 1)] = (float)(0.5 * cos(a));
        real.tab[128 + 2 * (k - 1) + 1] = (float)(0.5 * sin(a));
    }
    real.ok = 1;
    return 0;
}

void aec_real_forward(const float *x, float *spec)
{
    const float *in = x;
    float *out = spec;
    if (((uintptr_t)x & 7) != 0 || x == spec) {
        aec_k_copy(real.align, x, HALF);
        in = real.align;
    }
    if (((uintptr_t)spec & 7) != 0)
        out = real.align;
    aec_k_r256_fwd(out, in, real.tab);
    if (out != spec)
        aec_k_copy(spec, out, HALF + 1);
}

void aec_real_inverse(const float *spec, float *x)
{
    const float *in = spec;
    float *out = x;
    if (((uintptr_t)spec & 7) != 0 || spec == x) {
        aec_k_copy(real.align, spec, HALF + 1);
        in = real.align;
    }
    if (((uintptr_t)x & 7) != 0)
        out = real.align;
    aec_k_r256_inv(out, in, real.tab);
    if (out != x)
        aec_k_copy(x, out, HALF);
}

#ifndef __SH4__
/* The loops of aec_fast_sh4.S, operation by operation. */

void aec_k_mac(float *sum, const float *a, const float *b, int n)
{
    for (; n > 0; n--, sum += 2, a += 2, b += 2) {
        sum[0] = fmaf(a[0], b[0], sum[0]) - a[1] * b[1];
        sum[1] = fmaf(a[0], b[1], sum[1]) + a[1] * b[0];
    }
}

void aec_k_mac_conj(float *sum, const float *a, const float *b, int n)
{
    for (; n > 0; n--, sum += 2, a += 2, b += 2) {
        sum[0] = fmaf(b[0], a[0], sum[0]) + b[1] * a[1];
        sum[1] = fmaf(b[0], a[1], sum[1]) - b[1] * a[0];
    }
}

void aec_k_dot2(float *sum, const float *x, const float *y, const float *h, int n4)
{
    float s[4] = {0, 0, 0, 0}, t[4] = {0, 0, 0, 0};
    int i;
    for (; n4 > 0; n4--, x += 4, y += 4, h += 4)
        for (i = 0; i < 4; i++) {
            s[i] = fmaf(h[i], x[i], s[i]);
            t[i] = fmaf(h[i], y[i], t[i]);
        }
    sum[0] = (s[0] + s[1]) + (s[2] + s[3]);
    sum[1] = (t[0] + t[1]) + (t[2] + t[3]);
}

void aec_k_copy(float *dst, const float *src, int n)
{
    for (; n > 0; n--, dst += 2, src += 2) {
        dst[0] = src[0];
        dst[1] = src[1];
    }
}

void aec_k_filter(float *y, const float *const *x, const float *const *w, int blocks, int n)
{
    int i, k;
    for (i = 0; i < n; i++, y += 2) {
        float re = 0, im = 0;
        for (k = 0; k < blocks; k++) {
            const float *a = x[k] + 2 * i, *b = w[k] + 2 * i;
            re = fmaf(a[0], b[0], re) - a[1] * b[1];
            im = fmaf(a[0], b[1], im) + a[1] * b[0];
        }
        y[0] = re;
        y[1] = im;
    }
}

void aec_k_smooth(const float *x, float *y, int n, float up, float down)
{
    for (; n > 0; n--, x += 2, y++) {
        const float d = (fabsf(x[0]) + fabsf(x[1])) - *y;
        if (d > 0x1.203afap-50f)
            *y += d * up;
        else if (d < -0x1.203afap-50f)
            *y += d * down;
    }
}

static void tw_mul(float o[2], const float a[2], const float b[2])
{
    o[0] = fmaf(a[0], b[1], b[0] * a[1]);
    o[1] = fmaf(a[0], -b[0], b[1] * a[1]);
}

static void cmul_sc(float o[2], float re, float im, const float w[2])
{
    o[0] = fmaf(w[0], -im, re * w[1]);
    o[1] = fmaf(w[0], re, im * w[1]);
}

static void bfly4(const float *a, const float *b, const float *c, const float *d, float o[4][2])
{
    const float sr = a[0] + c[0], si = a[1] + c[1], tr = a[0] - c[0], ti = a[1] - c[1];
    const float vr = b[0] + d[0], vi = b[1] + d[1], ur = b[0] - d[0], ui = b[1] - d[1];
    o[0][0] = sr + vr; o[0][1] = si + vi;
    o[1][0] = tr - ui; o[1][1] = ti + ur;
    o[2][0] = sr - vr; o[2][1] = si - vi;
    o[3][0] = tr + ui; o[3][1] = ti - ur;
}

void aec_k_col16_fwd(float *out, const float *const rows[8], const float *tl, int rs, int n)
{
    static const float c2 = 0.70710678118654752440f;
    static const float w16_1[2] = {0.38268343236508977173f, 0.92387953251128675613f};
    static const float w16_3[2] = {0.92387953251128675613f, 0.38268343236508977173f};
    static const float w16_9[2] = {-0.38268343236508977173f, -0.92387953251128675613f};
    const int s2 = 2 * rs;
    int c;
    for (c = 0; c < n; c++, tl += 2, out += 2) {
        float x[8][2], t[4][2], o[4][2];
        float w1[2], w2[2], w3[2], w4[2], w8[2], w12[2];
        int r;
        for (r = 0; r < 7; r++) {
            x[r][0] = rows[r][2 * c];
            x[r][1] = rows[r][2 * c + 1];
        }
        if (rows[7]) {
            x[7][0] = rows[7][2 * c];
            x[7][1] = rows[7][2 * c + 1];
        } else {
            x[7][0] = x[7][1] = 0.0f;
        }
        w1[0] = tl[0]; w1[1] = tl[1];
        tw_mul(w2, w1, w1);
        tw_mul(w3, w1, w2);
        tw_mul(w4, w2, w2);
        tw_mul(w8, w4, w4);
        tw_mul(w12, w4, w8);

        for (r = 0; r < 4; r++) {
            t[r][0] = x[r][0] + x[r + 4][0];
            t[r][1] = x[r][1] + x[r + 4][1];
        }
        bfly4(t[0], t[1], t[2], t[3], o);
        out[0] = o[0][0]; out[1] = o[0][1];
        cmul_sc(out + 4 * s2, o[1][0], o[1][1], w4);
        cmul_sc(out + 8 * s2, o[2][0], o[2][1], w8);
        cmul_sc(out + 12 * s2, o[3][0], o[3][1], w12);

        for (r = 0; r < 4; r++) {
            t[r][0] = x[r][0] - x[r + 4][1];
            t[r][1] = x[r][1] + x[r + 4][0];
        }
        cmul_sc(t[1], t[1][0], t[1][1], w16_1);
        { float u = (t[2][0] - t[2][1]) * c2, v = (t[2][0] + t[2][1]) * c2; t[2][0] = u; t[2][1] = v; }
        cmul_sc(t[3], t[3][0], t[3][1], w16_3);
        for (r = 0; r < 4; r++)
            cmul_sc(t[r], t[r][0], t[r][1], w1);
        bfly4(t[0], t[1], t[2], t[3], o);
        out[1 * s2] = o[0][0]; out[1 * s2 + 1] = o[0][1];
        cmul_sc(out + 5 * s2, o[1][0], o[1][1], w4);
        cmul_sc(out + 9 * s2, o[2][0], o[2][1], w8);
        cmul_sc(out + 13 * s2, o[3][0], o[3][1], w12);

        for (r = 0; r < 4; r++) {
            t[r][0] = x[r][0] - x[r + 4][0];
            t[r][1] = x[r][1] - x[r + 4][1];
        }
        { float u = (t[1][0] - t[1][1]) * c2, v = (t[1][0] + t[1][1]) * c2; t[1][0] = u; t[1][1] = v; }
        { float u = -t[2][1], v = t[2][0]; t[2][0] = u; t[2][1] = v; }
        { float u = -(t[3][0] + t[3][1]) * c2, v = (t[3][0] - t[3][1]) * c2; t[3][0] = u; t[3][1] = v; }
        for (r = 0; r < 4; r++)
            cmul_sc(t[r], t[r][0], t[r][1], w2);
        bfly4(t[0], t[1], t[2], t[3], o);
        out[2 * s2] = o[0][0]; out[2 * s2 + 1] = o[0][1];
        cmul_sc(out + 6 * s2, o[1][0], o[1][1], w4);
        cmul_sc(out + 10 * s2, o[2][0], o[2][1], w8);
        cmul_sc(out + 14 * s2, o[3][0], o[3][1], w12);

        for (r = 0; r < 4; r++) {
            t[r][0] = x[r][0] + x[r + 4][1];
            t[r][1] = x[r][1] - x[r + 4][0];
        }
        cmul_sc(t[1], t[1][0], t[1][1], w16_3);
        { float u = -(t[2][0] + t[2][1]) * c2, v = (t[2][0] - t[2][1]) * c2; t[2][0] = u; t[2][1] = v; }
        cmul_sc(t[3], t[3][0], t[3][1], w16_9);
        for (r = 0; r < 4; r++)
            cmul_sc(t[r], t[r][0], t[r][1], w3);
        bfly4(t[0], t[1], t[2], t[3], o);
        out[3 * s2] = o[0][0]; out[3 * s2 + 1] = o[0][1];
        cmul_sc(out + 7 * s2, o[1][0], o[1][1], w4);
        cmul_sc(out + 11 * s2, o[2][0], o[2][1], w8);
        cmul_sc(out + 15 * s2, o[3][0], o[3][1], w12);
    }
}

void aec_k_col16_inv(float *out, const float *in, const float *tl, int rs, int n)
{
    static const float c2 = 0.70710678118654752440f;
    static const float w16_1[2] = {0.38268343236508977173f, 0.92387953251128675613f};
    static const float w16_3[2] = {0.92387953251128675613f, 0.38268343236508977173f};
    static const float w16_9[2] = {-0.38268343236508977173f, -0.92387953251128675613f};
    const int s2 = 2 * rs;
    int c;
    for (c = 0; c < n; c++, tl += 2, in += 2, out += 12) {
        float w1[2], w2[2], w3[2], w4[2], w8[2], w12[2];
        float y[6][2];
        int r;
        w1[0] = tl[0]; w1[1] = tl[1];
        tw_mul(w2, w1, w1);
        tw_mul(w3, w1, w2);
        tw_mul(w4, w2, w2);
        tw_mul(w8, w4, w4);
        tw_mul(w12, w4, w8);
        for (r = 0; r < 4; r++) {
            float a[2], b[2], c_[2], d[2], t[4][2];
            a[0] = in[r * s2]; a[1] = in[r * s2 + 1];
            cmul_sc(b, in[(r + 4) * s2], in[(r + 4) * s2 + 1], w4);
            cmul_sc(c_, in[(r + 8) * s2], in[(r + 8) * s2 + 1], w8);
            cmul_sc(d, in[(r + 12) * s2], in[(r + 12) * s2 + 1], w12);
            bfly4(a, b, c_, d, t);
            if (r == 0) {
                y[0][0] = t[0][0]; y[0][1] = t[0][1];
                y[1][0] = t[1][0]; y[1][1] = t[1][1];
                y[2][0] = t[2][0]; y[2][1] = t[2][1];
                y[3][0] = t[1][0]; y[3][1] = t[1][1];
                y[4][0] = t[2][0]; y[4][1] = t[2][1];
                y[5][0] = t[3][0]; y[5][1] = t[3][1];
            } else if (r == 1) {
                cmul_sc(t[0], t[0][0], t[0][1], w1);
                cmul_sc(t[1], t[1][0], t[1][1], w1);
                cmul_sc(t[2], t[2][0], t[2][1], w1);
                cmul_sc(t[3], t[3][0], t[3][1], w1);
                cmul_sc(t[1], t[1][0], t[1][1], w16_1);
                { float u = (t[2][0] - t[2][1]) * c2, v = (t[2][0] + t[2][1]) * c2; t[2][0] = u; t[2][1] = v; }
                cmul_sc(t[3], t[3][0], t[3][1], w16_3);
                y[0][0] += t[0][0]; y[0][1] += t[0][1];
                y[1][0] += t[1][0]; y[1][1] += t[1][1];
                y[2][0] += t[2][0]; y[2][1] += t[2][1];
                y[3][0] += t[1][1]; y[3][1] -= t[1][0];
                y[4][0] += t[2][1]; y[4][1] -= t[2][0];
                y[5][0] += t[3][1]; y[5][1] -= t[3][0];
            } else if (r == 2) {
                cmul_sc(t[0], t[0][0], t[0][1], w2);
                cmul_sc(t[1], t[1][0], t[1][1], w2);
                cmul_sc(t[2], t[2][0], t[2][1], w2);
                cmul_sc(t[3], t[3][0], t[3][1], w2);
                { float u = (t[1][0] - t[1][1]) * c2, v = (t[1][0] + t[1][1]) * c2; t[1][0] = u; t[1][1] = v; }
                { float u = -(t[3][0] + t[3][1]) * c2, v = (t[3][0] - t[3][1]) * c2; t[3][0] = u; t[3][1] = v; }
                y[0][0] += t[0][0]; y[0][1] += t[0][1];
                y[1][0] += t[1][0]; y[1][1] += t[1][1];
                y[2][0] -= t[2][1]; y[2][1] += t[2][0];
                y[3][0] -= t[1][0]; y[3][1] -= t[1][1];
                y[4][0] += t[2][1]; y[4][1] -= t[2][0];
                y[5][0] -= t[3][0]; y[5][1] -= t[3][1];
            } else {
                cmul_sc(t[0], t[0][0], t[0][1], w3);
                cmul_sc(t[1], t[1][0], t[1][1], w3);
                cmul_sc(t[2], t[2][0], t[2][1], w3);
                cmul_sc(t[3], t[3][0], t[3][1], w3);
                cmul_sc(t[1], t[1][0], t[1][1], w16_3);
                { float u = -(t[2][0] + t[2][1]) * c2, v = (t[2][0] - t[2][1]) * c2; t[2][0] = u; t[2][1] = v; }
                cmul_sc(t[3], t[3][0], t[3][1], w16_9);
                y[0][0] += t[0][0]; y[0][1] += t[0][1];
                y[1][0] += t[1][0]; y[1][1] += t[1][1];
                y[2][0] += t[2][0]; y[2][1] += t[2][1];
                y[3][0] -= t[1][1]; y[3][1] += t[1][0];
                y[4][0] -= t[2][1]; y[4][1] += t[2][0];
                y[5][0] -= t[3][1]; y[5][1] += t[3][0];
            }
        }
        for (r = 0; r < 6; r++) {
            out[2 * r] = y[r][0];
            out[2 * r + 1] = y[r][1];
        }
    }
}

static void phat_one(const float *z_nk, const float *z_k, float *sk, int have_s, float out[2])
{
    const float zr = z_nk[0], zi = z_nk[1], cr = z_k[0], ci = -z_k[1];
    const float mr = (zr + cr) * 0.5f, mi = (zi + ci) * 0.5f;
    const float ri = -(zr - cr) * 0.5f, rr = (zi - ci) * 0.5f;
    float sr = fmaf(mr, rr, mi * ri), si = fmaf(mr, -ri, mi * rr);
    float mag, inv;
    if (have_s) {
        sr = (sr + sk[0]) * 0.5f;
        si = (si + sk[1]) * 0.5f;
    }
    sk[0] = sr;
    sk[1] = si;
    mag = sqrtf(fmaf(sr, sr, si * si)) + 1e-9f;
    inv = 1.0f / mag;
    out[0] = sr * inv;
    out[1] = -(si * inv);
}

void aec_k_phat_pack(float *const ptrs[6], const float *hm, const float hr[2], int have_s, int n)
{
    float *z1 = ptrs[0], *z2 = ptrs[3], *s1 = ptrs[4], *s2 = ptrs[5];
    const float *z1b = ptrs[1], *z2n = ptrs[2];
    for (; n > 0; n--, z1 += 2, z1b += 2, z2n -= 2, z2 -= 2, s1 += 2, s2 -= 2, hm += 2) {
        float a[2], b[2], w[2], uv[2];
        float pr, pi, qr, qi;
        phat_one(z2n, z1, s1, have_s, a);
        phat_one(z1b, z2, s2, have_s, b);
        tw_mul(w, hr, hm);
        pr = a[0] + b[0];
        pi = a[1] - b[1];
        qr = a[0] - b[0];
        qi = a[1] + b[1];
        cmul_sc(uv, qr, qi, w);
        z1[0] = pr - uv[1];
        z1[1] = pi + uv[0];
        z2[0] = pr + uv[1];
        z2[1] = (-pi) + uv[0];
    }
}

static void wq_get(float w[2], const float *wq, int k)
{
    if (k < 64) {
        w[0] = wq[2 * k];
        w[1] = wq[2 * k + 1];
    } else if (k < 128) {
        w[0] = wq[2 * (k - 64) + 1];
        w[1] = -wq[2 * (k - 64)];
    } else {
        w[0] = -wq[2 * (k - 128)];
        w[1] = -wq[2 * (k - 128) + 1];
    }
}

static void p01_blk(float *dst, const float *in, int step, const float *wq, int j)
{
    float t[4][4][2], o[4][2], w[2], w1[3][2];
    int m, k;
    for (m = 0; m < 4; m++) {
        const int idx = j + 16 * m;
        bfly4(in + m * step, in + (m + 4) * step, in + (m + 8) * step, in + (m + 12) * step, o);
        t[0][m][0] = o[0][0]; t[0][m][1] = o[0][1];
        if (idx == 0) {
            t[1][m][0] = o[1][0]; t[1][m][1] = o[1][1];
            t[2][m][0] = o[2][0]; t[2][m][1] = o[2][1];
            t[3][m][0] = o[3][0]; t[3][m][1] = o[3][1];
        } else {
            wq_get(w, wq, 2 * idx); cmul_sc(t[2][m], o[2][0], o[2][1], w);
            wq_get(w, wq, 3 * idx); cmul_sc(t[3][m], o[3][0], o[3][1], w);
            wq_get(w, wq, idx);     cmul_sc(t[1][m], o[1][0], o[1][1], w);
        }
    }
    if (j != 0) {
        wq_get(w1[0], wq, 8 * j);
        wq_get(w1[1], wq, 12 * j);
        wq_get(w1[2], wq, 4 * j);
    }
    for (k = 0; k < 4; k++) {
        float *p = dst + 2 * (16 * k + j);
        bfly4(t[k][0], t[k][1], t[k][2], t[k][3], o);
        p[0] = o[0][0]; p[1] = o[0][1];
        if (j == 0) {
            p[128] = o[1][0]; p[129] = o[1][1];
            p[256] = o[2][0]; p[257] = o[2][1];
            p[384] = o[3][0]; p[385] = o[3][1];
        } else {
            cmul_sc(p + 256, o[2][0], o[2][1], w1[0]);
            cmul_sc(p + 384, o[3][0], o[3][1], w1[1]);
            cmul_sc(p + 128, o[1][0], o[1][1], w1[2]);
        }
    }
}

static void p23_blk(float *dst, const float *src, const float *wq)
{
    float t[4][4][2], o[4][2], w[2];
    int i, q;
    bfly4(src, src + 8, src + 16, src + 24, o);
    for (q = 0; q < 4; q++) {
        t[q][0][0] = o[q][0]; t[q][0][1] = o[q][1];
    }
    for (i = 1; i < 4; i++) {
        const int idx = 16 * i;
        bfly4(src + 2 * i, src + 8 + 2 * i, src + 16 + 2 * i, src + 24 + 2 * i, o);
        t[0][i][0] = o[0][0]; t[0][i][1] = o[0][1];
        wq_get(w, wq, idx);     cmul_sc(t[1][i], o[1][0], o[1][1], w);
        wq_get(w, wq, 2 * idx); cmul_sc(t[2][i], o[2][0], o[2][1], w);
        wq_get(w, wq, 3 * idx); cmul_sc(t[3][i], o[3][0], o[3][1], w);
    }
    for (q = 0; q < 4; q++) {
        bfly4(t[q][0], t[q][1], t[q][2], t[q][3], o);
        dst[2 * q] = o[0][0]; dst[2 * q + 1] = o[0][1];
        dst[2 * (q + 4)] = o[1][0]; dst[2 * (q + 4) + 1] = o[1][1];
        dst[2 * (q + 8)] = o[2][0]; dst[2 * (q + 8) + 1] = o[2][1];
        dst[2 * (q + 12)] = o[3][0]; dst[2 * (q + 12) + 1] = o[3][1];
    }
}

static void trans16(float *buf)
{
    int r, c;
    for (r = 0; r < 15; r++)
        for (c = r + 1; c < 16; c++) {
            float *a = buf + 2 * (16 * r + c), *b = buf + 2 * (16 * c + r);
            float t0 = a[0], t1 = a[1];
            a[0] = b[0]; a[1] = b[1];
            b[0] = t0; b[1] = t1;
        }
}

static void hq_get(float hk[2], const float *hq, int idx)
{
    if (idx <= 64) {
        hk[0] = hq[2 * (idx - 1)];
        hk[1] = hq[2 * (idx - 1) + 1];
    } else {
        hk[0] = hq[2 * (128 - idx - 1) + 1];
        hk[1] = hq[2 * (128 - idx - 1)];
    }
}

static void real_pair(float *lo, float *hi, const float *a, const float *b, const float *hq, int idx)
{
    float hk[2];
    const float er = 0.5f * (a[0] + b[0]), ei = 0.5f * (a[1] - b[1]), dr = a[1] + b[1], di = b[0] - a[0];
    float tr, ti;
    hq_get(hk, hq, idx);
    tr = fmaf(hk[0], dr, di * hk[1]);
    ti = fmaf(hk[0], di, -(dr * hk[1]));
    lo[0] = er + tr;
    lo[1] = ei + ti;
    hi[0] = er - tr;
    hi[1] = (-ei) + ti;
}

void aec_k_r256_fwd(float *spec, const float *x, const float *tab)
{
    const float *hq = tab + 128;
    float z0[32], z1[32];
    int j, k, m;
    for (j = 0; j < 16; j++)
        p01_blk(spec, x + 2 * j, 32, tab, j);
    p23_blk(z0, spec, tab);
    spec[0] = z0[0] + z0[1];
    spec[1] = 0.0f;
    spec[16] = z0[16];
    spec[17] = -z0[17];
    spec[2 * HALF] = z0[0] - z0[1];
    spec[2 * HALF + 1] = 0.0f;
    for (m = 1; m < 8; m++)
        real_pair(spec + 2 * m, spec + 2 * (16 - m), z0 + 2 * (16 - m), z0 + 2 * m, hq, 16 * m);
    p23_blk(z0, spec + 8 * 32, tab);
    for (m = 0; m < 8; m++)
        real_pair(spec + 8 * 32 + 2 * m, spec + 8 * 32 + 2 * (15 - m), z0 + 2 * (15 - m), z0 + 2 * m, hq, 16 * m + 8);
    for (k = 1; k < 8; k++) {
        const int k2 = 16 - k;
        p23_blk(z0, spec + k * 32, tab);
        p23_blk(z1, spec + k2 * 32, tab);
        for (m = 0; m < 8; m++) {
            real_pair(spec + k * 32 + 2 * m, spec + k2 * 32 + 2 * (15 - m), z1 + 2 * (15 - m), z0 + 2 * m, hq, 16 * m + k);
            real_pair(spec + k2 * 32 + 2 * m, spec + k * 32 + 2 * (15 - m), z0 + 2 * (15 - m), z1 + 2 * m, hq, 16 * m + k2);
        }
    }
    trans16(spec);
}

static void herm_pair(float *za, float *zb, const float *a, const float *b, const float *hq, int idx)
{
    float hk[2];
    const float pr = 0.5f * (a[0] + b[0]), pi = 0.5f * (a[1] - b[1]), qr = a[0] - b[0], qi = a[1] + b[1];
    float u, v;
    hq_get(hk, hq, idx);
    u = fmaf(hk[0], qr, -(qi * hk[1]));
    v = fmaf(hk[0], qi, qr * hk[1]);
    za[0] = pr - v;
    za[1] = pi + u;
    zb[0] = pr + v;
    zb[1] = (-pi) + u;
}

void aec_k_r256_inv(float *dst, const float *spec, const float *tab)
{
    const float *hq = tab + 128;
    float z0[32], z1[32];
    int j, k, m;
    z0[0] = 0.5f * (spec[0] + spec[2 * HALF]);
    z0[1] = 0.5f * (spec[0] - spec[2 * HALF]);
    z0[16] = spec[HALF];
    z0[17] = -spec[HALF + 1];
    for (m = 1; m < 8; m++) {
        const int idx = 16 * m;
        herm_pair(z0 + 2 * m, z0 + 2 * (16 - m), spec + 2 * idx, spec + 2 * (HALF - idx), hq, idx);
    }
    p01_blk(dst, z0, 2, tab, 0);
    for (m = 0; m < 8; m++) {
        const int idx = 16 * m + 8;
        herm_pair(z0 + 2 * m, z0 + 2 * (15 - m), spec + 2 * idx, spec + 2 * (HALF - idx), hq, idx);
    }
    p01_blk(dst, z0, 2, tab, 8);
    for (j = 1; j < 8; j++) {
        const int j2 = 16 - j;
        for (m = 0; m < 8; m++) {
            const int i1 = 16 * m + j, i2 = 16 * m + j2;
            herm_pair(z0 + 2 * m, z1 + 2 * (15 - m), spec + 2 * i1, spec + 2 * (HALF - i1), hq, i1);
            herm_pair(z1 + 2 * m, z0 + 2 * (15 - m), spec + 2 * i2, spec + 2 * (HALF - i2), hq, i2);
        }
        p01_blk(dst, z0, 2, tab, j);
        p01_blk(dst, z1, 2, tab, j2);
    }
    for (k = 0; k < 16; k++)
        p23_blk(dst + k * 32, dst + k * 32, tab);
    trans16(dst);
}
#endif
