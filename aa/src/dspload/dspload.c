/* dspload: helper for the DM642 video DSP and the installer.
 *
 *   dspload words <image>      our firmware word patches on the image the CarPlay port's dspload
 *                              linked c64avc into (see words_file)
 *   dspload on <patched>       pathmgr_symlink(patched -> original) + DSP reboot (a link to another image, e.g. CarPlay's, is removed first)
 *   dspload off                remove the link + DSP reboot (stock image)
 *   dspload reboot <patched>   DSP reboot only, with our link in place (DSP left stuck)
 *   dspload linked <patched>   exit 0 if the link is active
 *   dspload verify <a> <b>     exit 0 if files are identical
 *   dspload sysreboot          sync + clean CIC reboot (installer)
 *
 * The link lives in RAM (procnto prefix): a CIC reboot always restores the stock
 * image; flash is never modified. dev-dspipc reloads the firmware from its stored
 * filename= on DSPIPC_REBOOT, so the link redirects it to the patched copy.
 *
 * DSP patch (dvd_dm642.bin, TI boot table, big-endian words). Known images, told
 * apart by size and checked word by word before anything is written:
 *   C1A  2363004 bytes  (E9x, 9283417A)
 *   C13  2356132 bytes  (2356132-20100420)
 * Same patches in both, at the image's own file offsets (C1A addresses shown):
 *   vddSetupDecoder width check 720 -> 800   C64x "mvk 0x2d0,a4" at 0x81f147e4
 *   H.264 SPS pic_width_in_mbs limit 46 -> 51 C64x "mvk 0x2e,a5" at 0x819527ec
 *   late-frame skip counter: the store "stw A0,*A3" at 0x81f1bd34 becomes a NOP
 *                                            (p-bit kept, so the execute packet is unchanged)
 *   AVPipeReady at 0x81f18d94: 7 words of tools/dsp/avpipe_ready.asm (assembled with
 *     TI cgt 7.4.24): ready = (first video PTS at 0x81908d68 != -1). The reference
 *     clock starts with video only, so cicaalive sends no silent AAC track any more
 *     (before: no clock until the video ES buffer was full, ~30 s of lag).
 *
 * Why the third patch: after one late frame the DVD firmware computes how many
 * frames it is behind and then silently drops that many following frames (it saw
 * values like 39). A DVD always delivers new frames, Android Auto does not: it only
 * sends a frame when the screen changes. So after e.g. fast scrolling the picture
 * froze until N more frames had arrived (tilting the controller "helped" because it
 * produces new frames). With the counter store removed a late frame is simply shown
 * late and the next frames are shown normally.
 *
 * Output only to stdout. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <devctl.h>
#include <sys/stat.h>
#include <sys/pathmgr.h>
#include <sys/sysmgr.h>
#include "aap_paths.h"

#define ORIG AAP_DSP_ORIG
#define DEV  "/dev/dspipc/dm642.0/ctrl"   /* libdspipc opens "%s/ctrl" O_RDWR */
#define DSPIPC_REBOOT 0x8004050c

struct Word { long off; unsigned old_w, new_w; };
static const struct Word kC1A[] = {
    { 0x094518L, 0x02016829u, 0x02019029u },   /* width 720 -> 800 */
    { 0x1ddcfcL, 0x02801728u, 0x028019a8u },   /* SPS width in MBs 46 -> 51 */
    { 0x09ba68L, 0x000c0275u, 0x00000001u },   /* no frame dropping after a late frame */
    { 0x0968e8L, 0x0228a358u, 0x0204a358u },   /* "Video Decode Error=" printed at level 1, not 10 */
};
static const struct Word kC13[] = {
    { 0x0996f8L, 0x02016829u, 0x02019029u },
    { 0x1dc2c4L, 0x02801728u, 0x028019a8u },
    { 0x095db8L, 0x00140274u, 0x00000000u },   /* p-bit 0 here */
    { 0x09b67cL, 0x0228a358u, 0x0204a358u },
};
/* CarPlay port images (bmw-cic-mmi cpl dspload rows): their own patch already raises width (1280) and the SPS limit
 * and removes the late-frame drop, so these words are checked as done; the log-level word is not known for them. */
