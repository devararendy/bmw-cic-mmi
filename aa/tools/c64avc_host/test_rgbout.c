/* gcc -O2 -DRGBOUT_EARLY=1 -Isrc/c64avc/shim -Isrc/c64avc/shim/c64x tools/c64avc_host/test_rgbout.c src/c64avc/shim/pcim.c src/c64avc/shim/c64x/yuvpack.c -o test_rgbout */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include "rgbout.c"

static uint32_t now, host[64];
static uint32_t clock_now(void) { return now; }
static int quiet(int level, const char *fmt, ...) { return 0; }
static void wb(void *a, uint32_t n, int wait) {}
int (*shim_host_printf)(int, const char *, ...) = quiet;
void (*shim_host_cache_wb)(void *, uint32_t, int) = wb;
uint32_t (*shim_host_htime)(void) = clock_now;
void clkpub_session(uint32_t session, uint32_t mbox) {}

static uint8_t vram[3][RGBOUT_STAGE_FRAME], expected[RGBOUT_STAGE_FRAME];
static uint8_t y[720*1280], uv[360*1280], io[256], scratch[30000];
static yuvpack_stream_t stream;

/* Count actual VRAM descriptors independently of the DSP statistics. */
static unsigned payload, segments, observed;
static void check_job(void)
{
    uint32_t i, n;
    const pcim_seg_t *list;
    if (observed == pcim_host_jobs())
        return;
    observed = pcim_host_jobs();
    list = pcim_host_job_segs(&n);
    assert(n <= MAX_SEGS);
    for (i = 0; i < n; ++i) {
        if (list[i].bus < 0x200000)
            continue;
        assert(list[i].n <= RGBOUT_CHUNK_BYTES);
        payload += list[i].n;
        ++segments;
    }
}

static void picture_test(unsigned serial, int fail)
{
    avcd_out_t o = {0};
    avcd_early_t e = {0};
    rgbout_rows_t a = {0};
    unsigned busy = rgbout_stats.busy;
    unsigned r, before = R.done_seq + R.job, used = rgbout_stats.e_used;
    payload = segments = 0;
    o.frame_decoded = o.output_present = 1;
    o.src_y = e.src_y = y;
    o.src_uv = e.src_uv = uv;
    o.src_y_strd = o.src_uv_strd = e.y_strd = e.uv_strd = 1280;
    a.stride = 1280;
    o.y_wd = e.wd = a.width = serial >= 125 && serial <= 134 ? 800 : 1280;
    o.y_ht = e.ht = 720;
    a.serial = serial;
    o.disp_buf_id = serial % 3;
    a.io = io; a.io_bytes = sizeof(io);
    a.scr_main = scratch; a.main_bytes = 11760;
    a.scr_ref = scratch + 12000; a.ref_bytes = 5632;
    rgbout_early_begin(1, &stream);
    rgbout_row_begin(1, &stream);
    for (r = 0; r < 720; r += 16) {
        a.y_start = r; a.n_cur = 16;
        a.y_cur = y + r*1280; a.uv_cur = uv + r*640;
        if (serial >= 137)
            a.row_ref = serial == 138 ? 1 + serial % 3 :
                        serial == 137 && r == 192 ? 0 : 1 + (serial-1) % 3;
        rgbout_rows(&a);
        e.mb_rows = r/16 + 1;
        now += 3*HT_PER_MS;
        if (RW.live && !(r % 64))
            rgbout_early_rows(&e, io, sizeof(io), scratch, sizeof(scratch));
        if (E.started)
            assert((uint32_t)(now - E.t_ack) >= RGBOUT_EARLY_ACK_MS * HT_PER_MS);
        check_job();
        if (serial == 9 && E.job) {
            pcim_host_job_step(2);
            rgbout_row_end(&o, serial, 0);
            rgbout_early_end(&o, 0);
            assert(!E.job && !E.started && !RW.live && R.done_seq == before);
            return;
        }
        if (fail && E.job) {
            pcim_host_fail(2, PCIM_E_ABORT);
            fail = 0;
        }
        pcim_host_job_step(8);
        assert(host[MB_DSP/4 + D_DONE] <= before);
        host[H_ACK] = host[MB_DSP/4 + D_DONE];
    }
    rgbout_row_end(&o, serial, 1);
    rgbout_early_end(&o, 1);
    rgbout_row_fetch(serial);
    assert(rgbout_picture(&o, io, sizeof(io), scratch, sizeof(scratch), &stream));
    check_job();
    if (serial == 126) {
        /* At two descriptors/ms the long SD transfer exceeds 120 ms.
         * No flip on timeout. The next frame must repair this target. */
        assert(rgbout_stats.busy == busy + 1 && R.done_seq == before);
        assert(!E.job && !R.job && host[MB_DSP/4 + D_DONE] == before);
        pcim_host_sleep_rate(16);
        return;
    }
    if (serial == 7) {
        assert(R.job);
        return; /* next picture starts before the previous transfer ends */
    }
    if (serial == 123) {
        assert(R.job);
        pcim_host_fail(3, PCIM_E_ABORT);
        pcim_host_job_step(2000);
        assert(job_collect() == PCIM_E_ABORT && R.done_seq == before);
        return;
    }
    pcim_host_job_step(2000);
    if (R.job) assert(job_collect() == PCIM_OK);
    host[H_ACK] = R.done_seq;
    conv_t cv;
    assert(!conv_setup(&cv, host[H_FMT], &stream));
    yuvpack_rows(y, uv, 1280, 1280, a.width, 480, expected, 2560, cv.x, cv.layout);
    for (r = 0; r < 480; ++r)
        if (memcmp(expected + r*2560, vram[R.last_buf] + r*2560, a.width*2)) {
            fprintf(stderr, "mismatch frame %u row %u buf %u bytes %u seq %u\n",
                    serial, r, R.last_buf, payload, R.done_seq);
            abort();
        }
    if (serial >= 12 && R.done_seq != before)
        assert(payload == R.job_bytes);
    if (serial <= 23)
        printf("frame %u seq %u early %u payload %u segments %u\n",
               serial, R.done_seq, rgbout_stats.e_used-used, payload, segments);
}

