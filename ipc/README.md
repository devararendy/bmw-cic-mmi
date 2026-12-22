# ipc: IP camera (RTSP) for the BMW CIC

Work in progress: an RTSP camera shown on the CIC, reached over an Android phone's USB tethering. The code that is
meant for the CIC is plain C with no OS calls of its own, so it is tested on a Mac first:

| Path                       | What                                                                              |
| -------------------------- | --------------------------------------------------------------------------------- |
| `src/net/rndis.c`          | RNDIS host (Android USB tethering): INIT, MAC, packet filter, data framing        |
| `src/rtsp/rtsp_client.c`   | RTSP over TCP (interleaved), SDP, RTP H.264 depacketizer, drop until IDR on loss  |
| `host/`                    | Mac bench: libusb + lwIP (cpl's submodule) drive the two, write a `.h264` file    |

## Mac bench

Needs libusb (`brew install libusb`) and cpl's lwIP submodule (`git submodule update --init cpl/third_party/lwip`).

```bash
cd ipc/host && make
./ipc_bench usb "rtsp://{gw}:8554/live" 20 out.h264    # phone on USB tethering, {gw} = the phone
./ipc_bench sock rtsp://<phone-ip>:8554/live 20 out.h264   # same client over the Mac's own network
```

It prints DHCP, the RTSP exchange, frames per second and loss, then checks the stream against the CIC's DSP limits
(`cpl/src/cic/video_dsp.c`). The HoRNDIS kext, if installed, holds the phone's interface: unload it first
(`sudo kextunload -b com.joshuawise.kexts.HoRNDIS`; it loads again when the phone is plugged in again).

## On the CIC

The camera is a second kind of session inside CarPlay's `libcicplay.so` (button **IP Camera** on the CarPlay page), not a
plugin of its own. New code: `cpl/src/cic/usb_rndis_qnx.c` (RNDIS over io-usb), `cpl/src/cic/ipcam.c` (USB, DHCP, RTSP) and
`cam_worker` in `cpl/src/cic/cicplay.c` (the picture takes the screen mirroring stream's way to the DSP). The camera's URL is
in `cameras.txt`; see [cpl's README](../cpl/README.md#ip-camera-cplsetcamerastxt).

**State: compiled with a self-built GCC 14 (see below), never run on a CIC.**

`cd ipc/host && make test` runs that transport on a Mac against a fake io-usb and a fake phone (`cic_test.c`; needs a recording
of the bench, `REC=file.h264`): playing, a camera that starts late, unplugging, a stream that stops, a format the DSP cannot
take, no DHCP, and Disconnect while waiting. The DSP, the screen and the HMI code are not covered.

## Findings

- **RNDIS, not NCM.** Android tethering defaults to RNDIS. Forcing NCM (`tether_force_usb_functions 1`) failed on
  both phones tried: a Redmi Note 8 (AOSP Android 15) also runs its Ethernet client on the NCM `usb0` and restarts
  tethering in a loop; a Samsung S25 Edge names the interface `usb0` where tethering looks for `ncm0`.
- **Android does not finish the TCP checksum** of segments with data sent over RNDIS (offload left to hardware that
  is not there). On the USB interface the receive checksum check is off (`NETIF_SET_CHECKSUM_CTRL`); USB bulk
  transfers carry their own CRC.
- **Samsung S25 Edge:** RNDIS control works (INIT, MAC, filter) but no data passes either way; not solved.
- **Redmi Note 8 + MAVVision** (RootEncoder's RTSP server, 854x480 Baseline, 1 s GOP): DHCP in ~15 ms, first picture
  0.1–0.6 s after connecting, 31 fps, ~1–2 Mbit/s, no loss in 20 s. 854x480 = 1620 macroblocks, within the DSP's
  2400; 1280x720 is not.
- The RootEncoder server sends `Content-Base: rtsp://:0/`; a Content-Base without a host is ignored.
- It also repeats the SPS and PPS before each IDR with their start codes still inside the NALs. Annex B players forgive
  that; with NAL lengths, as the CIC's decoder gets them, it would be a broken NAL. `rtsp_client.c` strips them.

## Building for the CIC without Momentics

`cpl/tools/build_gcc14.sh` compiles CarPlay's five binaries, camera included, with the self-built GCC 14 SH-4 toolchain in
`~/toolchain-sh4-qnx` (result: `cpl/out/gcc14`). It needs the submodules (`git submodule update --init`) and makes no USB stick.

Checked 2026-12-22, off the car only: `libcicplay.so` imports nothing that the shipped 2026.12.16 build does not, and in the SH-4
emulator `CPPlugin.so` makes the shipped plugin's calls plus one, the handler of action 390 (the camera button). **Nothing built
with this toolchain has run on a CIC yet.**

First car test (2026-12-22, `cam1`): installed cleanly, but the CarPlay entry was gone after the restart. `CPPlugin.so` had been
linked with 128-byte segment alignment instead of the CIC's 4 KiB pages; most likely HmiMain could not load it. Fixed in `cam2`, and
the build now refuses such a file. The emulator does not notice this kind of error.

Second car test (`cam2`, Redmi Note 8): menu, button, RNDIS, DHCP and RTSP work, no packet lost, but the screen stayed black.
- The DSP's decoder (com/c64avc) has **CABAC only**; the phone sends Baseline, which is always CAVLC. It refused the PPS and
  then every picture. The camera has to send Main or High with CABAC, no B-frames. `cam3` says "Camera format not supported"
  at once. `make dsp_check && ./dsp_check recording.h264` runs that decoder on the Mac: try every new camera with it first.
- The stream broke at our first keepalive after 20 s: RootEncoder's server answers in the middle of the RTP. `cam3` sends a
  keepalive only if the server announced a session timeout.

`cpl/tools/make_test_stick.sh <unpacked cic_install release>` then makes two USB stick folders in `cpl/out`: `stick-recovery`
(removes CarPlay, no menu) and `stick-test` (the release's install menu with only the camera's files replaced; the CIC keeps its
settings, pairing and MFi identity). Installing, installing again, going back with the release's own stick, a flash that cannot
be written, the menu's uninstall and the recovery were run on the Mac in a fake CIC tree with the real scripts.

## Delay and frame rate, measured in the car (`cam3`, 2026-12-22)

CIC only: from the picture's arrival to the screen, median once the session has settled (more than 12 s in).

| Stream (MAVVision, Main) | Arrives | Shown | Conversion | CIC delay |
|---|---|---|---|---|
| 1280x480 | 15.2 /s | 15.2 /s | 4 ms | 89-93 ms |
| 1280x480 | 20.2 /s | 20.0 /s | 4 ms | 89 ms |
| 1280x480 | 24.4 /s | 23.8 /s | 4 ms | 85-87 ms |
| 1280x480 | 30.4 /s | 29.4 /s | 4 ms | 640-1245 ms |
| 854x480 | 15.2 /s | 15.2 /s | 23 ms | 93 ms |
| 854x480 | 30.4 /s | 15.6 /s | 23 ms | 320-1000 ms |
| 640x480 | 30.0 /s | 29.4 /s | 3 ms | 928 ms |

- Keep the camera below 30 /s (24 or 25). The decoder takes about 30 /s at every size, so a 30 /s stream never lets the queue drain.
- 854 wide converts six times slower than 640 or 1280. The reason is not known.
- The first seconds were late even at 24 /s: 700 ms, then 370-470 ms, about 90 ms after some 6 s. When the route opened,
  up to 29 pictures since the last IDR were given again (`mirror_replay()`), and the DSP takes them all before it decodes
  the first. `cam4` waits up to 1.2 s for the camera's next IDR instead (`cpl/src/cic/replay_wait.h`, `ipc/host/replay_test.c`);
  results in the car are below. Set the camera's IDR interval to 1 s: with rare IDRs the kept pictures are still given again.

### `cam4` in the car (2026-12-22), 1280x480 at 24 /s

| Bitrate on the wire | What the user saw | CIC delay | Why |
|---|---|---|---|
| 2.4 Mbps | smooth from start to end | 166 ms in the first pictures, then ~90 ms | the live IDR was waited for, nothing given again |
| 1.7 Mbps, first session after the restart | late at first, then smooth | up to 0.5 s, ~85 ms from 20 s on | pictures reached the CIC up to 6.5 s late and in bursts for ~16 s, no TCP loss; cause open |
| 10 Mbps | late all the time | 410-580 ms | the DSP decodes only 17 /s at this bitrate: the queue never drains and 5-8 pictures a second are dropped |

Keep the camera at 2-3 Mbps.

The late first session (15:04:29-15:04:40 by the CIC's clock), set beside the Redmi's log: two things ended just before the
queue drained at ~15:04:39, and the logs cannot tell which one mattered. MAVVision had been behind the Settings app (tethering
being switched on) and came back to the front at 15:04:37; the CIC's hard disk scan after its restart (MME, media store 1)
ended at 15:04:38-39. In `cam2` the pictures were on time 7 s before the scan ended, so the scan alone does not fit well.
Our own log writing is not the cause: it goes through a buffer and a writer thread. Test: MAVVision in front before IP Camera
is pressed, once right after a restart and once some minutes later; then the same with Settings in front.

Repeated with `cam4` (2026-12-22), MAVVision in front and tethering on for a while before IP Camera was pressed: two sessions at
1280x480, 24 /s, 2 Mbps, left with MENU and opened again in between, both smooth from start to end (user's report). This fits
the background explanation but does not prove it: the run with Settings in front has not been done.
Its log (`car-logs-cam4-b`, session 10): opened 105 s after the CIC started, as early as the late session (102 s), yet the
delay in the CIC was 88-95 ms once settled, 0 packets lost. The log no longer holds the hard disk scan's times.
