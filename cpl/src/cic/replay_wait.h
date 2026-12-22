/* IP camera: whether to wait for the camera's next IDR instead of giving the frames since its last one again.
 *
 * Given again, those frames are already old, and the DSP takes them all before it has decoded the first (cicaalive's
 * vpics limit only starts then), so nothing can be dropped. It decodes ~30 pictures/s, so at 24/s a backlog of 20
 * lasted some 5 s on the screen, while the next IDR was 30..230 ms away in every session logged.
 * No other include: ipc/host/replay_test.c runs it on the Mac. */
#ifndef REPLAY_WAIT_H
#define REPLAY_WAIT_H

#define REPLAY_FRESH_MS 250L    /* frames this recent cost less than a wait */
#define REPLAY_WAIT_MS 1200L    /* the longest wait for an IDR (the plugin gives a route 8 s for its first picture) */
#define REPLAY_LONG_MS 2000L    /* no IDR for this long, interval unknown: a camera with rare IDRs */

/* age: ms since the last IDR; gap: ms between the last two IDRs, 0 unknown; waited: ms since the key frame was asked
 * for. 1: wait, 0: give the kept frames now. */
static int replay_wait(long age, long gap, long waited)
{
    if (age <= REPLAY_FRESH_MS || waited >= REPLAY_WAIT_MS)
        return 0;
    if (gap > 0)
        return gap - age <= REPLAY_WAIT_MS - waited;
    return age < REPLAY_LONG_MS;
}

#endif
