# Android screen on the CIC

`cpl/src/cic/adb.c` (ADB host), `android_mirror.c` (scrcpy 5.1 client), `usb_adb_qnx.c` (io-usb) and the Android session in
`cicplay.c`. The picture takes the screen mirroring stream's way to the DSP; the sound is AAC-LC, which the DRA300 decodes.

`host/` runs that same code on a Mac (`brew install libusb mbedtls@3`) against a real phone:

```
make cic_bench
python3 -I fake_adbd.py 15555 <adb serial> new &
MIRROR_TCP=15555 ./cic_bench scrcpy-server-v5.1 15 out
```

`fake_adbd.py` plays the phone's side of ADB, checks our RSA key and signature, and passes the streams on through the Mac's
adb server. Modes: `new`, `deny`, `mute`, `drop`. `cic_bench` has the CIC's USB code over a fake io-usb; `mirror_bench` talks to
the phone itself with libusb (only with the Mac's adb server stopped).

Stick: `cpl/tools/build_gcc14.sh "$PWD/cpl/out/gcc14-android"`, then `SCRCPY_SERVER=... cpl/tools/make_test_stick.sh <release>`.

## Measured on a Redmi Note 8 (Android 15), 2026-12-22, on the Mac

- 1280x480, H.264 Main with CABAC, 2 Mbit/s: every picture decoded by the CIC's decoder; 14 to 22 pictures/s, only when the
  screen changes. First picture 1.2 to 1.7 s after the connection. The phone may be asleep.
- Sound 48 kHz stereo; a 440 Hz tone comes through whole. The phone's volume for it starts at 8 of 25, 33 dB down, and the
  volume keys reach it only while something plays (`volume_up`).
- Not tried: phones other than those two, `display=phone`, `audio=0`.

## In the car, 2026-12-22 (`android1`)

Picture, sound, controller and the wheel's skip keys work; the key takes 10.4 s to make on the CIC. Found there and fixed since:

- With the phone locked, Android turned the car's display off 10 s after the last key: black, the sound went on (`keep_active`).
- YouTube turned the display to 480x1280 on BACK, which the DSP cannot decode, and the session ended (`capture_orientation=@0`
  and `keep_landscape`). Reproduced on the bench with `wm user-rotation`, not with YouTube itself.
- The keyboard opened on the phone's screen (`display_ime_policy=local`).

## The cursor and the dark phone (`android3`)

Tried in the car with both phones: the cursor and its speed, the panel going dark and coming back, the Redmi's picture while locked.

- The cursor is a mouse of scrcpy's (UHID) that Android 15 ties to the car's display; the phone draws it. The controller pushed
  sideways moves it, faster the longer it is held; pressing clicks, turning scrolls. After 20 s unused it goes, turning and pressing
  are TAB and OK again, and the next one starts in the middle. Before Android 15 sideways stays the arrow keys.
- A Samsung (S25 Edge, Android 17) stops drawing the car's display when the phone is locked, so 5 s after the first picture only the
  phone's own panel is switched off; it stays awake and unlocked. scrcpy's cleanup process brings the panel and the stay-awake
  setting back, also when the connection is cut (1.5 s). It deletes the file it was started from, hence the copy.
- Seen on that phone: typing on its keyboard, scrolling, a window's full screen and close buttons, a video with the panel off.
