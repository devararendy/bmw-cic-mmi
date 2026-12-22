/* replay_wait.h: the decision itself, then the first seconds of a session with and without it, in a model of the CIC
 * taken from the car's logs: the DSP takes every picture at once until its first is decoded, 240 ms after the first
 * IDR, then decodes 30 a second. Exits 1 if a check fails. */
#include <stdio.h>
#include "replay_wait.h"

static int bad;
#define CHECK(c) do { if (!(c)) { printf("FAILED line %d: %s\n", __LINE__, #c); bad = 1; } } while (0)

/* The picture's age on the screen at time t after the ask. The camera sent its last IDR `age` ms before the ask. */
static void run(int wait_on, double fps, long gop, long age, long known_gap, double *first, double at[4])
{
    double start = -1, src0 = 0, step = 1000 / fps, done, t;
    int k;
    if (wait_on)
        for (t = 0; t <= REPLAY_WAIT_MS + 200; t += 200) {    /* the worker looks every 200 ms */
            if (gop - age <= t) { start = gop - age; src0 = gop - age; break; }
            if (!replay_wait(age + (long)t, known_gap, (long)t)) { start = t; src0 = -age; break; }
        }
    else { start = 0; src0 = -age; }
    done = start + 240;
    *first = done;
    for (k = 0; k < 4; k++) at[k] = -1;
    for (k = 0; done < 9000; k++) {
        double sent = src0 + k * step, in = sent > start ? sent : start;
        int j;
        if (k) done = (done > in ? done : in) + 1000 / 30.0;
        for (j = 0; j < 4; j++)
            if (at[j] < 0 && done >= *first + 500 + j * 1000) at[j] = done - sent;
    }
}

int main(void)
{
    static const struct { double fps; long gop, age, gap; } c[] = {
        { 24.4, 1000, 800, 0 }, { 24.4, 1000, 800, 1000 }, { 24.4, 1000, 300, 1000 }, { 24.4, 1000, 100, 1000 },
        { 15.2, 1000, 850, 1000 }, { 25, 2000, 1000, 2000 }, { 25, 4000, 1500, 4000 } };
    unsigned i;
    CHECK(!replay_wait(0, 0, 0) && !replay_wait(250, 1000, 0));       /* fresh: at once */
    CHECK(replay_wait(800, 1000, 0) && replay_wait(800, 0, 0));       /* the next is near, or may be */
    CHECK(!replay_wait(1000, 4000, 0));                               /* known to be far */
    CHECK(!replay_wait(2000, 0, 0));                                  /* rare IDRs, interval unknown */
    CHECK(replay_wait(1100, 1000, 300));                              /* a little overdue */
    CHECK(!replay_wait(5000, 1000, REPLAY_WAIT_MS) && !replay_wait(1900, 0, REPLAY_WAIT_MS));   /* never for ever */
    printf("fps  gop  age  | before: first, delay at 0.5 1.5 2.5 3.5 s | cam4: first, delay\n");
    for (i = 0; i < sizeof c / sizeof *c; i++) {
        double f0, f1, a[4], b[4];
        run(0, c[i].fps, c[i].gop, c[i].age, c[i].gap, &f0, a);
        run(1, c[i].fps, c[i].gop, c[i].age, c[i].gap, &f1, b);
        printf("%4.1f %4ld %4ld | %4.0f  %4.0f %4.0f %4.0f %4.0f | %4.0f  %4.0f %4.0f %4.0f %4.0f\n", c[i].fps, c[i].gop,
               c[i].age, f0, a[0], a[1], a[2], a[3], f1, b[0], b[1], b[2], b[3]);
        CHECK(b[0] <= a[0] + 1 && f1 <= f0 + REPLAY_WAIT_MS + 200);
    }
    printf("replay_wait: %s\n", bad ? "FAILED" : "ok");
    return bad;
}