static const struct Word k2362340[] = {
    { 0x094518L, 0x02016829u, 0x02019029u },
    { 0x1dda64L, 0x02801728u, 0x028019a8u },
    { 0x09ba68L, 0x000c0275u, 0x00000001u },
};
static const struct Word k2362232[] = {
    { 0x094498L, 0x02016829u, 0x02019029u },
    { 0x1dd9f8L, 0x02801728u, 0x028019a8u },
    { 0x09b9a8L, 0x000c0275u, 0x00000001u },
};
static const struct Word k2026684[] = {
    { 0x065874L, 0x02016829u, 0x02019029u },
    { 0x18dd9cL, 0x02801728u, 0x028019a8u },
    { 0x05d0b8L, 0x00140274u, 0x00000000u },
};
#define N(a) ((int)(sizeof a / sizeof a[0]))
/* log_fn: the image's debug print, log(level, fmt, ...) as CreateDecoder uses it (C1A
 * 0x81f139ac..); 0 = not known (the DSP block then prints nothing) */
static const struct { const char *name; long size; const struct Word *w; int n; long proc_off; unsigned proc_old, log_fn; } kImage[] = {
    { "C1A", 2363004L, kC1A, N(kC1A), 0x136310L, 0x8197d760u, 0x81f97f80u },
    { "C13", 2356132L, kC13, N(kC13), 0x134ed0L, 0x8197cfe0u, 0 },
    { "2362340", 2362340L, k2362340, N(k2362340), 0, 0, 0 },   /* CIC 1023C, DSP 4.01 (untested) */
    { "2362232", 2362232L, k2362232, N(k2362232), 0, 0, 0 },   /* CIC 1023B, DSP 3.92 (untested) */
    { "2026684", 2026684L, k2026684, N(k2026684), 0, 0, 0 },   /* CIC 0947B, DSP of Sep 4 2009 (untested) */
};

static int dsp_reboot(void)
{
    int fd, rc, arg = 0;
    fd = open(DEV, O_RDWR);
    if (fd < 0) { printf("REBOOT open %s err=%d\n", DEV, errno); return 2; }
    rc = devctl(fd, DSPIPC_REBOOT, &arg, sizeof arg, NULL);
    printf("DSP_REBOOT rc=%d\n", rc);
    close(fd);
    return rc == EOK ? 0 : 3;
}

/* read()/write() on QNX may transfer fewer bytes than asked (seen on EFS_RO
   at boot, issue #32): loop until done. Returns bytes done, or -1 on error. */
static long read_full(int fd, void *buf, long n)
{
    long done = 0; int r;
    while (done < n) {
        r = read(fd, (char *)buf + done, n - done);
        if (r < 0) { if (errno == EINTR) continue; return -1; }
        if (r == 0) break;
        done += r;
    }
    return done;
}

static long write_full(int fd, const void *buf, long n)
{
    long done = 0; int r;
    while (done < n) {
        r = write(fd, (const char *)buf + done, n - done);
        if (r < 0) { if (errno == EINTR) continue; return -1; }
        if (r == 0) break;
        done += r;
    }
    return done;
}

/* 0 if identical */
static int same(const char *a, const char *b)
{
    static unsigned char x[4096], y[4096];
    int fa = open(a, O_RDONLY), fb = open(b, O_RDONLY), na, nb, r = 1;
    if (fa >= 0 && fb >= 0) {
        for (;;) {
            na = read_full(fa, x, sizeof x); nb = read_full(fb, y, sizeof y);
            if (na != nb || na < 0) break;
            if (na == 0) { r = 0; break; }
            if (memcmp(x, y, na)) break;
        }
    }
    if (fa >= 0) close(fa);
    if (fb >= 0) close(fb);
    return r;
}

static unsigned be32(const unsigned char *p) { return (unsigned)p[0] << 24 | (unsigned)p[1] << 16 | (unsigned)p[2] << 8 | p[3]; }
static void put_be32(unsigned char *p, unsigned v) { p[0] = v >> 24; p[1] = v >> 16; p[2] = v >> 8; p[3] = v; }

/* "words FILE": our firmware word patches (width 720 -> 800, SPS 46 -> 51 MBs, no frame drop,
 * error log level) on an image patched by someone else (the CPR route: the CarPlay port's
 * dspload added its blob behind the boot table, so the size is not the stock one). The image
 * is found by its words: every word of one table must hold the old or the new value. */
