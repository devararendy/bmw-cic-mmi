/* PC harness for src/c64avc: Annex B file in, I420 frames out (cropped), one per decoded picture.
 * usage: c64avc_dec_host in.264 out.yuv */
#include <stdio.h>
#include <stdlib.h>
#include <malloc.h>
#include <string.h>
#include "c64avc_internal.h"

static unsigned checked, visible;
static void check_ref(void *user, uint32_t y, uint32_t w, const uint8_t *yt, const uint8_t *ut,
                      uint32_t nt, const uint8_t *yc, const uint8_t *uc, uint32_t nc, uint32_t stride)
{
    c64avc_dec_t *d = *(c64avc_dec_t **)user;
    unsigned slot = c64avc_row_ref(d), i;
    const c64avc_dpb_pic_t *ref;
    if (!slot) return;
    if (slot > C64AVC_MAX_DPB || slot - 1 == d->dpb.cur_slot) abort();
    ref = &d->dpb.pics[slot - 1];
    for (i = 0; i < nt + nc; i++) {
        const uint8_t *luma = i < nt ? yt + i*stride : yc + (i-nt)*stride;
        const uint8_t *uv = i < nt ? ut + (i/2)*stride : uc + ((i-nt)/2)*stride;
        if (memcmp(luma, ref->y + (y+i)*C64AVC_DPB_STRIDE_Y, w) ||
            memcmp(uv, ref->uv + ((y+i)/2)*C64AVC_DPB_STRIDE_UV, w)) {
            fprintf(stderr, "invalid reference hint on frame %u line %u\n", d->pic_serial, y+i);
            abort();
        }
        checked++;
        if (y+i < 480) visible++;
    }
}

static void *al(size_t n) { void *p = 0; size_t a = (n + 127) & ~(size_t)127; p = _aligned_malloc(a, 128); memset(p, 0, a); return p; }

static size_t next_sc(const unsigned char *b, size_t n, size_t i, size_t *pl)
{
    for (; i + 2 < n; i++)
        if (!b[i] && !b[i + 1]) {
            if (b[i + 2] == 1) { *pl = 3; return i; }
            if (i + 3 < n && !b[i + 2] && b[i + 3] == 1) { *pl = 4; return i; }
        }
    *pl = 0; return n;
}

int main(int argc, char **argv)
{
    FILE *f, *o;
    unsigned char *buf; long n; size_t i, pl, s, e, pl2;
    c64avc_cfg_t cfg; c64avc_dec_t *dec; c64avc_frame_t fr;
    unsigned frames = 0, errs = 0;
    if (argc < 3) { fprintf(stderr, "usage: %s in.264 out.yuv\n", argv[0]); return 2; }
    f = fopen(argv[1], "rb"); if (!f) return 2;
    fseek(f, 0, SEEK_END); n = ftell(f); fseek(f, 0, SEEK_SET);
    buf = malloc((size_t)n); if (fread(buf, 1, (size_t)n, f) != (size_t)n) return 2; fclose(f);
    o = fopen(argv[2], "wb"); if (!o) return 2;
    memset(&cfg, 0, sizeof cfg);
    cfg.l2_state = al(C64AVC_L2STATE_MIN); cfg.l2_state_bytes = C64AVC_L2STATE_MIN;
    cfg.l2_scratch = al(C64AVC_L2SCR_MIN); cfg.l2_scratch_bytes = C64AVC_L2SCR_MIN;
    cfg.sdram = al(C64AVC_SDRAM_MIN); cfg.sdram_bytes = C64AVC_SDRAM_MIN;
    cfg.row_cb = check_ref; cfg.row_cb_user = &dec;
    dec = c64avc_init(&cfg);
    if (!dec) { fprintf(stderr, "init failed\n"); return 1; }
    s = next_sc(buf, (size_t)n, 0, &pl);
    while (s < (size_t)n) {
        size_t st = s + pl; int rc;
        e = next_sc(buf, (size_t)n, st, &pl2);
        i = e; while (i > st && !buf[i - 1]) i--;            /* trailing zero bytes */
        rc = c64avc_decode_nal(dec, buf + st, (uint32_t)(i - st), frames, &fr);
        if (rc < 0 && errs++ < 20) fprintf(stderr, "NAL type %u at %zu: rc %d\n", buf[st] & 31u, st, rc);
        if (fr.valid) {
            unsigned y, x;
            for (y = 0; y < fr.height; y++) fwrite(fr.y + y * fr.y_stride, 1, fr.width, o);
            for (y = 0; y < fr.height / 2; y++) for (x = 0; x < fr.width / 2; x++) fputc(fr.uv[y * fr.uv_stride + 2 * x], o);
            for (y = 0; y < fr.height / 2; y++) for (x = 0; x < fr.width / 2; x++) fputc(fr.uv[y * fr.uv_stride + 2 * x + 1], o);
            frames++;
        }
        s = e; pl = pl2;
    }
    fclose(o);
    printf("%u frames, %u errors, %u matching lines (%u in viewport)\n", frames, errs, checked, visible);
    return errs ? 1 : 0;
}
