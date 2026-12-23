/*
 * c64avc_cavlc.inc: CAVLC macroblock layer (Baseline / Main without CABAC: Android Auto's stream). Our addition to
 * c64avc (cic-aa-plugin); included at the end of c64avc_cabac.c so it shares the MB helpers there (mb_reset,
 * fill_ref / fill_mv, MV prediction, intra mode neighbours, QP). Produces the same c64avc_mb_t as the CABAC parser,
 * so reconstruction, deblocking and the DPB are unchanged.
 *
 * Bit reader: the CABAC engine state in dec->cabac is reused (the two are never active in the same slice):
 * ptr / end as the CABAC engine (dec_bs_refill moves them), low = the next bits, left-justified, bits_left = how
 * many of them are valid. Bytes past end read as 0 and set overflow once consumed.
 * Neighbour total_coeff (nC, 9.2.1): kept in the MB's and the neighbours' mvd_abs bytes, which only CABAC uses:
 * mb->mvd_abs[r][0] = TotalCoeff of luma 4x4 r (raster), and in [k][1] the chroma blocks on the right column / bottom
 * row: k 3 = Cb1, 7 = Cb3, 11 = Cr1, 12 = Cb2, 13 = Cb3, 14 = Cr2, 15 = Cr3. c64avc_cavlc_store_nc() copies the
 * edges to left_mb / next_top after dec_update_mb_state(): luma in mvd_abs[i][0], chroma in mvd_abs[i][1] as
 * left {Cb1, Cb3, Cr1, Cr3}, top {Cb2, Cb3, Cr2, Cr3}.
 * Not supported (C64AVC_ERR_UNSUPPORTED): transform_size_8x8 with CAVLC (High CAVLC), which Baseline never uses.
 */

/* ---------------- bit reader ---------------- */

static void cv_fill(c64avc_cabac_t *c)
{
    while (c->bits_left <= 24) {
        uint32_t b = 0u;
        if (c->ptr < c->end) {
            b = *c->ptr;
        }
        c->ptr++;
        c->low |= b << (24 - c->bits_left);
        c->bits_left += 8;
    }
}

static uint32_t cv_peek(c64avc_cabac_t *c, int n)       /* n 1..25 */
{
    if (c->bits_left < n) {
        cv_fill(c);
    }
    return c->low >> (32 - n);
}

static void cv_skip(c64avc_cabac_t *c, int n)
{
    if (c->bits_left < n) {
        cv_fill(c);
    }
    c->low <<= n;
    c->bits_left -= n;
    if (c->ptr > c->end && (int32_t)(c->ptr - c->end) * 8 > c->bits_left) {
        c->overflow = 1;
    }
}

static uint32_t cv_u(c64avc_cabac_t *c, int n)          /* n 0..25 */
{
    uint32_t v;
    if (!n) {
        return 0u;
    }
    v = cv_peek(c, n);
    cv_skip(c, n);
    return v;
}

#ifdef _TMS320C6X
#include <c6x.h>
#define cv_clz(w) ((int)_lmbd(1, (w)))
#else
#define cv_clz(w) ((int)__builtin_clz(w))
#endif

/* Consume a unary prefix. A full reservoir has at least 25 valid bits.
 * Never call clz(0) or shift a 32-bit word by 32 on long/invalid input. */
/* Only the C fallback needs this loop on DM642. Keep it outside the
 * linker's _cv_* L2 group to leave space for the common motion path. */
static int cavlc_unary_fallback(c64avc_cabac_t *c)
{
    int z;
    if (c->bits_left < 16) cv_fill(c);
    z = cv_clz(c->low | 1u);
    if (z < 16) {
        cv_skip(c, z + 1);
        return z;
    }
    cv_skip(c, 16);
    if (c->bits_left < 16) cv_fill(c);
    z = cv_clz(c->low | 1u);
    if (z >= 16) {
        c->overflow = 1;
        return 32;
    }
    cv_skip(c, z + 1);
    return 16 + z;
}

#if (defined(_TMS320C6X) && !defined(C64AVC_C_ONLY)) || defined(C64AVC_TEST_ASM)
#define CV_LINEAR_ASM
extern int cv_ue_c64x(c64avc_cabac_t *);
#endif

/* Keep complete short Exp-Golomb codes in the existing reservoir.
 * The sentinel keeps clz defined. Only prefixes up to 12 zeros fit.
 * Never consume padded tail bits or shift a 32-bit word by 32. */
#ifdef _TMS320C6X
#pragma FUNC_ALWAYS_INLINE(cv_ue_cached)
#endif
static inline int cv_ue_cached(c64avc_cabac_t *c)
{
    uint32_t w = c->low;
    int z = cv_clz(w | 1u);
    int len = 2 * z + 1;
    if (len > 25 || len > c->bits_left || c->ptr > c->end || c->overflow)
        return -1;
    c->low = w << len;
    c->bits_left -= len;
    return (int)(w >> (32 - len)) - 1;
}