static int words_file(const char *path)
{
    unsigned char *img; long n; int fd, i, k;
    fd = open(path, O_RDWR);
    if (fd < 0) { printf("WORDS open %s err=%d\n", path, errno); return 1; }
    n = lseek(fd, 0, SEEK_END); lseek(fd, 0, SEEK_SET);
    if (n <= 0x200000L || n > 0x400000L || !(img = malloc(n))) { printf("WORDS size %ld\n", n); close(fd); return 1; }
    if (read_full(fd, img, n) != n) { printf("WORDS read failed err=%d\n", errno); close(fd); free(img); return 1; }
    /* Car 2026-12-13: rc 7 on the CarPlay port's image. It shows 1280-wide pictures, so it
       raises the same limits itself (another mvk constant): words 0/1 count as done when
       they are the same mvk with a constant >= ours; words 2/3 (cosmetic) are skipped when
       someone else changed them. */
    for (k = 0; k < N(kImage); k++) {
        for (i = 0; i < kImage[k].n; i++) {
            const struct Word *p = &kImage[k].w[i];
            unsigned w;
            if (p->off + 4 > n) break;
            w = be32(img + p->off);
            if (w == p->old_w || w == p->new_w) continue;
            if (i < 2 && (w & ~(0xffffu << 7)) == (p->old_w & ~(0xffffu << 7))
                && ((w >> 7) & 0xffff) >= ((p->new_w >> 7) & 0xffff)) continue;
            if (i >= 2) continue;
            break;
        }
        if (i == kImage[k].n) break;
    }
    if (k == N(kImage)) {
        printf("WORDS no known image in %s (%ld bytes)\n", path, n);
        for (k = 0; k < N(kImage); k++) for (i = 0; i < kImage[k].n; i++) if (kImage[k].w[i].off + 4 <= n)
            printf("WORDS %s word %d at 0x%lx: %08x (old %08x new %08x)\n", kImage[k].name, i, kImage[k].w[i].off,
                   be32(img + kImage[k].w[i].off), kImage[k].w[i].old_w, kImage[k].w[i].new_w);
        close(fd); free(img); return 1;
    }
    for (i = 0; i < kImage[k].n; i++) {
        unsigned w = be32(img + kImage[k].w[i].off);
        if (w == kImage[k].w[i].old_w) put_be32(img + kImage[k].w[i].off, kImage[k].w[i].new_w);
        else if (w != kImage[k].w[i].new_w) printf("WORDS word %d at 0x%lx kept %08x (changed by the image's own patch)\n", i, kImage[k].w[i].off, w);
    }
    lseek(fd, 0, SEEK_SET);
    if (write_full(fd, img, n) != n) { printf("WORDS write failed err=%d\n", errno); close(fd); free(img); return 1; }
    fsync(fd); close(fd); free(img);
    printf("WORDS_OK %s image %s: width 800, SPS 51 MBs, no late-frame drop\n", path, kImage[k].name);
    return 0;
}

/* The blob changes the file size. Use the selected profile and check the
 * vddSetupDecoder instruction sequence before touching the temporary copy.
 * Return 2 on a failed write: the image must then be discarded. */
static int hdwords_file(const char *path, const char *profile)
{
    unsigned char b[16];
    int fd, k;
    long off;
    unsigned width, height;
    for (k = 0; k < N(kImage); k++)
        if (!strcmp(profile, kImage[k].name)) break;
    if (k == N(kImage)) return 1;
    off = kImage[k].w[0].off;
    fd = open(path, O_RDWR);
    if (fd < 0) { printf("HDWORDS open %s err=%d\n", path, errno); return 1; }
    if (lseek(fd, off, SEEK_SET) != off || read_full(fd, b, sizeof b) != sizeof b) {
        printf("HDWORDS %s read failed\n", profile); close(fd); return 1;
    }
    width = be32(b); height = be32(b + 12);
    /* height: "mvk 576 / 720" into the register of this image (C1A/C13 0x0301..., 2026684 0x0f81...):
       opcode and side bits compared, the destination register and the constant free */
#define HD_CONST(w)  (((w) >> 7) & 0xffffu)
#define HD_OP(w)     ((w) & ~((0xffffu << 7) | (0x1fu << 23)))
    if ((width != 0x02028029u && width != kImage[k].w[0].new_w && width != kImage[k].w[0].old_w)
        || be32(b + 4) != 0x01940ad9u || be32(b + 8) != 0x02900adbu
        || HD_OP(height) != HD_OP(0x0301202au) || (HD_CONST(height) != 576u && HD_CONST(height) != 720u)) {
        printf("HDWORDS %s unknown sequence at 0x%lx\n", profile, off);
        close(fd); return 1;
    }
    /* Some loaders only raise the width to 800. Ensure both bounds. */
    {
    unsigned height720 = (height & ~(0xffffu << 7)) | (720u << 7);
    if (width != 0x02028029u || height != height720) {
        put_be32(b, 0x02028029u);
        put_be32(b + 12, height720);
        if (lseek(fd, off, SEEK_SET) != off || write_full(fd, b, sizeof b) != sizeof b
            || lseek(fd, off, SEEK_SET) != off || read_full(fd, b, sizeof b) != sizeof b
            || be32(b) != 0x02028029u || be32(b + 4) != 0x01940ad9u
            || be32(b + 8) != 0x02900adbu || be32(b + 12) != height720) {
            printf("HDWORDS %s write/verify failed\n", profile); close(fd); return 2;
        }
        fsync(fd);
    }
    }
    close(fd);
    printf("HDWORDS_OK %s 1280x720 height at 0x%lx\n", profile, off + 12);
    return 0;
}

