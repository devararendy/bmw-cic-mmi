/* aec_sse_fuse.h. Defers frame n's AEC weight update into frame n+1's filter pass,
 * and skips identically-zero reference blocks and never-adapted weight groups. */
#include "aec_sse_fuse.h"

#include <math.h>
#include <stdint.h>
#include <string.h>

#include "aec_fast.h"
#include "aec_sse_lib.h"

#define MAX_BLOCKS 64
#define MAX_BINS 257
#define MAX_SLOTS 4

struct fuse_slot {
    int active;
    float *const *w;
    float *const *x;
    float *g;
    const float *x_oldest;
    int x_oldest_saved;
    int at, n, blocks;
    uint32_t g_mask[3];
    const float *xp[MAX_BLOCKS + 1]; /* xp[0] set by filter(); xp[1..blocks] = adapt X in k order */
};

struct x_track {
    int valid;
    float *const *x;
    int blocks, n;
    uint64_t nonzero; /* bit k == 0 only when x[k][0..2*n-1] is known all +/-0.0f */
};

struct w_track {
    int valid;
    float *const *w;
    int blocks, n;
    uint32_t nonzero_mask[3]; /* 1 bit per 4-bin group + tail; 0 only when W[0..blocks-1] known all +/-0.0f */
    uint64_t zeroed_blocks;
    int all_nonzero;
};

struct zero_entry {
    float *p;
    int n;
};

static uint8_t *g_fuse_lib_base;

void aec_fuse_init(uint8_t *base)
{
    g_fuse_lib_base = base;
}

static struct fuse_slot g_slots[MAX_SLOTS];
static struct x_track g_x_tracks[MAX_SLOTS];
static struct w_track g_w_tracks[MAX_SLOTS];
static struct zero_entry g_zeroed[64];
static int g_zeroed_cnt;
static int g_active_count;
static float g_x_saved[2 * MAX_BINS] __attribute__((aligned(8)));
static float g_g_backup[MAX_SLOTS][2 * MAX_BINS] __attribute__((aligned(8)));

static void __attribute__((noinline)) zeroed_record(float *p, int n)
{
    int i;
    for (i = 0; i < g_zeroed_cnt; i++) {
        if (g_zeroed[i].p == p) {
            if (n > g_zeroed[i].n)
                g_zeroed[i].n = n;
            return;
        }
    }
    if (g_zeroed_cnt < 64) {
        g_zeroed[g_zeroed_cnt].p = p;
        g_zeroed[g_zeroed_cnt].n = n;
        g_zeroed_cnt++;
    }
}

static void __attribute__((noinline)) zeroed_clear(float *p)
{
    int i;
    for (i = 0; i < g_zeroed_cnt; i++) {
        if (g_zeroed[i].p == p) {
            g_zeroed[i] = g_zeroed[--g_zeroed_cnt];
            return;
        }
    }
}

static int zeroed_has(float *p, int n)
{
    int i;
    for (i = 0; i < g_zeroed_cnt; i++)
        if (g_zeroed[i].p == p && g_zeroed[i].n >= n)
            return 1;
    return 0;
}

static inline int at8(const float *a, const float *b, const float *c)
{
    return (((uintptr_t)a | (uintptr_t)b | (uintptr_t)c) & 7) == 0;
}

static uint64_t blocks_mask(int blocks)
{
    return blocks >= 64 ? ~0ULL : ((1ULL << blocks) - 1ULL);
}

static void full_bin_mask(int n, uint32_t out[3])
{
    int groups = n >> 2, rem = n & 3;
    out[0] = groups >= 32 ? ~0u : (groups > 0 ? ((1u << groups) - 1u) : 0u);
    out[1] = groups > 32 ? ((groups >= 64) ? ~0u : ((1u << (groups - 32)) - 1u)) : 0u;
    out[2] = rem > 0 ? ((1u << rem) - 1u) : 0u;
}

static int mask_is_full(const uint32_t m[3], int n)
{
    uint32_t full[3];
    full_bin_mask(n, full);
    return (m[0] & full[0]) == full[0] && (m[1] & full[1]) == full[1] && (m[2] & full[2]) == full[2];
}

static void __attribute__((noinline))
mac_fallback(float *sum, const float *a, const float *b, int n)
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

static void __attribute__((noinline))
mac_conj_fallback(float *sum, const float *a, const float *b, int n)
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

static void __attribute__((noinline))
zero_inactive_g(float *g, const uint32_t mask[3], int n)
{
    int j, groups = n >> 2, base = n & ~3;
    for (j = 0; j < groups; j++) {
        if (!((mask[j >> 5] >> (j & 31)) & 1u))
            memset(g + 8 * j, 0, 8 * sizeof(float));
    }
    for (j = base; j < n; j++) {
        if (!((mask[2] >> (j - base)) & 1u)) {
            g[2 * j] = 0.0f;
            g[2 * j + 1] = 0.0f;
        }
    }
}

static struct fuse_slot *find_slot(float *const *w)
{
    int i;
    for (i = 0; i < MAX_SLOTS; i++)
        if (g_slots[i].active && g_slots[i].w == w)
            return &g_slots[i];
    return NULL;
}