static uint32_t cv_ue(c64avc_cabac_t *c)
{
    int z, fast = cv_ue_cached(c);
    if (fast >= 0) return (uint32_t)fast;
#ifdef CV_LINEAR_ASM
    fast = cv_ue_c64x(c);
    if (fast >= 0) return (uint32_t)fast;
#endif
    z = cavlc_unary_fallback(c);
    if (z == 32) return 0u;
    if (z > 16) {
        uint32_t hi = cv_u(c, z - 16);
        return ((1u << z) - 1u) + ((hi << 16) | cv_u(c, 16));
    }
    return ((1u << z) - 1u) + cv_u(c, z);
}

static int32_t cv_se(c64avc_cabac_t *c)
{
    uint32_t k = cv_ue(c);
    return (k & 1u) ? (int32_t)((k + 1u) >> 1) : -(int32_t)(k >> 1);
}

/* Slice data starts at byte p (RBSP) + bit_off bits */
void c64avc_cavlc_init(c64avc_dec_t *dec, const c64avc_pps_t *pps, const uint8_t *p, const uint8_t *end, int bit_off)
{
    c64avc_cabac_t *c = &dec->cabac;
    c->ptr = p;
    c->end = end;
    c->low = 0u;
    c->bits_left = 0;
    c->overflow = 0;
    cv_skip(c, bit_off);
    CV_SKIP_STATE(c) = -1;
    c64avc_cabac_slice_start(dec, pps);
}

/* Bits consumed from buffer start b (for more_rbsp_data) */
uint32_t c64avc_cavlc_bitpos(const c64avc_dec_t *dec, const uint8_t *b)
{
    const c64avc_cabac_t *c = &dec->cabac;
    return (uint32_t)(c->ptr - b) * 8u - (uint32_t)c->bits_left;
}

#if defined(_TMS320C6X)
/* Separate the AA tables from CABAC constants for L2 placement. */
#pragma DATA_SECTION(cv_short, ".cavlc_const")
#pragma DATA_SECTION(cv_token, ".cavlc_const")
#pragma DATA_SECTION(cv_total, ".cavlc_const")
#pragma DATA_SECTION(cv_run, ".cavlc_const")
#pragma DATA_SECTION(cv_cbp_intra, ".cavlc_const")
#pragma DATA_SECTION(cv_cbp_inter, ".cavlc_const")
#pragma DATA_SECTION(cv_ident16, ".cavlc_const")
#pragma DATA_SECTION(cv_z2r, ".cavlc_const")
#pragma DATA_SECTION(cv_ptype, ".cavlc_const")
#pragma DATA_SECTION(cv_ipos, ".cavlc_const")
#endif

#include "c64avc_vlc.inc"

/* Index by leading zeros and the extra bits following the first one.
 * The sentinel bounds z, but is excluded from the suffix. A zero length
 * marks an invalid code. All rows use one load per symbol. */
static unsigned cv_key(c64avc_cabac_t *c, int width, int extra)
{
    uint32_t w = cv_peek(c, width) << (32 - width);
    int z = cv_clz(w | (1u << (31 - width)));
    return ((unsigned)z << extra) | ((w << (z + 1)) >> (32 - extra));
}

static int cv_small(c64avc_cabac_t *c, const uint8_t *row, int width)
{
    unsigned v = row[cv_key(c, width, 2)];
    if (!v) return -1;
    cv_skip(c, v & 15u);
    return (int)(v >> 4);
}

/* coded_block_pattern me(v), ChromaArrayType 1 (Table 9-4): codeNum -> cbp, intra (I_NxN) and inter */
static const uint8_t cv_cbp_intra[48] = {
    47,31,15, 0,23,27,29,30, 7,11,13,14,39,43,45,46,16, 3, 5,10,12,19,21,26,28,35,37,42,44, 1, 2, 4,
     8,17,18,20,24, 6, 9,22,25,32,33,34,36,40,38,41 };
static const uint8_t cv_cbp_inter[48] = {
     0,16, 1, 2, 4, 8,32, 3, 5,10,12,15,47, 7,11,13,14, 6, 9,31,35,37,42,44,33,34,36,40,39,43,45,46,
    17,18,20,24,19,21,26,28,23,27,29,30,22,25,38,41 };

/*
 * residual_block_cavlc (7.3.5.3.2, 9.2): nC (-1 for chroma DC), maxNumCoeff, startIdx (1 for AC blocks), the
 * coefficients at raster positions scan[startIdx + k] of dst (cleared first when coded). Returns TotalCoeff or < 0.
 */
