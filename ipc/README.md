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
./ipc_bench sock rtsp://192.168.2.112:8554/live 20 out.h264   # same client over the Mac's own network
```

It prints DHCP, the RTSP exchange, frames per second and loss, then checks the stream against the CIC's DSP limits
(`cpl/src/cic/video_dsp.c`). The HoRNDIS kext, if installed, holds the phone's interface: unload it first
(`sudo kextunload -b com.joshuawise.kexts.HoRNDIS`; it loads again when the phone is plugged in again).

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