static struct x_track *__attribute__((noinline))
get_x_track_cold(float *const *x, int blocks, int n)
{
    int i, k, free_i = 0;
    uint64_t nz = 0;
    for (i = 0; i < MAX_SLOTS; i++) {
        if (!g_x_tracks[i].valid || g_x_tracks[i].x == x) {
            free_i = i;
            break;
        }
    }
    for (k = 0; k < blocks; k++) {
        if (zeroed_has(x[k], n))
            zeroed_clear(x[k]);
        else
            nz |= 1ULL << k;
    }
    g_x_tracks[free_i].valid = 1;
    g_x_tracks[free_i].x = x;
    g_x_tracks[free_i].blocks = blocks;
    g_x_tracks[free_i].n = n;
    g_x_tracks[free_i].nonzero = nz;
    return &g_x_tracks[free_i];
}

static inline struct x_track *get_x_track(float *const *x, int blocks, int n)
{
    if (g_x_tracks[0].valid && g_x_tracks[0].x == x &&
        g_x_tracks[0].blocks == blocks && g_x_tracks[0].n == n)
        return &g_x_tracks[0];
    {
        int i;
        for (i = 1; i < MAX_SLOTS; i++)
            if (g_x_tracks[i].valid && g_x_tracks[i].x == x &&
                g_x_tracks[i].blocks == blocks && g_x_tracks[i].n == n)
                return &g_x_tracks[i];
    }
    return get_x_track_cold(x, blocks, n);
}

static struct w_track *__attribute__((noinline))
get_w_track_cold(float *const *w, int blocks, int n)
{
    int i, k, free_i = 0, all_z = 1;
    uint32_t m[3] = {0, 0, 0};
    for (i = 0; i < MAX_SLOTS; i++) {
        if (!g_w_tracks[i].valid || g_w_tracks[i].w == w) {
            free_i = i;
            break;
        }
    }
    for (k = 0; k < blocks; k++) {
        if (!zeroed_has(w[k], n)) {
            all_z = 0;
            break;
        }
    }
    if (all_z) {
        for (k = 0; k < blocks; k++)
            zeroed_clear(w[k]);
    } else {
        full_bin_mask(n, m);
    }
    g_w_tracks[free_i].valid = 1;
    g_w_tracks[free_i].w = w;
    g_w_tracks[free_i].blocks = blocks;
    g_w_tracks[free_i].n = n;
    g_w_tracks[free_i].nonzero_mask[0] = m[0];
    g_w_tracks[free_i].nonzero_mask[1] = m[1];
    g_w_tracks[free_i].nonzero_mask[2] = m[2];
    g_w_tracks[free_i].zeroed_blocks = 0;
    g_w_tracks[free_i].all_nonzero = !all_z;
    return &g_w_tracks[free_i];
}

static inline struct w_track *get_w_track(float *const *w, int blocks, int n)
{
    if (g_w_tracks[0].valid && g_w_tracks[0].w == w &&
        g_w_tracks[0].blocks == blocks && g_w_tracks[0].n == n)
        return &g_w_tracks[0];
    {
        int i;
        for (i = 1; i < MAX_SLOTS; i++)
            if (g_w_tracks[i].valid && g_w_tracks[i].w == w &&
                g_w_tracks[i].blocks == blocks && g_w_tracks[i].n == n)
                return &g_w_tracks[i];
    }
    return get_w_track_cold(w, blocks, n);
}

static void w_track_mark_mask(struct w_track *wt, const uint32_t m[3])
{
    if (!wt || wt->all_nonzero)
        return;
    wt->nonzero_mask[0] |= m[0];
    wt->nonzero_mask[1] |= m[1];
    wt->nonzero_mask[2] |= m[2];
    wt->zeroed_blocks = 0;
    wt->all_nonzero = mask_is_full(wt->nonzero_mask, wt->n);
}

static void w_track_mark_by_ptr(float *const *w, const uint32_t m[3])
{
    int i;
    for (i = 0; i < MAX_SLOTS; i++)
        if (g_w_tracks[i].valid && g_w_tracks[i].w == w) {
            w_track_mark_mask(&g_w_tracks[i], m);
            return;
        }
}

static void clear_slot(struct fuse_slot *s)
{
    if (s->active) {
        s->active = 0;
        g_active_count--;
    }
}

void aec_fuse_forget(void)
{
    int i;
    for (i = 0; i < MAX_SLOTS; i++) {
        g_slots[i].active = 0;
        g_x_tracks[i].valid = 0;
        g_w_tracks[i].valid = 0;
    }
    g_zeroed_cnt = 0;
    g_active_count = 0;
}

static void __attribute__((noinline))
flush_slot(struct fuse_slot *s)
{
    int k;
    if (!s->active)
        return;
    zero_inactive_g(s->g, s->g_mask, s->n);
    for (k = 0; k < s->blocks; k++)
        aec_k_mac_conj(s->w[k], s->g, s->xp[k + 1], s->n);
    w_track_mark_by_ptr(s->w, s->g_mask);
    clear_slot(s);
}