static int cv_block_c(c64avc_cabac_t *c, int nc, int max, int start, const uint8_t *scan, int16_t *dst, int nzero)
{
    int tc, t1, i, k, zeros_left, suffix, coeff;
    int level[16], run[16];
    if (nc >= 8) {
        int fixed = (int)cv_u(c, 6);
        if (fixed == 2 || fixed == 7) return C64AVC_ERR_BITSTREAM;
        k = fixed == 3 ? 0 : fixed + 4;
    } else {
        int cls = nc < 0 ? 3 : nc < 2 ? 0 : nc < 4 ? 1 : 2;
        unsigned v = cv_token[cls][cv_key(c, 16, 3)];
        if (!v) return C64AVC_ERR_BITSTREAM;
        cv_skip(c, v & 31u);
        k = (int)(v >> 5);
    }
    tc = k >> 2;
    t1 = k & 3;
    if (!tc) {
        return 0;
    }
    if (tc > max) {
        return C64AVC_ERR_BITSTREAM;
    }
    /* levels, highest frequency first */
    for (i = 0; i < t1; i++) {
        level[i] = cv_u(c, 1) ? -1 : 1;
    }
    suffix = (tc > 10 && t1 < 3) ? 1 : 0;
    for (; i < tc; i++) {
        const int prefix = cavlc_unary_fallback(c);
        int code, size;
        if (prefix > 31) {
            return C64AVC_ERR_BITSTREAM;
        }
        code = ((prefix < 15) ? prefix : 15) << suffix;
        size = (prefix == 14 && suffix == 0) ? 4 : (prefix >= 15) ? prefix - 3 : suffix;
        if (size > 0) {
            if (size > 25) {
                return C64AVC_ERR_BITSTREAM;
            }
            code += (int)cv_u(c, size);
        }
        if (prefix >= 15 && suffix == 0) {
            code += 15;
        }
        if (prefix >= 16) {
            code += (1 << (prefix - 3)) - 4096;
        }
        if (i == t1 && t1 < 3) {
            code += 2;
        }
        level[i] = (code & 1) ? (-code - 1) >> 1 : (code + 2) >> 1;
        if (suffix == 0) {
            suffix = 1;
        }
        if ((level[i] < 0 ? -level[i] : level[i]) > (3 << (suffix - 1)) && suffix < 6) {
            suffix++;
        }
    }
    /* total_zeros, run_before */
    if (tc < max) {
        int tz = cv_small(c, cv_total[(nc < 0 ? 15 : 0) + tc - 1], 9);
        if (tz < 0 || tz + tc > max) {
            return C64AVC_ERR_BITSTREAM;
        }
        zeros_left = tz;
    } else {
        zeros_left = 0;
    }
    for (i = 0; i < tc - 1; i++) {
        if (zeros_left > 0) {
            const int row = (zeros_left > 6) ? 6 : zeros_left - 1;
            const int r = cv_small(c, cv_run[row], 11);
            if (r < 0 || r > zeros_left) {
                return C64AVC_ERR_BITSTREAM;
            }
            run[i] = r;
            zeros_left -= r;
        } else {
            run[i] = 0;
        }
    }
    run[tc - 1] = zeros_left;
    for (k = 0; k < nzero; k++) {
        dst[k] = 0;
    }
    coeff = -1;
    for (i = tc - 1; i >= 0; i--) {
        coeff += run[i] + 1;
        dst[scan[start + coeff]] = (int16_t)level[i];
    }
    return c->overflow ? C64AVC_ERR_BITSTREAM : tc;
}

#ifdef CV_LINEAR_ASM
/* The linear assembler commits the reader only on success. On fallback
 * cv_block_c starts at exactly the same bit and rewrites any coded dst. */
extern int cv_block_c64x(c64avc_cabac_t *, int, int, const uint8_t *, int16_t *,
                         int *, const uint16_t *, const uint8_t *, const uint8_t *);

static int cv_block(c64avc_cabac_t *c, int nc, int max, int start,
                    const uint8_t *scan, int16_t *dst, int nzero)
{
    int levels[16];
    int n = cv_block_c64x(c, nc, max, scan + start, dst, levels,
                          cv_token[0], cv_total[0], cv_run[0]);
    if (n >= 0) return n;
    return cv_block_c(c, nc, max, start, scan, dst, nzero);
}
#else
#define cv_block cv_block_c
#endif

static const uint8_t cv_ident16[16] = { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15 };
/* luma 4x4 blocks in z-scan (blkIdx) order -> raster */
static const uint8_t cv_z2r[16] = { 0, 1, 4, 5, 2, 3, 6, 7, 8, 9, 12, 13, 10, 11, 14, 15 };

static const uint8_t cv_ptype[5] = { MB_P_16x16, MB_P_16x8, MB_P_8x16, MB_P_8x8, MB_P_8x8ref0 };
/* I_NxN: grid cell of each 4x4 in decoding order (as c64avc_parse_mb_rest) */
static const uint8_t cv_ipos[16] = { 7, 8, 13, 14, 9, 10, 15, 16, 19, 20, 25, 26, 21, 22, 27, 28 };