/* Verify that every byte in each pending span reaches the correct row.
 * Exercise pitched VRAM, rejected splits and the shared early/final budget. */
static void mixed_test(void)
{
    static pcim_seg_t list[480];
    unsigned iter, i, seed = 17;
    for (iter = 0; iter < 2003; ++iter) {
        uint32_t n=0, bytes=0, cropped=0, row=0, total=0;
        unsigned height = iter < 3 ? 40 : 480;
        unsigned stride = iter >= 3 && (iter & 1) ? 2688 : 2560;
        for (i=0; i<height/2; ++i) {
            unsigned lo, hi;
            seed = 1664525u * seed + 1013904223u;
            lo = (seed >> 16) % 20;
            hi = lo + 1 + (seed >> 8) % (20 - lo);
            R.span[0][i] = (seed & 3) ? (hi << 8) | lo : 0;
            if (iter == 0) R.span[0][i] = i == 10 ? 0 : 0x0503;
            if (iter == 1) R.span[0][i] = i == 10 ? 0x0a00 : 0;
            if (iter == 2) R.span[0][i] = 0;
        }
        if (iter >= 3) cropped = (iter % 25) * 2;
        plan_run(list,&n,&bytes,&cropped,0,0,height,2560,stride,0x200000,expected,
                 stride==2560 ? 24 : 1);
        assert(n<=height && cropped<=48);
        if (!iter) {
            assert(bytes==38*256 + 2*2560 && n==39);
            printf("mixed 40 rows: %u bytes, %u segments (full 102400 bytes)\n",bytes,n);
        }
        if (iter==1 || iter==2) assert(bytes==102400 && n==2);
        for (i=0; i<n; ++i) {
            unsigned offset = list[i].bus - 0x200000;
            unsigned x = offset % stride, len = list[i].n;
            unsigned span = R.span[0][row/2];
            assert(row<height && offset/stride==row && len && len<=RGBOUT_CHUNK_BYTES);
            assert(list[i].dsp==expected+row*2560+x);
            if (len<2560) {
                assert(span && x==(span & 255)*128 && x+len==(span>>8)*128);
                ++row;
            } else {
                assert(!x && !(len%2560) && (stride==2560 || len==2560));
                row+=len/2560;
            }
            total+=len;
        }
        assert(row==height && total==bytes);
    }
    memset(R.span,0,sizeof R.span);
}