void aec_fuse_before_ref_overwrite(float *dst)
{
    int i, k;
    uint32_t union_mask[3] = {0, 0, 0};
    int need_copy = 0, copy_n = 0;

    /* Any overwritten X slot is conservatively marked non-zero until filter checks it. */
    if (g_zeroed_cnt)
        zeroed_clear(dst);
    for (i = 0; i < MAX_SLOTS; i++) {
        struct x_track *xt = &g_x_tracks[i];
        if (!xt->valid)
            continue;
        for (k = 0; k < xt->blocks; k++) {
            if (dst == xt->x[k]) {
                xt->nonzero |= 1ULL << k;
                break;
            }
        }
    }

    if (!g_active_count)
        return;
    for (i = 0; i < MAX_SLOTS; i++) {
        struct fuse_slot *s = &g_slots[i];
        if (!s->active)
            continue;
        if (dst == s->x_oldest && !s->x_oldest_saved) {
            union_mask[0] |= s->g_mask[0];
            union_mask[1] |= s->g_mask[1];
            union_mask[2] |= s->g_mask[2];
            if (s->n > copy_n)
                copy_n = s->n;
            need_copy = 1;
            continue;
        }
        if (dst == s->g) {
            flush_slot(s);
            continue;
        }
        for (k = 1; k <= s->blocks; k++) {
            if (dst == s->xp[k]) {
                flush_slot(s);
                break;
            }
        }
        if (!s->active)
            continue;
        for (k = 0; k < s->blocks; k++) {
            if (dst == s->w[k]) {
                flush_slot(s);
                break;
            }
        }
    }
    if (need_copy) {
        for (i = 0; i < MAX_SLOTS; i++) {
            if (g_slots[i].active && g_slots[i].x_oldest_saved)
                flush_slot(&g_slots[i]);
        }
        aec_k_copy_masked(g_x_saved, dst, union_mask, copy_n);
        for (i = 0; i < MAX_SLOTS; i++) {
            struct fuse_slot *s = &g_slots[i];
            if (s->active && dst == s->x_oldest && !s->x_oldest_saved) {
                s->x_oldest_saved = 1;
                s->xp[s->blocks] = g_x_saved;
            }
        }
    }
}

void aec_fuse_copy(float *dst, const float *src, int n)
{
    aec_fuse_before_ref_overwrite(dst);
    aec_k_copy(dst, src, n);
}

void aec_fuse_fill(float *dst, int n, float val)
{
    int i, k;
    uint32_t vbits;
    int is_z;
    memcpy(&vbits, &val, 4);
    is_z = (vbits & 0x7fffffffu) == 0u;
    if (g_active_count) {
        for (i = 0; i < MAX_SLOTS; i++) {
            struct fuse_slot *s = &g_slots[i];
            if (!s->active)
                continue;
            if (dst == s->g) {
                flush_slot(s);
                continue;
            }
            for (k = 1; k <= s->blocks; k++) {
                if (dst == s->xp[k]) {
                    clear_slot(s);
                    break;
                }
            }
            if (!s->active)
                continue;
            for (k = 0; k < s->blocks; k++) {
                if (dst == s->w[k]) {
                    clear_slot(s);
                    break;
                }
            }
        }
    }
    if (is_z)
        zeroed_record(dst, n);
    else if (g_zeroed_cnt)
        zeroed_clear(dst);
    for (i = 0; i < MAX_SLOTS; i++) {
        if (g_x_tracks[i].valid) {
            for (k = 0; k < g_x_tracks[i].blocks; k++) {
                if (dst == g_x_tracks[i].x[k]) {
                    if (is_z && n >= g_x_tracks[i].n)
                        g_x_tracks[i].nonzero &= ~(1ULL << k);
                    else
                        g_x_tracks[i].nonzero |= 1ULL << k;
                    break;
                }
            }
        }
        if (g_w_tracks[i].valid) {
            for (k = 0; k < g_w_tracks[i].blocks; k++) {
                if (dst == g_w_tracks[i].w[k]) {
                    if (is_z && n >= g_w_tracks[i].n) {
                        g_w_tracks[i].zeroed_blocks |= 1ULL << k;
                        if (g_w_tracks[i].zeroed_blocks == blocks_mask(g_w_tracks[i].blocks)) {
                            g_w_tracks[i].nonzero_mask[0] = 0;
                            g_w_tracks[i].nonzero_mask[1] = 0;
                            g_w_tracks[i].nonzero_mask[2] = 0;
                            g_w_tracks[i].all_nonzero = 0;
                            g_w_tracks[i].zeroed_blocks = 0;
                        }
                    } else {
                        full_bin_mask(g_w_tracks[i].n, g_w_tracks[i].nonzero_mask);
                        g_w_tracks[i].all_nonzero = 1;
                        g_w_tracks[i].zeroed_blocks = 0;
                    }
                    break;
                }
            }
        }
    }
    for (i = 0; i < n; i++) {
        dst[2 * i] = val;
        dst[2 * i + 1] = val;
    }
}

static void __attribute__((noinline))
filter_fallback_cold(float *const *x, float *const *w, float *y, int at, int n, int blocks)
{
    int k;
    for (k = 0; k < n; k++)
        y[2 * k] = y[2 * k + 1] = 0;
    for (k = 0; k < blocks; k++, at = at ? at - 1 : blocks - 1)
        mac_fallback(y, x[at], w[k], n);
}

