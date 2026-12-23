# DSP clock in the status block (design, 2026-12-07)

Status: step 1 implemented (publish + host log, PTS unchanged), not run in the car yet.
Applies to the C1A DSP image (dvd_dm642.bin, 2363004 B).

## Problem

The host has no reading of the DSP's A/V clock. Today (cicaalive.c, live.inc):

- The clock "starts" when a DSP log line contains `StartRefClk` or `AVPipeReady`; the host
  takes its own monotonic time at that moment (`g_clk_us`). The log line arrives late and
  with jitter, so the host's zero is off by an unknown amount.
- Video PTS = host arrival time - `g_clk_us` + `vlead` (300 ms default). The margin hides the
  unknown offset and drift between host time and DSP time.
- Delay is estimated from the 0xe7 type 1 message (PTS of the frame being shown); when it
  grows, a resync skips to the next IDR (visible flicker).
- The clock only starts because silent AAC fills the audio pipe (prefill up to 8 s).

Result: 190-350 ms delay, resyncs, black flashes; and no way to tell offset from drift.

## Source of the clock (C1A, from docs/../clock/CLOCK_TRACE.md)

- Reference getter `0x81f18654`: returns -1 while the clock is not started (state word
  `0x81908d50` == -1), else `state[0] + 45 * (counter - snapshot)` (or `state[0]` when the
  mode does not let it advance). Counter at `0x819ccdd8`. The value is in the same units as
  video PTS ("Property video 45k pts"): 45 kHz is expected, still to be measured.
- The getter only reads globals. aargb runs inside the VideoDecode task, so calling it from
  there is the same context as the BMW code that already calls it.
- Our own time base: TIMER (CPU/8 = 75 MHz, `aavc_ticks()`), independent of BMW.

## Transport: the existing status block

aargb already writes `st[]` (magic "AARS", version 2, 32 words) by PCI master into Carmine
VRAM; cicaalive polls it every 2 ms (carmine.inc `cm_thread`). Extend it, version 3:

| word | name | meaning |
|---|---|---|
| 32 | S_CLK_SEQ0 | snapshot counter, written first |
| 33 | S_CLK_REF | BMW reference getter result (-1: clock not started) |
| 34 | S_CLK_COUNTER | raw `*0x819ccdd8` |
| 35 | S_CLK_STATE0 | raw `*0x81908d50` (base; changes on every restart = rebase) |
| 36 | S_CLK_DSP_TICK | `aavc_ticks()` at the moment of the reading |
| 37 | S_CLK_FLAGS | bit 0: getter found in this image (else words 32..39 stay 0) |
| 38 | S_CLK_REBASES | count of changes of S_CLK_STATE0 seen by the DSP |
| 39 | S_CLK_SEQ1 | same value as word 32, written last |

- Torn reads: the PCI write goes word by word in address order, so the host takes a snapshot
  only when SEQ0 == SEQ1 and both are new (read SEQ1 first, then the rest, then SEQ0).
- When: on every process() call (one per access unit, ~30/s), not only after a picture. No
  new DSP task, no timer interrupt: nothing added to the BMW scheduler. When video stops the
  snapshots stop too; the host sees that by the age of the last one.
- Cost: one PCI write of 160 B per call (today 128 B per picture), and three loads.
- Guard: aargb compares the getter's first three instruction words with the C1A ones
  (0x01c6a829, 0x02c6722b, 0x027ca358) once, and logs "AARG clock getter found/not found".
- The getter, when the clock does not advance, also stores the counter as the new snapshot
  (`0x81908d54`); calling it is what BMW's own code does on every frame.

## Host side (cicaalive)

A clock tracker fed from `cm_thread` (already polling every 2 ms):

1. Each new snapshot: pair (host monotonic us at the poll, REF). The poll lag is <= 2 ms
   plus PCI latency; take the pair with the smallest host-minus-REF residue over a window of
   ~1 s (the lowest one is the least delayed reading).
2. Fit REF = rate * host_us + offset over the last ~10 s: rate gives the DSP clock speed
   against the host (expected 45 ticks/ms; drift in ppm), offset gives where the DSP clock
   is "now".
