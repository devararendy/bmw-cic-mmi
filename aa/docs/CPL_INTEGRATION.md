# Using the CarPlay port's DSP video route for Android Auto

Source: `cic_cpl-2026.12.9.zip` (CPPlugin 2026.12.9), binaries only, used with the author's
permission. Reverse engineered from SH4 disassembly (ntosh-objdump) of `CPL/libcicplay.so`
and `CPL/CPPlugin.so`. Nothing of it is copied into our sources; the files are installed
as they are and keep the author's credit.

## What the package is

| File | Role |
|---|---|
| `h264blob_2363004.bin` (C1A), `h264blob.bin` (C13) | DSP H.264 decoder `c64avc v0.1.0 High (bmw-cic dsp-h264 shim 2)`, header `AAPB`/`AVCB` |
| `dspload` | puts the blob into the car's DVD DSP image -> `/mnt/hbdebug/cpl/dvd_dm642_cpl.bin` |
| `cicaalive` | a fork of ours: reads the same ring `/cicaa_live`, stops on `/dev/shmem/aap.stop`, video only |
| `libcicplay.so` | CarPlay stack + the display (L1) route + the ring writer with the SEI the DSP needs |
| `CPPlugin.so` | the HMI plugin: dlopen()s libcicplay, spawns cicaalive, drives the L1 route |

The DSP blob and libcicplay share a versioned contract ("host block", SEI with session and
mailbox bus address). A DSP of another build refuses the block ("no mixed mode"), so the blob,
libcicplay and their cicaalive must be used together, from the same package.

## Exported API (libcicplay.so), all called from HmiMain's process

Display route (CPPlugin resolves these with dlsym into function pointers):

| Function | Signature (from the callers and the bodies) | Notes |
|---|---|---|
| `cicplay_rgb_offered` | `int (void)` | 0: DSP route not available ("libcicplay.so is too old" otherwise) |
| `cicplay_rgb_start` | `int (void)` | 0 ok; -1, -3, -4, -5 failures (logged in cicplay.log) |
| `cicplay_rgb_poll` | `int (void)` | state: -1 failed, 0 idle, 1 wait, 2 showing, 3 stopping. Plugin calls it from its tick |
| `cicplay_rgb_stop` | `void (void)` | "L1 handed back, enable 0; surfaces freed once the DSP is idle" |
| `cicplay_l1_state` | `int (void)` | 0 off, 1 ready, 2 taken, 3 blocked by cid 28, 4 paused (DSP stall) |
| `cicplay_l1_take` | `int (void)` | 0 taken (capture unbound, picture on L1); 1 later; -1 failed -> stop display |
| `cicplay_l1_assert` | `void (const char *why)` | re-assert after HMI shows ("own show", "menu hold") |
| `cicplay_l1_release` | `void (const char *why)` | NULL/"" -> "plugin"; L1 back, capture bound back |
| `cicplay_l1_hmi_shows` | `int (void)` (tail call, args passed through) | HmiMain's lists show cid 28 |

Video input (the ring writer; it maps `/cicaa_live`, puts the SEI before each IDR, offers the
DSP clock block to cicaalive, serves cicaalive's key frame requests):

| Function | Signature | Notes |
|---|---|---|
| `video_open` | `void *(void)` | ctx (0x2c0 bytes); defaults 800x480; dump to `/mnt/hbdebug/cpl/logs/carplay.h264` with `dump.on` |
| `video_configure` | `int (void *ctx, ?, const uint8_t *avcc, unsigned len)` | avcC; NULL/0 -> "waiting for in-band SPS/PPS". 2nd arg not yet known |
| `video_frame` | `int (void *ctx, const uint8_t *au, unsigned len)` | Annex B (internal fn with last arg 0) |
| `video_frame_length4` | same | 4-byte NAL lengths (AVC, what AA sends) |
| `video_dsp_set_key_frame_request` | `void (cb, void *user)` | callback when cicaalive asks for an IDR |
| `video_dsp_request_key_frame` | passthrough | |
| `video_close` | `void (void *ctx)` | |

## Integration plan for AAPlugin

1. Installer: install their `dspload`, blob, `cicaalive`, `libcicplay.so` to `/mnt/hbdebug/cpl`
   exactly as their `install.sh` does (DSP image `dvd_dm642_cpl.bin`).
2. AAPlugin (HmiMain): `dlopen("/mnt/hbdebug/cpl/libcicplay.so")`, resolve the functions above.
   On AA video start: `cicplay_rgb_offered` -> `cicplay_rgb_start`; in the tick
   `cicplay_rgb_poll` / `cicplay_l1_state`, `cicplay_l1_take` when the first picture is there;
   on HMI show `cicplay_l1_assert`; camera / leave: `cicplay_l1_release`; stop: `cicplay_rgb_stop`.
3. libcicaa (AA video): instead of our ring writer, `video_open` + `video_configure(avcC)` +
   `video_frame_length4(AU)`; IDR requests from `video_dsp_set_key_frame_request` -> AA
   `VIDEO_FOCUS`/key frame request.
4. Spawn their cicaalive the way CPPlugin does (arguments still to be read from CPPlugin).

## Still open (next disassembly)

- `video_configure` 2nd argument; whether `video_open` needs `cicplay_start`/logging init first
  (`cicplay_rgb_start` calls three internal checks before it does anything).
- cicaalive's command line as CPPlugin spawns it, and the DSP image load (dspload arguments).
- Whether rgb_start needs HmiMain's layer-manager client hook that CPPlugin installs
  ("l1.hook.not_found: no %s slot holding the client's %p").

## Implemented (2026-12-12): option A, their blob + our host code

- `third_party/cpl/`: blob (C1A + C13) and their dspload with the blob path changed to
  `/mnt/hbdebug/aap/h264blob.bin`. Staged as `AAP/cpldsp/`.
- Installer: with `AAP/cpldsp/` it links their blob (`dspload image/blob/patch`) into
  `dvd_dm642_aa.bin` and writes `cpr.on`; falls back to our aargb block if that fails.
- `src/cicaalive/cpr.inc`: mailbox page (MAP_PHYS|MAP_ANON, uncached), host block v2, CPRB SEI
  before every IDR, flips from the DSP block (done_seq/buffer, ack_seq), flow control from the
  decoded count (+0x70). Our capture unbind / L1 take / re-assert / camera code is unchanged.
- Not done: their DSP clock block (cicaalive keeps its own clock path), colour matrix setup on L1
  (L1 is the capture layer, YUV already), only 1 VRAM buffer (repeated as buf_bus[0..2]).