int main(void)
{
    unsigned i, rows;
    static uint32_t left[1280], right[1280];
    /* Adjacent 64 px chunks in pair 0, last chunk of the second row. */
    right[0] = right[32] = right[1279] = 1;
    sample_tiles((uint8_t *)left, (uint8_t *)right, 2560);
    assert(R.sampled == 1 && R.units == 20 && R.units64 == 3 && R.units128 == 4);
    R.sampled = R.units = R.units64 = R.units128 = 0;
    setbuf(stdout, NULL);
    mixed_test();
    pcim_host_reset();
    R.have = R.session = R.pcim_state = 1;
    R.mbox = 0x10000;
    assert(!pcim_host_region(R.mbox, host, sizeof(host)));
    host[H_MAGIC] = RGBOUT_HOST_MAGIC; host[H_VERSION] = RGBOUT_VERSION;
    host[H_ENABLE] = host[H_SESSION] = host[H_CFG] = 1;
    host[H_W] = 1280; host[H_H] = 480; host[H_STRIDE] = 2560;
    host[H_FMT] = RGBOUT_FMT_YCC422;
    memset(uv, 128, sizeof(uv));
    for (i = 0; i < 3; i++) {
        unsigned bus = (i+1)*0x200000;
        host[i == 2 ? H_BUF2 : H_BUF0+i] = bus;
        assert(!pcim_host_region(bus, vram[i], sizeof(vram[i])));
    }
    for (i = 1; i <= 4; i++) {
        y[62*1280] = 20*i;
        rows = rgbout_stats.rows_out;
        picture_test(i, 0);
    }
    assert(rgbout_stats.rows_out - rows == 2 && rgbout_stats.e_used);
    y[600*1280]++;
    picture_test(5, 0);
    assert(R.done_seq == 4);
    y[64*1280] = 120;
    picture_test(6, 1);
    assert(rgbout_stats.e_errs == 1 && R.done_seq == 5);
    y[130*1280] = 123;
    picture_test(7, 0);
    y[478*1280] = 222;
    y[2*1280] = 222;
    i = rgbout_stats.e_used;
    picture_test(8, 0);
    assert(rgbout_stats.stage_alt && rgbout_stats.e_used == i + 1);
    assert(R.done_seq == 7);
    y[10*1280] = 90;
    picture_test(9, 0);
    assert(R.done_seq == 7);
    y[400*1280] = 100;
    picture_test(10, 0);
    assert(R.done_seq == 8);
    host[H_FLAGS] = RGBOUT_HF_NO_EARLY;
    i = rgbout_stats.e_used;
    y[32*1280] = 150;
    picture_test(11, 0);
    assert(R.done_seq == 9 && i == rgbout_stats.e_used);
    /* Warm all three targets with the same 32 x 32 icon. */
    host[H_FLAGS] = 0;
    for (i = 12; i <= 16; ++i) {
        unsigned r;
        for (r = 96; r < 128; ++r)
            memset(y + r*1280 + 256, i*10, 32);
        picture_test(i, 0);
    }
    printf("icon bytes %u\n", R.job_bytes);
    assert(payload == 32*128 && segments == 32);
    /* Move across a chunk boundary, then alternate between opposite
     * edges. A buffer may still need both old and new locations. */
    for (i = 17; i <= 21; i++) {
        unsigned r, x = i == 17 ? 310 : (i & 1 ? 1248 : 0);
        for (r = 96; r < 128; r++) {
            memset(y + r*1280, 0, 1280);
            memset(y + r*1280 + x, 180, 32);
        }
        picture_test(i, 0);
        if (i == 17) assert(payload == 32*256);
        if (i == 21) assert(payload == 32*2560);
    }
    host[H_FLAGS] = RGBOUT_HF_NO_EARLY;
    memset(y, 220, sizeof(y));
    picture_test(22, 0);
    assert(payload == RGBOUT_STAGE_FRAME && segments == (RGBOUT_STAGE_FRAME + RGBOUT_CHUNK_BYTES - 1u) / RGBOUT_CHUNK_BYTES);
    /* Chroma-only deltas, odd lines, sparse changes and the last pixel. */
    for (i = 23; i < 123; i++) {
        unsigned j;
        host[H_FLAGS] = (i % 5 == 0) ? RGBOUT_HF_NO_EARLY : 0;
        for (j = 0; j < i % 13 + 1; j++) {
            unsigned x = (97*i + j*379) % 1280;
            unsigned r = (31*i + j*119) % 480;
            if (i & 1)
                uv[(r/2)*1280 + x] ^= 57;
            else
                y[r*1280 + x] ^= 73;
        }
        if (i % 3 == 0) y[480*1280-1]++;
        picture_test(i, 0);
    }
    /* Abort a final job after one scanline, then require a clean retry. */
    host[H_FLAGS] = RGBOUT_HF_NO_EARLY;
    y[64*1280+222]++;
    picture_test(123, 0);
    y[65*1280+696]++;
    picture_test(124, 0);
    /* SD output in a 1280-wide surface must preserve the padding. */
    host[H_FLAGS] = 0;
    pcim_host_sleep_rate(2);
    for (i = 125; i <= 134; i++) {
        unsigned b, r;
        for (b = 0; b < 3; b++)
            for (r = 0; r < 480; r++)
                memset(vram[b]+r*2560+1600, 0xab, 960);
        y[479*1280+799] ^= 41;
        if (i > 126) y[12*1280+i]++;
        picture_test(i, 0);
        for (r = 0; r < 480; r++)
            for (b = 1600; b < 2560; b++)
                assert(vram[R.last_buf][r*2560+b] == 0xab);
    }
    picture_test(135, 0);
    y[32*1280]++;
    picture_test(136, 0);
    rows = rgbout_stats.rows_reused;
    y[196*1280]++;
    picture_test(137, 0);
    assert(rgbout_stats.rows_reused - rows == 464);
    rows = rgbout_stats.rows_reused;
    y[80*1280]++;
    picture_test(138, 0); /* another DPB slot */
    assert(rgbout_stats.rows_reused == rows);
    i = rgbout_stats.row_reads;
    picture_test(139, 0);
    assert(rgbout_stats.rows_reused - rows == 480);
    assert(i == rgbout_stats.row_reads && !payload);
    rows = rgbout_stats.rows_reused;
    stream.bt709 = 1;
    stream.full = 1;
    host[H_FMT] |= RGBOUT_FMT_LIM;
    picture_test(140, 0);
    assert(rgbout_stats.rows_reused == rows);
    assert(R.w_ack_reused);
    printf("prior ACK reused %u times\n", R.w_ack_reused);
    puts("PASS: VRAM matches full conversion, 464/480 then 480/480 lines reused");
    return 0;
}