void aec_fuse_filter(float *const *x, float *const *w, float *y, int at, int n, int blocks)
{
    const float *xs[MAX_BLOCKS], *ws[MAX_BLOCKS];
    int k, i, ok, nz;
    struct x_track *xt = NULL;
    struct w_track *wt = NULL;

    if (n > 0 && n <= MAX_BINS && blocks > 0 && blocks <= MAX_BLOCKS) {
        xt = get_x_track(x, blocks, n);
        wt = get_w_track(w, blocks, n);
        if (aec_k_is_zero(x[at], n))
            xt->nonzero &= ~(1ULL << at);
        else
            xt->nonzero |= 1ULL << at;
    }

    if (g_active_count) {
        struct fuse_slot *s = find_slot(w);
        if (s) {
            int next_at = s->at + 1;
            if (next_at == s->blocks)
                next_at = 0;
            if (s->x == x && s->n == n && s->blocks == blocks && at == next_at && s->x_oldest_saved &&
                at8(y, x[at], s->g)) {
                static const uint32_t all_ones[3] = {~0u, ~0u, ~0u};
                s->xp[0] = x[at];
                aec_k_filter_adapt(y, s->xp, w, s->g, blocks, n, s->g_mask,
                                   wt ? wt->nonzero_mask : all_ones);
                w_track_mark_mask(wt, s->g_mask);
                clear_slot(s);
                return;
            }
            flush_slot(s);
        }
    }

    if (xt && wt && (xt->nonzero == 0ULL ||
                     (wt->nonzero_mask[0] | wt->nonzero_mask[1] | wt->nonzero_mask[2]) == 0u)) {
        memset(y, 0, (size_t)(2 * n) * sizeof(float));
        return;
    }

    i = at;
    ok = n > 0 && blocks > 0 && blocks <= MAX_BLOCKS;
    nz = 0;
    for (k = 0; ok && k < blocks; k++, i = i ? i - 1 : blocks - 1) {
        ok = at8(x[i], w[k], y);
        if (!xt || ((xt->nonzero >> i) & 1ULL)) {
            xs[nz] = x[i];
            ws[nz] = w[k];
            nz++;
        }
    }
    if (ok) {
        if (nz == 0) {
            memset(y, 0, (size_t)(2 * n) * sizeof(float));
            return;
        }
        if (wt && !wt->all_nonzero)
            aec_k_filter_masked(y, xs, ws, nz, n, wt->nonzero_mask);
        else
            aec_k_filter(y, xs, ws, nz, n);
        return;
    }
    filter_fallback_cold(x, w, y, at, n, blocks);
}

static void __attribute__((noinline))
adapt_large_cold(float *const *x, float *const *w, const float *e, float *g,
                 const float *ref_pow, const float *floor_p, const float *inv_pow, const float *mu,
                 int at, int n, int blocks)
{
    int i, k;
    for (i = 0; i < n; i++) {
        float f2 = floor_p[i] + floor_p[i];
        if (ref_pow[i] > f2 && mu[i] != 0.0f) {
            float sc = mu[i] * inv_pow[i];
            g[2 * i] = e[2 * i] * sc;
            g[2 * i + 1] = sc * e[2 * i + 1];
        } else {
            g[2 * i] = 0.0f;
            g[2 * i + 1] = 0.0f;
        }
    }
    for (k = 0; k < blocks; k++, at = at ? at - 1 : blocks - 1)
        mac_conj_fallback(w[k], g, x[at], n);
}

static void __attribute__((noinline))
adapt_unaligned_cold(float *const *x, float *const *w, float *g, const uint32_t mask[3],
                     int at, int n, int blocks)
{
    int k;
    zero_inactive_g(g, mask, n);
    for (k = 0; k < blocks; k++, at = at ? at - 1 : blocks - 1)
        mac_conj_fallback(w[k], g, x[at], n);
    w_track_mark_by_ptr(w, mask);
}

static void __attribute__((noinline))
adapt_resolve_active_cold(float *const *w, float *g)
{
    int i;
    for (i = 0; i < MAX_SLOTS; i++) {
        if (!g_slots[i].active)
            continue;
        if (g_slots[i].w == w) {
            flush_slot(&g_slots[i]);
        } else if (g_slots[i].g == g) {
            aec_k_copy_masked(g_g_backup[i], g, g_slots[i].g_mask, g_slots[i].n);
            g_slots[i].g = g_g_backup[i];
        }
    }
}

