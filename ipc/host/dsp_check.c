/* Runs the CIC's own H.264 decoder (com/c64avc, its C reference) over a recording of ipc_bench:
 *   dsp_check <file.h264> [<out.nv12>]
 * Says whether the DSP's decoder takes this camera's stream; the NV12 pictures are for a comparison with ffmpeg. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "c64avc.h"

static void *mem(size_t n) { void *p = NULL; return posix_memalign(&p, 128, n) ? NULL : memset(p, 0, n); }

int main(int ac, char **av)
{
    c64avc_cfg_t c;
    c64avc_dec_t *d;
    c64avc_sps_info_t s;
    FILE *f, *o = NULL;
    uint8_t *b;
    size_t n, i, at = 0;
    unsigned nals = 0, bad = 0, pics = 0, coded = 0, y;
    int first = 0, have = 0;
    if (ac < 2 || !(f = fopen(av[1], "rb"))) return 2;
    if (ac > 2 && !(o = fopen(av[2], "wb"))) return 2;
    fseek(f, 0, SEEK_END); n = (size_t)ftell(f); rewind(f);
    b = malloc(n + 3);
    if (!b || fread(b, 1, n, f) != n) return 2;
    memcpy(b + n, "\0\0\1", 3);
    memset(&c, 0, sizeof c);
    c.l2_state = mem(262144); c.l2_state_bytes = 262144;
    c.l2_scratch = mem(C64AVC_L2SCR_MIN); c.l2_scratch_bytes = C64AVC_L2SCR_MIN;
    c.sdram = mem(16u << 20); c.sdram_bytes = 16u << 20;
    if (!(d = c64avc_init(&c))) { puts("decoder init failed"); return 2; }
    for (i = 0; i + 3 <= n + 3; i++) {
        if (memcmp(b + i, "\0\0\1", 3)) continue;
        if (have) {
            size_t e = i;
            while (e > at && !b[e - 1]) e--;
            if (e > at) {
                c64avc_frame_t p;
                int t = b[at] & 31, rc;
                memset(&p, 0, sizeof p);
                rc = c64avc_decode_nal(d, b + at, (uint32_t)(e - at), pics, &p);
                nals++; coded += (t == 1 || t == 5) && (b[at + 1] & 0x80); /* first_mb_in_slice 0 */
                if (rc) { if (!bad++) { first = rc; printf("first refusal: NAL %u type %d, error %d\n", nals, t, rc); } }
                if (p.valid) {
                    pics++;
                    for (y = 0; o && y < p.height; y++) fwrite(p.y + y * p.y_stride, 1, p.width, o);
                    for (y = 0; o && y < p.height / 2; y++) fwrite(p.uv + y * p.uv_stride, 1, p.width, o);
                }
            }
        }
        at = i + 3; have = 1; i += 2;
    }
    c64avc_get_sps(d, &s);
    printf("%s %s: profile %u, %ux%u, %u of %u pictures decoded, %u NAL units refused%s\n", pics && !bad ? "ok  " : "FAIL",
           av[1], s.profile_idc, s.disp_width, s.disp_height, pics, coded, bad, first == C64AVC_ERR_UNSUPPORTED ? " (unsupported)" : "");
    if (o) fclose(o);
    return !pics || bad;
}