/* CAVLC partition fills and P_Skip prediction. */
static void cv_fill_ref(c64avc_mb_t *mb, int r0, int w4, int h4, int ref, int slot)
{
    int x, y;
    for (y = 0; y < h4; y++) {
        for (x = 0; x < w4; x++) {
            mb->ref_l0[r0 + 4 * y + x] = (int8_t)ref;
            mb->dpb_slot[r0 + 4 * y + x] = (int8_t)slot;
        }
    }
}

static void cv_fill_mv(c64avc_mb_t *mb, int r0, int w4, int h4, int mvx, int mvy)
{
    int x, y;
    for (y = 0; y < h4; y++) {
        for (x = 0; x < w4; x++) {
            mb->mv_l0[r0 + 4 * y + x][0] = (int16_t)mvx;
            mb->mv_l0[r0 + 4 * y + x][1] = (int16_t)mvy;
        }
    }
}

/* mb_reset already cleared all 16 vectors and TotalCoeff bytes. Only
 * full partitions can use this path: no earlier subpartition to keep. */
static void cv_set16(c64avc_mb_t *mb, int ref, int slot, uint32_t mv)
{
    FILL_BYTES(mb->ref_l0, 16, (uint32_t)(uint8_t)ref * 0x01010101u);
    FILL_BYTES(mb->dpb_slot, 16, (uint32_t)(uint8_t)slot * 0x01010101u);
    if (mv) {
#ifdef _TMS320C6X
        FILL_BYTES(mb->mv_l0, 64, mv);
#else
        cv_fill_mv(mb, 0, 4, 4, (int16_t)mv, (int16_t)(mv >> 16));
#endif
    }
}

/* A full partition uses only A, B and C (or D). The unavailable
 * neighbour sentinel differs from an available intra neighbour. */
static uint32_t cv_mvp16(const c64avc_dec_t *dec, uint32_t mb_x, uint32_t mb_y,
                         const c64avc_mb_nb_t *na, const c64avc_mb_nb_t *nb, int ref, int skip)
{
    const uint16_t sid = dec->cur_slice_id;
    const c64avc_mb_nb_t *nc;
    int ra, rb, rc;
    uint32_t ma, mb, mc;
    if (skip && (!na || !nb)) {
        return 0u;
    }
    ra = na ? na->ref_l0[0] : MVP_NA;
    rb = nb ? nb->ref_l0[0] : MVP_NA;
    ma = (ra >= 0) ? LD_MV(na->mv_l0[0]) : 0u;
    mb = (rb >= 0) ? LD_MV(nb->mv_l0[0]) : 0u;
    if (skip && ((ra == 0 && ma == 0u) || (rb == 0 && mb == 0u))) {
        return 0u;
    }
    rc = MVP_NA;
    mc = 0u;
    if (mb_y && mb_x + 1u < (uint32_t)dec->cur_mb_w && dec->top_mb[mb_x + 1u].slice_id == sid) {
        nc = &dec->top_mb[mb_x + 1u];
        rc = nc->ref_l0[0];
        mc = (rc >= 0) ? LD_MV(nc->mv_l0[0]) : 0u;
    } else if (mb_y && mb_x > 0u && dec->top_mb[mb_x - 1u].slice_id == sid) {
        nc = &dec->top_mb[mb_x - 1u];
        rc = nc->ref_l0[3];
        mc = (rc >= 0) ? LD_MV(nc->mv_l0[3]) : 0u;
    }
    return mvp_predict(ra, rb, rc, ma, mb, mc, ref);
}

#define CV_NB_TC(n, i, j) ((n)->mvd_abs[(i)][(j)])

/* nC of luma 4x4 r (raster) */
static int cv_nc_luma(const uint8_t *tc, const c64avc_mb_nb_t *na, const c64avc_mb_nb_t *nb, int r)
{
    const int x = r & 3, y = r >> 2;
    int a = -1, b = -1;
    if (x) {
        a = tc[r - 1];
    } else if (na) {
        a = CV_NB_TC(na, y, 0);
    }
    if (y) {
        b = tc[r - 4];
    } else if (nb) {
        b = CV_NB_TC(nb, x, 0);
    }
    if (a >= 0 && b >= 0) {
        return (a + b + 1) >> 1;
    }
    return (a >= 0) ? a : ((b >= 0) ? b : 0);
}