void aec_fuse_adapt(float *const *x, float *const *w, const float *e, float *g,
                    const float *ref_pow, const float *floor_p, const float *inv_pow, const float *mu,
                    int at, int n, int blocks)
{
    int i, k, idx, ok;
    uint32_t mask[3];
    struct fuse_slot *s = NULL;

    if (g_active_count)
        adapt_resolve_active_cold(w, g);

    if (n > 0 && n <= MAX_BINS) {
        if (!aec_k_calc_g_masked(g, e, ref_pow, floor_p, inv_pow, mu, n, mask))
            return;
    } else {
        adapt_large_cold(x, w, e, g, ref_pow, floor_p, inv_pow, mu, at, n, blocks);
        return;
    }

    ok = blocks > 0 && blocks <= MAX_BLOCKS && (((uintptr_t)g & 7) == 0);
    if (ok) {
        for (i = 0; i < MAX_SLOTS; i++) {
            if (!g_slots[i].active) {
                s = &g_slots[i];
                break;
            }
        }
        if (!s)
            ok = 0;
    }
    if (ok) {
        idx = at;
        for (k = 0; k < blocks; k++, idx = idx ? idx - 1 : blocks - 1) {
            if (!at8(w[k], g, x[idx])) {
                ok = 0;
                break;
            }
            s->xp[k + 1] = x[idx];
        }
    }
    if (ok) {
        int next_at = at + 1;
        if (next_at == blocks)
            next_at = 0;
        s->w = w;
        s->x = x;
        s->g = g;
        s->x_oldest = x[next_at];
        s->x_oldest_saved = 0;
        s->at = at;
        s->n = n;
        s->blocks = blocks;
        s->g_mask[0] = mask[0];
        s->g_mask[1] = mask[1];
        s->g_mask[2] = mask[2];
        s->active = 1;
        g_active_count++;
        return;
    }

    adapt_unaligned_cold(x, w, g, mask, at, n, blocks);
}

void aec_fuse_track_peak(float *const *w, int bin_lo, int bin_hi, int count,
                         int *cur_bin, int max_blocks, float *avg, float alpha)
{
    int bin = *cur_bin;
    float a = *avg;
    struct fuse_slot *s = g_active_count ? find_slot(w) : NULL;
    if (s && max_blocks > s->blocks) {
        flush_slot(s);
        s = NULL;
    }
    for (; count > 0; count--) {
        int best_k;
        float d;
        bin++;
        if (bin >= bin_hi)
            bin = bin_lo;
        if (s && bin >= 0 && bin < s->n) {
            int base = s->n & ~3;
            int act = bin < base
                ? (int)((s->g_mask[bin >> 7] >> ((bin >> 2) & 31)) & 1u)
                : (int)((s->g_mask[2] >> (bin - base)) & 1u);
            if (!act) {
                best_k = aec_k_peak_bin(w, bin * 8, max_blocks);
            } else {
                const float *gb = s->g + 2 * bin;
                if (gb[0] == 0.0f && gb[1] == 0.0f)
                    best_k = aec_k_peak_bin(w, bin * 8, max_blocks);
                else
                    best_k = aec_k_peak_bin_adapt(w, s->xp + 1, gb, bin * 8, max_blocks);
            }
        } else {
            best_k = aec_k_peak_bin(w, bin * 8, max_blocks);
        }
        d = (float)best_k - a;
        if (d < -0x1.203afap-50f || d > 0x1.203afap-50f)
            a += d * alpha;
    }
    *cur_bin = bin;
    *avg = a;
}

static int __attribute__((noinline))
fuse_process_fallback(void *h_v, void *res_v, int16_t **mic_in, int16_t **recv_in, int16_t **ref_in)
{
    typedef int (*in_fn_t)(void *, uint32_t, int16_t **, int16_t **, int16_t **);
    typedef int (*out_fn_t)(void *, void *, int16_t **, int16_t **);
    uint8_t *base = g_fuse_lib_base;
    int *res = (int *)res_v;
    int rc;
    if (!h_v && !res_v)
        return 0x102;
    if (!h_v || !res_v)
        return 0x101;
    rc = ((in_fn_t)(void *)(base + 0x0ae58))(h_v, 0, mic_in, recv_in, ref_in);
    if (rc == 0)
        rc = ((out_fn_t)(void *)(base + 0x03144))(h_v, NULL, (int16_t **)(uintptr_t)res[2], (int16_t **)(uintptr_t)res[3]);
    return rc;
}

static inline int16_t round_to_i16(float v)
{
    return (int16_t)(int)(v < 0.0f ? (v - 0.5f) : (v + 0.5f));
}