3. Rebase (STATE0 changed, REF went back, or REF == -1): drop the history and start again.
4. Use: video PTS = predicted REF now + lead, lead small (first try 80 ms, config in
   vlead_ms.txt as today). Audio PTS (`g_apts`) on the same predicted REF.
5. Fallback: no valid snapshot for 500 ms, or the version is < 3 -> today's method
   (log line start + vlead), logged once.

Logs (always): first snapshot, measured rate (ppm), offset spread, rebases, how often the
fallback is used; and once per 10 s "CLKTRK ref-now - shown-PTS" from the 0xe7 messages, so
the real end-to-end delay can be compared before and after.

## Step 1 as implemented

- DSP: `src/aargb/aargb.c` `clk_sample()` in `send_status()` (every process() call once the
  config SEI is known).
- Host: `src/cicaalive/carmine.inc` `ck_poll()` in `cm_thread`. Log lines, all "CLKBLK":
  first snapshot; "DSP clock running" with how long ago the host saw the log-line start;
  every 10 s: snapshots, ref rate per ms and ppm against 45, DSP timer MHz (expected 75),
  ref-minus-host spread in us, torn reads, rebases, "not started" count; rebases and stops.
- What to read after the car run: ppm (offset drift), spread (how well one snapshot gives
  "now"), the start difference against the log line, and rebases at start / phone changes.

## Step 2 as implemented (switch, off by default)

- `vlead_ms.txt` with the word `dspclk` (e.g. `80 dspclk`): video PTS = DSP clock at the
  frame's arrival + lead. DSP clock at host time h = h + the largest (ref us - host us) of the
  last 32 snapshots (a snapshot is only ever read late). No valid clock (not started,
  rebased, or no snapshot for 500 ms) -> the log-line PTS as before, logged ("DSPCLK ...").
- First frame keeps PTS 0 (as today); audio PTS unchanged.
- Known limit: the tracker is read without a lock (64-bit values on a 32-bit CPU): a rare
  torn offset can shift one frame's PTS; acceptable for the test.

## Steps

1. **Measure only**: DSP publishes words 32..39; host logs snapshots and the fit, and does
   NOT change PTS. Car run: confirm 45 kHz, the jitter of the pairs, rebases at start/seek,
   and whether REF moves while only video plays.
2. **Drive PTS** from the tracker behind a switch (`vlead_ms.txt` word "dspclk"), compare
   delay and resync count against step 1 logs.
3. **Default on** if step 2 is better; keep the fallback.
4. Separate, later: a video-only clock start (no silent AAC), see CLOCK_TRACE.md. The clock
   block makes that test measurable (REF stays -1 or starts).

## Open points

- Units and writer of `0x819ccdd8` are not proven (step 1 measures them).
- Whether the getter's "does not advance" mode happens during AA (pause, trick play): the
  host would see REF frozen; it then keeps the last offset and logs it.
- In step B (pictures straight to VRAM) the BMW display path is not used, but the BMW clock
  still runs from the same demux; the tracker is still useful for audio/video alignment.

## Flow control and PTS slew (2026-12-07, switches, off by default)
- `flowctl` in vlead_ms.txt (any position, e.g. `80 dspclk flowctl`): with the libavc route,
  before each AU the host waits (2 ms polls) while AUs sent - libavc calls (status word 31)
  > 4. After 400 ms still over: catch up through the existing RESYNC (skip to a fresh IDR
  once the backlog is shown). Logs "FLOWCTL ...".
- With `dspclk`: the PTS moves at most 5 ms per frame away from (last PTS + host time
  since); jumps over 1 s are taken at once. Logs "DSPCLK slew/jump".

## Video only (2026-12-07, switch "vonly", off by default)
- No audio header and no silent prefill: the DSP clock is expected to start on video alone.
  The clock block (ck.started) or the log line sets the host's clock start.
- Fallback (unlike a hard error): no clock 3 s after the first IDR -> silent audio track as
  before. Logs "VONLY ...". Not yet done: switching avSync repeat/skip off.