/* nC of chroma AC block b (2x2 raster) of plane p (0 Cb, 1 Cr) */
static int cv_nc_chroma(const uint8_t *tc, const c64avc_mb_nb_t *na, const c64avc_mb_nb_t *nb, int p, int b)
{
    const int x = b & 1, y = b >> 1;
    int a = -1, bb = -1;
    if (x) {
        a = tc[b - 1];
    } else if (na) {
        a = CV_NB_TC(na, 2 * p + y, 1);
    }
    if (y) {
        bb = tc[b - 2];
    } else if (nb) {
        bb = CV_NB_TC(nb, 2 * p + x, 1);
    }
    if (a >= 0 && bb >= 0) {
        return (a + bb + 1) >> 1;
    }
    return (a >= 0) ? a : ((bb >= 0) ? bb : 0);
}

/* Luma and chroma AC only. The six-bit prefix includes nC >= 8's
 * fixed empty token. Short reservoirs are valid only when the complete
 * code fits: every possible suffix gives the same table entry then. */
#ifdef _TMS320C6X
#pragma FUNC_ALWAYS_INLINE(cv_short_block)
#endif
static inline int cv_short_block(c64avc_cabac_t *c, int nc, int start, int16_t *dst)
{
    unsigned cls = (nc >= 2) + (nc >= 4) + (nc >= 8);
    unsigned v = cv_short[cls][c->low >> 26];
    int len = (int)(v & 7u);
    if (!len || c->bits_left < len || c->ptr > c->end || c->overflow)
        return -1;
    c->low <<= len;
    c->bits_left -= len;
    if (!(v & 8u)) return 0;
    ZERO_COEFFS(dst, 16);
    dst[c64avc_zigzag_4x4[start + (v >> 5)]] = (v & 16u) ? -1 : 1;
    return 1;
}

/* residual() for one MB, then the cbf / nz flags and the TotalCoeff store */
static int cv_residual(c64avc_dec_t *dec, c64avc_mb_t *mb, const c64avc_mb_nb_t *na, const c64avc_mb_nb_t *nb)
{
    c64avc_cabac_t *c = &dec->cabac;
    const int is_i16 = (mb->mb_type == MB_I_16x16);
    uint8_t tc[16], tcc[2][4];
    uint32_t cbf_y = 0u, cbf_dc = 0u, cbf_c[2] = { 0u, 0u };
    int i, n, p;
    for (i = 0; i < 16; i++) {
        tc[i] = 0;
    }
    for (i = 0; i < 4; i++) {
        tcc[0][i] = tcc[1][i] = 0;
    }
    if (is_i16) {
        n = cv_block(c, cv_nc_luma(tc, na, nb, 0), 16, 0, c64avc_zigzag_4x4, mb->dc_y, 16);
        if (n < 0) {
            return n;
        }
        if (n) {
            cbf_dc |= 1u;
        }
    }
    for (i = 0; i < 16; i++) {
        int r, nc;
        if (!(mb->cbp_luma & (1u << (i >> 2)))) {
            i |= 3; /* skip this entire uncoded 8x8 group */
            continue;
        }
        r = cv_z2r[i];
        nc = cv_nc_luma(tc, na, nb, r);
        n = cv_short_block(c, nc, is_i16, mb->coeff_y[r]);
        if (n < 0)
            n = cv_block(c, nc, 16 - is_i16, is_i16, c64avc_zigzag_4x4, mb->coeff_y[r], 16);
        if (n < 0) {
            return n;
        }
        tc[r] = (uint8_t)n;
        if (n) {
            cbf_y |= 1u << r;
        }
    }
    if (mb->cbp_chroma) {
        for (p = 0; p < 2; p++) {
            n = cv_block(c, -1, 4, 0, cv_ident16, p ? mb->dc_cr : mb->dc_cb, 4);
            if (n < 0) {
                return n;
            }
            if (n) {
                cbf_dc |= 2u << p;
            }
        }
    }
    if (mb->cbp_chroma == 2) {
        for (p = 0; p < 2; p++) {
            for (i = 0; i < 4; i++) {
                int nc = cv_nc_chroma(tcc[p], na, nb, p, i);
                int16_t *dst = p ? mb->coeff_cr[i] : mb->coeff_cb[i];
                n = cv_short_block(c, nc, 1, dst);
                if (n < 0)
                    n = cv_block(c, nc, 15, 1, c64avc_zigzag_4x4, dst, 16);
                if (n < 0) {
                    return n;
                }
                tcc[p][i] = (uint8_t)n;
                if (n) {
                    cbf_c[p] |= 1u << i;
                }
            }
        }
    }
    mb->cbf_y = (uint16_t)cbf_y;
    mb->nz_y = (uint16_t)((cbf_dc & 1u) ? 0xffffu : cbf_y);
    mb->cbf_cb = (uint8_t)cbf_c[0];
    mb->cbf_cr = (uint8_t)cbf_c[1];
    mb->cbf_dc = (uint8_t)cbf_dc;
    for (i = 0; i < 16; i++) {
        mb->mvd_abs[i][0] = tc[i];
        mb->mvd_abs[i][1] = 0;
    }
    mb->mvd_abs[3][1] = tcc[0][1];
    mb->mvd_abs[7][1] = tcc[0][3];
    mb->mvd_abs[11][1] = tcc[1][1];
    mb->mvd_abs[12][1] = tcc[0][2];
    mb->mvd_abs[13][1] = tcc[0][3];
    mb->mvd_abs[14][1] = tcc[1][2];
    mb->mvd_abs[15][1] = tcc[1][3];
    return c->overflow ? C64AVC_ERR_BITSTREAM : 0;
}