static int linked(const char *img)
{
    char b[256]; int n = readlink(ORIG, b, sizeof b - 1);
    if (n <= 0) return 1;
    b[n] = 0;
    return strcmp(b, img) != 0;
}

int main(int argc, char **argv)
{
    const char *mode = argc > 1 ? argv[1] : "";
    int rc;
    setvbuf(stdout, NULL, _IONBF, 0);
    if (!strcmp(mode, "verify") && argc > 3) return same(argv[2], argv[3]);
    if (!strcmp(mode, "words") && argc > 2) return words_file(argv[2]);
    if (!strcmp(mode, "hdwords") && argc > 2) return hdwords_file(argv[2], argc > 3 ? argv[3] : "C1A");
    if (!strcmp(mode, "linked") && argc > 2) return linked(argv[2]);
    /* reboot <patched>: the plugin found the DSP left stuck by cicaalive (exit 3). dev-dspipc keeps the stuck
       channel until the DSP reboots, and "on" does not reboot an image already linked. Only with our link in
       place, so the reboot loads ours again. */
    if (!strcmp(mode, "reboot") && argc > 2) {
        if (linked(argv[2])) { printf("DSP_NOT_LINKED\n"); return 5; }
        return dsp_reboot();
    }
    if (!strcmp(mode, "on") && argc > 2) {
        struct stat a, b;
        char cur[256];
        int n;
        if (!linked(argv[2])) { printf("DSP_ALREADY_LINKED\n"); return 0; }
        /* ORIG linked to another image (the CarPlay port's dspload links its own): the size check below would
           then read that image through the link and refuse ours ("Unable to show AA"). Ours must exist first;
           then that link goes, and the checks see the stock image. */
        n = readlink(ORIG, cur, sizeof cur - 1);
        if (n > 0) {
            cur[n] = 0;
            if (stat(argv[2], &a) || a.st_size <= 0) { printf("DSP_IMAGE_MISSING_OR_SIZE\n"); return 1; }
            rc = pathmgr_unlink(ORIG);
            printf("DSP_UNLINK_OTHER %s rc=%d errno=%d\n", cur, rc, rc ? errno : 0);
            if (rc) return 4;
        }
        if (stat(argv[2], &a) || stat(ORIG, &b) || a.st_size < b.st_size) { printf("DSP_IMAGE_MISSING_OR_SIZE\n"); return 1; }   /* step B makes it larger */
        rc = pathmgr_symlink(argv[2], ORIG);
        printf("DSP_LINK rc=%d errno=%d\n", rc, rc ? errno : 0);
        if (rc) return 4;
        return dsp_reboot();
    }
    if (!strcmp(mode, "off")) {
        rc = pathmgr_unlink(ORIG);
        printf("DSP_UNLINK rc=%d\n", rc);
        return dsp_reboot();
    }
    if (!strcmp(mode, "sysreboot")) {
        printf("SYSREBOOT in 3 s\n"); sync(); sleep(3); sync();
        return sysmgr_reboot();
    }
    printf("usage: dspload words|on|off|reboot|linked|verify|sysreboot ...\n");
    return 1;
}