int aec_fuse_process(void *h_v, void *res_v, int16_t **mic_in, int16_t **recv_in, int16_t **ref_in)
{
    typedef void (*vad1_fn_t)(void *, int, void *, void *);
    typedef void (*vad2_fn_t)(void *, void *, void *);

    uint8_t *base = g_fuse_lib_base;
    uint32_t *h = (uint32_t *)h_v;
    uint8_t *hb = (uint8_t *)h_v;
    uint32_t *res = (uint32_t *)res_v;
    uint8_t *fi, *aec_out, *vad_out;
    uint32_t local_dc[13];
    float *mic_spec[1], *ref_spec[1];
    uint32_t *ana_out, *ref_out, *spec_out, *noise_out;
    int16_t **send_out;
    const float *out_spec;
    int16_t clip_pct, clip_hold, countdown;

    if (!h || !res || h[0] != 0x00e6702fu || !mic_in || !mic_in[0] || !ref_in || !ref_in[0] || recv_in != NULL ||
        !res[2] || !((int16_t **)(uintptr_t)res[2])[0] ||
        *(const uint16_t *)(hb + 0x16) != 1 || *(const uint16_t *)(hb + 0x26) != 0 ||
        h[0x0b] != 1u || h[0x13] != 2u || h[0x14] != 1u ||
        h[0x17] == 2u || h[0x1c] == 2u || h[0x21] == 2u || h[0x24] == 2u ||
        h[0x25] == 2u || h[0x2d] == 2u || h[0x2f] == 2u ||
        *(const uint16_t *)(hb + 0xfa) != 1 || *(const uint16_t *)(hb + 0xfe) != 0 ||
        *(const uint16_t *)(hb + 0x100) != 1 || *(const uint16_t *)(hb + 0x102) != 1 ||
        *(const uint16_t *)(hb + 0x104) != 1 || *(const uint16_t *)(hb + 0x108) != 1 ||
        *(const int16_t *)(hb + 0xec) != *(const int16_t *)(hb + 0x20) ||
        h[0xaf] != 0u || hb[0x201] != 0 || hb[0x203] != 0)
        return fuse_process_fallback(h_v, res_v, mic_in, recv_in, ref_in);

    /* Keep error string at "no error" without dirtying the cache line every frame. */
    if (hb[300] != 'n' || hb[301] != 'o' || hb[302] != ' ' || hb[303] != 'e' ||
        hb[304] != 'r' || hb[305] != 'r' || hb[306] != 'o' || hb[307] != 'r' || hb[308] != '\0')
        memcpy(hb + 300, "no error", 9);

    if ((int32_t)h[0x82] == -1)
        h[0x82] = 0;
    fi = (uint8_t *)(uintptr_t)h[0x46];
    countdown = *(const int16_t *)(hb + 0x120);
    *(uint32_t *)(fi + 0x28) = h[0x47];
    *(int16_t *)(fi + 0x3c) = countdown;
    if (hb[0x206] != 0) {
        fi[0x55] = hb[0x1ff];
        fi[0x61] = (uint8_t)h[0x80];
        fi[0x54] = 0;
        *(uint32_t *)(fi + 0x2c) = 0;
        hb[0x206] = 0;
    }

    local_dc[6] = 0;
    local_dc[8] = 0;
    local_dc[9] = 0;
    local_dc[10] = 0;
    local_dc[11] = 0;
    local_dc[12] = 0;
    *(uint32_t *)(fi + 0x24) = 0;

    /* Mic and reference WOLA analysis filterbanks (0x11c00). */
    aec_lib_analysis(mic_in[0], h[0x28] == 2u, ((void **)(uintptr_t)h[0x84])[0], ((void **)(uintptr_t)h[0x86])[0]);
    ana_out = ((uint32_t **)(uintptr_t)h[0x86])[0];
    mic_spec[0] = (float *)(uintptr_t)ana_out[0];
    clip_pct = (int16_t)ana_out[2];
    clip_hold = (int16_t)ana_out[1];
    *(int16_t *)(fi + 0x3e) = clip_pct > 0 ? clip_pct : 0;
    *(int16_t *)(fi + 0x40) = clip_hold > 0 ? clip_hold : 0;
    fi[0x62] = (uint8_t)ana_out[3];

    aec_lib_analysis(ref_in[0], 0, ((void **)(uintptr_t)h[0x85])[0], ((void **)(uintptr_t)h[0x87])[0]);
    ref_out = ((uint32_t **)(uintptr_t)h[0x87])[0];
    ref_spec[0] = (float *)(uintptr_t)ref_out[0];
    fi[0x66] = (uint8_t)ref_out[3];

    /* AEC main frame (0x0e828). */
    aec_lib_aec_process(mic_spec, ref_spec, fi, (void *)(uintptr_t)h[0xa0], (void *)(uintptr_t)h[0xa1]);
    aec_out = (uint8_t *)(uintptr_t)h[0xa1];
    mic_spec[0] = (*(float ***)(void *)aec_out)[0];
    fi[0x5b] = aec_out[0x2a];
    fi[0x5f] = aec_out[0x2b];
    *(uint16_t *)(fi + 0x44) = *(const uint16_t *)(aec_out + 0x28);
    fi[0x60] = aec_out[0x2c];
    *(uint32_t *)(fi + 0x30) = *(const uint32_t *)(aec_out + 0x20);
    *(uint32_t *)(fi + 0x34) = *(const uint32_t *)(aec_out + 0x24);
    *(uint32_t *)(fi + 0x1c) = *(const uint32_t *)(aec_out + 0x04);

    /* Spectral power/mag/log (0x28308) and noise floor estimator (0x29268). */
    aec_lib_spec_stats(mic_spec[0], fi, ((void **)(uintptr_t)h[0x8c])[0], ((void ***)(uintptr_t)h[0x8d])[0]);
    spec_out = ((uint32_t **)(uintptr_t)h[0x8d])[0];
    local_dc[3] = spec_out[1];
    local_dc[4] = spec_out[0];
    local_dc[5] = spec_out[2];

    aec_lib_noise_est(h[0x47], local_dc, ((void **)(uintptr_t)h[0x8a])[0], ((float ***)(uintptr_t)h[0x8b])[0]);
    noise_out = ((uint32_t **)(uintptr_t)h[0x8b])[0];
    local_dc[0] = noise_out[1];
    local_dc[1] = noise_out[2];
    local_dc[2] = noise_out[0];
    local_dc[7] = noise_out[3];

    /* Zero-delay pointer bind into frame info. */
    ((uint32_t *)(void *)fi)[0] = (uint32_t)(uintptr_t)mic_spec[0];
    ((uint32_t *)(void *)fi)[1] = local_dc[0];
    ((uint32_t *)(void *)fi)[2] = local_dc[1];
    ((uint32_t *)(void *)fi)[3] = local_dc[2];
    ((uint32_t *)(void *)fi)[4] = local_dc[3];
    ((uint32_t *)(void *)fi)[5] = local_dc[4];
    ((uint32_t *)(void *)fi)[6] = local_dc[5];
    ((uint32_t *)(void *)fi)[8] = local_dc[7];
    ((uint32_t *)(void *)fi)[14] = 0;

    /* SNR / VAD helpers (0x2a444, 0x2a95c). */
    vad_out = (uint8_t *)(uintptr_t)h[0x8f];
    ((vad1_fn_t)(void *)(base + 0x2a444))(fi, 0, (void *)(uintptr_t)h[0x8e], vad_out);
    *(int16_t *)(fi + 0x4a) = round_to_i16(*(const float *)(vad_out + 0x08));
    *(int16_t *)(fi + 0x4c) = round_to_i16(*(const float *)(vad_out + 0x04));
    fi[0x59] = vad_out[0x19];
    *(int16_t *)(fi + 0x4e) = *(const int16_t *)(vad_out + 0x0c);

    ((vad2_fn_t)(void *)(base + 0x2a95c))(fi, (void *)(uintptr_t)h[0x8e], vad_out);
    *(uint32_t *)(fi + 0x50) = *(const uint32_t *)(vad_out + 0x10);
    fi[0x56] = vad_out[0x1a];
    fi[0x57] = vad_out[0x18];
    *(int16_t *)(fi + 0x48) = *(const int16_t *)(vad_out + 0x14);
    *(int16_t *)(fi + 0x42) = *(const int16_t *)(vad_out + 0x16);
    fi[0x58] = vad_out[0x1d];

    /* Advance frame counter and startup countdown. */
    *(uint32_t *)(fi + 0x28) = h[0x47];
    *(int16_t *)(fi + 0x3c) = countdown;
    h[0x47] += 1u;
    if (countdown != 0)
        *(int16_t *)(hb + 0x120) = (int16_t)(countdown - 1);

    /* Stage 2: NR + RAE (0x22848) and synthesis filterbank (0x12838) directly into send_out[0]. */
    out_spec = (const float *)(uintptr_t)((uint32_t *)(void *)fi)[0];
    if (h[0x12] == 2u || h[0x15] == 2u) {
        aec_lib_nr_rae(NULL, out_spec, 0, h[0x12] == 2u, h[0x15] == 2u,
                       fi, (void *)(uintptr_t)h[0x9e], (float **)(uintptr_t)h[0x9f]);
        out_spec = *(float *const *)(uintptr_t)h[0x9f];
    }
    send_out = (int16_t **)(uintptr_t)res[2];
    if (*(const uint32_t *)((const uint8_t *)(uintptr_t)h[0x88] + 0x04) == (uint32_t)(*(const uint16_t *)(hb + 0xe2)) &&
        *(void *const *)((const uint8_t *)(uintptr_t)h[0x88] + 0x8c) == NULL) {
        aec_lib_synthesis(out_spec, h[0x29] == 2u, h[0x27] == 2u, 1,
                          fi, (void *)(uintptr_t)h[0x88], send_out);
    } else {
        aec_lib_synthesis(out_spec, h[0x29] == 2u, h[0x27] == 2u, 1,
                          fi, (void *)(uintptr_t)h[0x88], (int16_t **)(uintptr_t)h[0x89]);
        memcpy(send_out[0], *(const void *const *)(uintptr_t)h[0x89], (size_t)(*(const uint16_t *)(hb + 0xe2)) * 2u);
    }
    hb[0x207] = 0;
    return 0;
}