static void cv_zero_tc(c64avc_mb_t *mb, uint8_t v)
{
    int i;
    for (i = 0; i < 16; i++) {
        mb->mvd_abs[i][0] = v;
        mb->mvd_abs[i][1] = v;
    }
}

/* I_PCM in CAVLC: pcm_alignment_zero_bits, 384 samples */
static int cv_pcm(c64avc_dec_t *dec, c64avc_mb_t *mb, const c64avc_pps_t *pps, uint32_t mb_x)
{
    c64avc_cabac_t *c = &dec->cabac;
    c64avc_l2scr_t *scr = dec->scr;
    uint32_t x, y;
    int i;
    cv_skip(c, c->bits_left & 7);
    for (y = 0; y < 16; y++) {
        uint8_t *d = &scr->row_y[y][mb_x * 16u];
        for (x = 0; x < 16; x++) {
            d[x] = (uint8_t)cv_u(c, 8);
        }
    }
    for (i = 0; i < 2; i++) {
        for (y = 0; y < 8; y++) {
            uint8_t *d = &scr->row_uv[y][mb_x * 16u];
            for (x = 0; x < 8; x++) {
                d[2 * x + i] = (uint8_t)cv_u(c, 8);
            }
        }
    }
    mb->mb_type = MB_I_PCM;
    mb->flags = MBF_INTRA | MBF_I_PCM;
    mb->cbp_luma = 15;
    mb->cbp_chroma = 2;
    mb->cbf_y = 0xffffu;
    mb->cbf_cb = 0xf;
    mb->cbf_cr = 0xf;
    mb->cbf_dc = 7;
    mb->nz_y = 0xffffu;
    for (i = 0; i < 16; i++) {
        mb->intra4x4_mode[i] = 2;
    }
    set_mb_qp(mb, pps, 0);
    cv_zero_tc(mb, 16);                     /* nC: an I_PCM neighbour counts 16 (9.2.1) */
    return c->overflow ? C64AVC_ERR_BITSTREAM : C64AVC_OK;
}

/* P_Skip (inferred by mb_skip_run) */
static int cv_pskip(c64avc_dec_t *dec, c64avc_mb_t *mb, const c64avc_mb_nb_t *na, const c64avc_mb_nb_t *nb,
                    uint32_t mb_x)
{
    uint32_t mv;
    mb->mb_type = MB_P_SKIP;
    mb->flags = MBF_SKIP;
    mv = cv_mvp16(dec, mb_x, mb->mb_y, na, nb, 0, 1);
    cv_set16(mb, 0, dec->dpb.ref_list_l0[0], mv);
    MB_QP_FROM_CUR(mb, dec);
    return C64AVC_OK;
}

/* macroblock_layer() in CAVLC */
static int cv_mb_layer(c64avc_dec_t *dec, c64avc_mb_t *mb, const c64avc_mb_nb_t *na, const c64avc_mb_nb_t *nb,
                       uint32_t mb_x, uint32_t mb_y)
{
    c64avc_cabac_t *c = &dec->cabac;
    const c64avc_pps_t *pps = &dec->pps[dec->active_pps];
    uint32_t t = cv_ue(c);
    int itype = -1, e, i;

    if (pps->transform_8x8_mode) {
        return C64AVC_ERR_UNSUPPORTED;
    }
    if (dec->cur_slice_i) {
        if (t > 25u) {
            return C64AVC_ERR_BITSTREAM;
        }
        itype = (int)t;
    } else if (t < 5u) {
        mb->mb_type = cv_ptype[t];
    } else {
        if (t > 30u) {
            return C64AVC_ERR_BITSTREAM;
        }
        itype = (int)t - 5;
    }
    if (itype == 25) {
        return cv_pcm(dec, mb, pps, mb_x);
    }
    if (itype == 0) {
        const uint8_t *const ipos = cv_ipos;
        int8_t mg[36];
        const uint32_t wl = intra_mode_nb4(na, dec->cur_cip), wt = intra_mode_nb4(nb, dec->cur_cip);
        int k;
        mb->mb_type = MB_I_4x4;
        mb->flags = MBF_INTRA | MBF_INTRA_NXN;
        PUT4(&mg[1], wt);
        for (i = 0; i < 4; i++) {
            mg[6 * i + 6] = (int8_t)(wl >> (8 * i));
        }
        for (k = 0; k < 16; k++) {
            const int gi = ipos[k];
            const int a = mg[gi - 1], b = mg[gi - 6];
            int m = ((a | b) < 0) ? 2 : ((a < b) ? a : b);
            if (!cv_u(c, 1)) {
                const int rem = (int)cv_u(c, 3);
                m = (rem < m) ? rem : rem + 1;
            }
            mg[gi] = mg[gi + 1] = mg[gi + 6] = mg[gi + 7] = (int8_t)m;
        }
        for (i = 0; i < 4; i++) {
            PUT4(&mb->intra4x4_mode[4 * i], LD4(&mg[7 + 6 * i]));
        }
    } else if (itype > 0) {
        mb->mb_type = MB_I_16x16;
        mb->flags = MBF_INTRA;
        mb->i16_pred_mode = (uint8_t)((itype - 1) & 3);
        mb->cbp_chroma = (uint8_t)((itype - (itype > 12 ? 13 : 1)) >> 2);
        mb->cbp_luma = (uint8_t)((itype >= 13) ? 15 : 0);
    } else {
        const int num_ref = dec->sh.num_ref_idx_l0_active;
        const int ref0 = (mb->mb_type == MB_P_8x8ref0);
        const uint8_t (*pt)[3];
        int ref[4] = { 0, 0, 0, 0 };
        int nref, p, q;
        mvp_grid_t g;
        if (mb->mb_type == MB_P_8x8 || ref0) {
            for (p = 0; p < 4; p++) {
                const uint32_t s = cv_ue(c);
                if (s > 3u) {
                    return C64AVC_ERR_BITSTREAM;
                }
                mb->sub_mb_type[p] = (uint8_t)s;
            }
            mb->mb_type = MB_P_8x8;         /* recon: P_8x8ref0 is P_8x8 with every ref_idx 0 */
            nref = 4;
            pt = mb_part_tab[3];
        } else {
            nref = (mb->mb_type == MB_P_16x16) ? 1 : 2;
            pt = mb_part_tab[mb->mb_type - MB_P_16x16];
        }
        if (num_ref > 1 && !ref0) {
            for (p = 0; p < nref; p++) {
                ref[p] = (num_ref == 2) ? (int)!cv_u(c, 1) : (int)cv_ue(c);   /* te(v) */
                e = check_ref(dec, ref[p]);
                if (e) {
                    return e;
                }
            }
        }
        if (nref == 1) {
            /* P_16x16: no later partition can read the grid. A pair of
             * signed Exp-Golomb zeros is 11, common during uniform pans. */
            uint32_t mv = cv_mvp16(dec, mb_x, mb_y, na, nb, ref[0], 0);
            int16_t mx = (int16_t)mv, my = (int16_t)(mv >> 16);
            if (c->bits_left >= 2 && c->ptr <= c->end && !c->overflow && (c->low >> 30) == 3u) {
                c->low <<= 2;
                c->bits_left -= 2;
            } else {
                mx = (int16_t)(mx + cv_se(c));
                my = (int16_t)(my + cv_se(c));
            }
            cv_set16(mb, ref[0], dec->dpb.ref_list_l0[ref[0]],
                     (uint32_t)(uint16_t)mx | ((uint32_t)(uint16_t)my << 16));
        } else {
            mvp_grid_init(dec, mb_x, mb_y, na, nb, &g);
            for (p = 0; p < nref; p++) {
                const uint8_t (*st)[3] = (nref == 4) ? sub_part_tab[mb->sub_mb_type[p]] : &pt[p];
                const int n = (nref == 4) ? sub_part_n[mb->sub_mb_type[p]] : 1;
                const int r0 = (nref == 4) ? pt[p][0] : 0;
                for (q = 0; q < n; q++) {
                    const int rr = r0 + st[q][0], w4 = st[q][1], h4 = st[q][2];
                    const int mvdx = cv_se(c), mvdy = cv_se(c);
                    uint32_t pmv;
                    int16_t mvx, mvy;
                    cv_fill_ref(mb, rr, w4, h4, ref[p], dec->dpb.ref_list_l0[ref[p]]);
                    pmv = mvp_partition(&g, mb->mb_type, rr, w4, ref[p]);
                    mvx = (int16_t)((int16_t)pmv + mvdx);
                    mvy = (int16_t)((int16_t)(pmv >> 16) + mvdy);
                    mvp_fill(&g, rr, w4, h4, ref[p], (uint32_t)(uint16_t)mvx | ((uint32_t)(uint16_t)mvy << 16));
                    cv_fill_mv(mb, rr, w4, h4, mvx, mvy);
                }
            }
        }
    }
    if (itype >= 0) {
        const uint32_t m = cv_ue(c);
        if (m > 3u) {
            return C64AVC_ERR_BITSTREAM;
        }
        mb->chroma_pred_mode = (uint8_t)m;
        if (m) {
            mb->flags |= MBF_CHROMA_NZ;
        }
    }
    if (mb->mb_type != MB_I_16x16) {
        const uint32_t k = cv_ue(c);
        uint32_t cbp;
        if (k > 47u) {
            return C64AVC_ERR_BITSTREAM;
        }
        cbp = (itype >= 0) ? cv_cbp_intra[k] : cv_cbp_inter[k];
        mb->cbp_luma = (uint8_t)(cbp & 15u);
        mb->cbp_chroma = (uint8_t)(cbp >> 4);
    }
    if (mb->cbp_luma || mb->cbp_chroma || mb->mb_type == MB_I_16x16) {
        const int32_t delta = cv_se(c);
        int qp;
        if (delta < -26 || delta > 25) {
            return C64AVC_ERR_BITSTREAM;
        }
        qp = dec->cur_qp_y + delta;
        if (qp < 0) {
            qp += 52;
        } else if (qp > 51) {
            qp -= 52;
        }
        if (delta) {
            set_cur_qp(dec, pps, qp);
        }
        MB_QP_FROM_CUR(mb, dec);
        return cv_residual(dec, mb, na, nb);
    }
    MB_QP_FROM_CUR(mb, dec);
    return c->overflow ? C64AVC_ERR_BITSTREAM : C64AVC_OK;
}