#ifndef __SH4__
/* Host C reference of aec_sse_fuse_sh4.S, operation by operation (fmaf for each fmac). */

void aec_k_filter_adapt(float *y, const float *const *xp, float *const *w, const float *g,
                        int blocks, int n, const uint32_t g_mask[3], const uint32_t w_mask[3])
{
    int i, k, base = n & ~3;
    for (i = 0; i < n; i++, y += 2) {
        int g_act = i < base
            ? (int)((g_mask[i >> 7] >> ((i >> 2) & 31)) & 1u)
            : (int)((g_mask[2] >> (i - base)) & 1u);
        float re = 0.0f, im = 0.0f;
        if (g_act) {
            const float gr = g[2 * i], gi = g[2 * i + 1];
            for (k = 0; k < blocks; k++) {
                const float *xa = xp[k + 1] + 2 * i;
                const float *xf = xp[k] + 2 * i;
                float *wk = w[k] + 2 * i;
                float wr = fmaf(xa[0], gr, wk[0]) + xa[1] * gi;
                float wi = fmaf(xa[0], gi, wk[1]) - xa[1] * gr;
                wk[0] = wr;
                wk[1] = wi;
                re = fmaf(xf[0], wr, re) - xf[1] * wi;
                im = fmaf(xf[0], wi, im) + xf[1] * wr;
            }
        } else {
            int w_act = i < base
                ? (int)((w_mask[i >> 7] >> ((i >> 2) & 31)) & 1u)
                : (int)((w_mask[2] >> (i - base)) & 1u);
            if (w_act) {
                for (k = 0; k < blocks; k++) {
                    const float *xf = xp[k] + 2 * i;
                    const float *wk = w[k] + 2 * i;
                    re = fmaf(xf[0], wk[0], re) - xf[1] * wk[1];
                    im = fmaf(xf[0], wk[1], im) + xf[1] * wk[0];
                }
            }
        }
        y[0] = re;
        y[1] = im;
    }
}

void aec_k_filter_masked(float *y, const float *const *x, const float *const *w,
                         int blocks, int n, const uint32_t w_mask[3])
{
    int i, k, base = n & ~3;
    for (i = 0; i < n; i++, y += 2) {
        int w_act = i < base
            ? (int)((w_mask[i >> 7] >> ((i >> 2) & 31)) & 1u)
            : (int)((w_mask[2] >> (i - base)) & 1u);
        float re = 0.0f, im = 0.0f;
        if (w_act) {
            for (k = 0; k < blocks; k++) {
                const float *xk = x[k] + 2 * i;
                const float *wk = w[k] + 2 * i;
                re = fmaf(xk[0], wk[0], re) - xk[1] * wk[1];
                im = fmaf(xk[0], wk[1], im) + xk[1] * wk[0];
            }
        }
        y[0] = re;
        y[1] = im;
    }
}

int aec_k_is_zero(const float *x, int n)
{
    int i;
    for (i = 0; i < 2 * n; i++) {
        uint32_t u;
        memcpy(&u, &x[i], 4);
        if ((u & 0x7fffffffu) != 0u)
            return 0;
    }
    return 1;
}

int aec_k_calc_g_masked(float *g, const float *e, const float *ref_pow, const float *floor_p,
                        const float *inv_pow, const float *mu, int n, uint32_t mask[3])
{
    int j, b, groups = n >> 2, base = n & ~3;
    mask[0] = mask[1] = mask[2] = 0;
    for (j = 0; j < groups; j++) {
        unsigned act = 0;
        for (b = 0; b < 4; b++) {
            int i = 4 * j + b;
            float f2 = floor_p[i] + floor_p[i];
            if (ref_pow[i] > f2 && mu[i] != 0.0f)
                act |= 1u << b;
        }
        if (act) {
            mask[j >> 5] |= 1u << (j & 31);
            for (b = 0; b < 4; b++) {
                int i = 4 * j + b;
                if (act & (1u << b)) {
                    float sc = mu[i] * inv_pow[i];
                    g[2 * i] = e[2 * i] * sc;
                    g[2 * i + 1] = sc * e[2 * i + 1];
                } else {
                    g[2 * i] = 0.0f;
                    g[2 * i + 1] = 0.0f;
                }
            }
        }
    }
    for (b = 0; base + b < n; b++) {
        int i = base + b;
        float f2 = floor_p[i] + floor_p[i];
        if (ref_pow[i] > f2 && mu[i] != 0.0f) {
            float sc = mu[i] * inv_pow[i];
            g[2 * i] = e[2 * i] * sc;
            g[2 * i + 1] = sc * e[2 * i + 1];
            mask[2] |= 1u << b;
        }
    }
    return (mask[0] | mask[1] | mask[2]) != 0;
}

void aec_k_copy_masked(float *dst, const float *src, const uint32_t mask[3], int n)
{
    int j, b, groups = n >> 2, base = n & ~3;
    for (j = 0; j < groups; j++) {
        if ((mask[j >> 5] >> (j & 31)) & 1u)
            memcpy(dst + 8 * j, src + 8 * j, 8 * sizeof(float));
    }
    for (b = 0; base + b < n; b++) {
        if ((mask[2] >> b) & 1u) {
            dst[2 * (base + b)] = src[2 * (base + b)];
            dst[2 * (base + b) + 1] = src[2 * (base + b) + 1];
        }
    }
}

int aec_k_peak_bin_adapt(float *const *w, const float *const *xa, const float *g_bin, int off_bytes, int max_blocks)
{
    int k, best_k = 0;
    float best_mag = 0.0f;
    const float gr = g_bin[0], gi = g_bin[1];
    const int idx = off_bytes / 4;
    for (k = 0; k < max_blocks; k++) {
        const float *wk = w[k] + idx;
        const float *xk = xa[k] + idx;
        float wr = fmaf(xk[0], gr, wk[0]) + xk[1] * gi;
        float wi = fmaf(xk[0], gi, wk[1]) - xk[1] * gr;
        float mag = fabsf(wr) + fabsf(wi);
        if (mag > best_mag) {
            best_mag = mag;
            best_k = k;
        }
    }
    return best_k;
}

int aec_k_peak_bin(float *const *w, int off_bytes, int max_blocks)
{
    int k, best_k = 0;
    float best_mag = 0.0f;
    const int idx = off_bytes / 4;
    for (k = 0; k < max_blocks; k++) {
        const float *wk = w[k] + idx;
        float mag = fabsf(wk[0]) + fabsf(wk[1]);
        if (mag > best_mag) {
            best_mag = mag;
            best_k = k;
        }
    }
    return best_k;
}
#endif