/*
 * One macroblock of a CAVLC slice: mb_skip_run (P slices) and macroblock_layer(). State in CV_SKIP_STATE:
 * -1: an mb_skip_run comes next, > 0: P_Skip MBs left in the run, 0: a coded MB comes next (the run ended).
 * *run_end is set when this MB ended a skip run with no coded MB after it in the same call (the caller then checks
 * more_rbsp_data, as 7.3.4 does after a run).
 */
int c64avc_cavlc_mb(c64avc_dec_t *dec, c64avc_mb_t *mb, uint32_t mb_x, uint32_t mb_y, int *run_end)
{
    c64avc_cabac_t *c = &dec->cabac;
    const uint32_t sid = dec->cur_slice_id;
    const c64avc_mb_nb_t *na = 0, *nb = 0;
    int32_t st = CV_SKIP_STATE(c);
    int e;

    *run_end = 0;
    if (mb_x > 0 && dec->left_mb.slice_id == sid) {
        na = &dec->left_mb;
    }
    if (mb_y > 0 && dec->top_mb[mb_x].slice_id == sid) {
        nb = &dec->top_mb[mb_x];
    }
    mb->mb_x = (uint16_t)mb_x;
    mb->mb_y = (uint16_t)mb_y;
    mb->mb_idx = (uint16_t)(mb_y * dec->cur_mb_w + mb_x);
    mb_reset(mb);

    if (!dec->cur_slice_i) {
        if (dec->dpb.ref_list_l0_len == 0) {
            return C64AVC_ERR_NO_REF;
        }
        if (st < 0) {
            uint32_t run = cv_ue(c);
            if (run > 0xffffu) {
                return C64AVC_ERR_BITSTREAM;
            }
            st = (int32_t)run;
        }
        if (st > 0) {
            st--;
            CV_SKIP_STATE(c) = st;
            if (st == 0) {
                *run_end = 1;
            }
            e = cv_pskip(dec, mb, na, nb, mb_x);
            return c->overflow ? C64AVC_ERR_BITSTREAM : e;
        }
    }
    CV_SKIP_STATE(c) = -1;
    return cv_mb_layer(dec, mb, na, nb, mb_x, mb_y);
}

/* After dec_update_mb_state(): the MB's edge TotalCoeffs into left_mb / next_top (see the top of this file) */
void c64avc_cavlc_store_nc(c64avc_dec_t *dec, const c64avc_mb_t *mb, uint32_t mb_x)
{
    c64avc_mb_nb_t *left = &dec->left_mb;
    c64avc_mb_nb_t *ntop = &dec->scr->next_top[mb_x];
    int i;
    for (i = 0; i < 4; i++) {
        left->mvd_abs[i][0] = mb->mvd_abs[4 * i + 3][0];
        ntop->mvd_abs[i][0] = mb->mvd_abs[12 + i][0];
    }
    left->mvd_abs[0][1] = mb->mvd_abs[3][1];
    left->mvd_abs[1][1] = mb->mvd_abs[7][1];
    left->mvd_abs[2][1] = mb->mvd_abs[11][1];
    left->mvd_abs[3][1] = mb->mvd_abs[15][1];
    ntop->mvd_abs[0][1] = mb->mvd_abs[12][1];
    ntop->mvd_abs[1][1] = mb->mvd_abs[13][1];
    ntop->mvd_abs[2][1] = mb->mvd_abs[14][1];
    ntop->mvd_abs[3][1] = mb->mvd_abs[15][1];
}
