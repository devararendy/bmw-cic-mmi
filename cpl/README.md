# cpl: CarPlay for the BMW CIC

CPPlugin and libcicplay: wired and wireless Apple CarPlay on the CIC HIGH head unit (QNX 6.3.2, SH4), with its
installer and the stick's settings. It is installed by its own USB stick and leaves Android Auto (`../aa/`) alone.

## Getting the sources

```
git clone --recurse-submodules <this repo>      # or, after a plain clone: git submodule update --init --recursive
```

The build uses mbed TLS from `aa/third_party/mbedtls`, FAAD2, lwIP and Monocypher from `cpl/third_party/` (all git
submodules), the c64avc decoder from `com/c64avc/` and the RTL8821CU firmware from `com/wireless/realtek/`.

## What you need

- **QNX Momentics 6.3.0 SP3**, its SH4 GNU tools (`ntosh-gcc-3.3.5` ...): `QNX_HOST` / `QNX_TARGET` point at it.
- **TI C6000 code generation tools 7.4.24** (the last release for the plain C64x): `TI_CGT` points at it.
- Python 3.9+, and Pillow for `cpl/tools/make_oem_icon.py`.
- An **MFi identity** (`certificate.p7b`, `identity.pk8`) in a directory of your own, outside the repo: `MFI_DIR`.
  Without it the stick is built without `MFI/`.

## Building the stick

From the repository's root:

```bash
python3 cpl/tools/make_oem_icon.py --out /path/to/icons      # once: the CarPlay OEM exit icons
QNX_HOST=... QNX_TARGET=... TI_CGT=... DSP_BUILD=/path/to/dsp-build \
MFI_DIR=/path/to/mfi ICONS_DIR=/path/to/icons \
    python3 cpl/tools/build.py --out /path/to/out
```

The stick is `out/usb/` (copy its contents to the root of a FAT32 stick); `out/cic_cpl-<version>.zip` is the same
without the MFi identity, and `out/cic_cpl-recovery.zip` is a stick that uninstalls CarPlay. `--no-blob` builds
without the DSP decoder blobs (the TI tools are then not needed).

## Supported HmiMain builds

| HmiMain build                             | Date       | DSP image | Status |
| ----------------------------------------- | ---------- | --------- | ------ |
| `CIC_L6_Release B0903-500-0846A` Build 43 | 2008/11/10 | 2021600   | ❌     |
| `CIC_L6_Release B1003-500-0947B` Build 51 | 2009/11/13 | 2026684   | 🟡     |
| `CIC_L6_1009 B1009-500-1019C` Build 91    | 2010/05/06 | 2356132   | ✅     |
| `CIC_L6_1009 B1009-500-1023AJ` Build 100  | 2010/06/09 | 2356132   | 🟡     |
| `CIC_L6_1009 B1009-500-1023B` Build 103   | 2010/06/14 | 2362232   | 🟡     |
| `CIC_L6_1009 B1009-500-1023BJ` Build 106  | 2010/07/01 | 2356132   | 🟡     |
| `CIC_L6_1009 B1009-500-1023C` Build 107   | 2010/07/01 | 2362340   | 🟡     |
| `CIC_L6_1103 B1103-500-1048A` Build 43    | 2010/11/26 | 2363004   | ✅     |
| `CIC_L6_1103 B1103-500-1049A` Build 44    | 2010/12/03 | 2363004   | 🟡     |
| `CIC_L6_1107 B1107-501-1121A` Build 11    | 2011/05/20 | 2363004   | ✅     |
| `CIC_L6_1107 B1107-501-1123B` Build 14    | 2011/06/06 | 2363004   | ✅     |
| `CIC_L6_1107 B1107-501-1123C` Build 15    | 2011/07/12 | 2363004   | 🟡     |
| `CIC_L6_1107 B1107-501-1123I` Build 23    | 2011/08/31 | 2363004   | 🟡     |
| `CIC_L6_1107 B1107-501-1123L` Build 32    | 2011/10/21 | 2363004   | 🟡     |
| `CIC_L6_1107 B1107-501-1123Q` Build 41    | 2012/01/12 | 2363004   | 🟡     |
| `CIC_L6_1107 B1107-501-1123S` Build 46    | 2012/04/05 | 2363004   | ✅     |
| `CIC_L6_1203 B1203-490-1135A` Build 68    | 2011/08/31 | 2363004   | 🟡     |
| `CIC_L6_1203 B1203-490-1143A` Build 72    | 2011/10/21 | 2363004   | 🟡     |
| `CIC_L6_1203 B1203-490-1215A` Build 105   | 2012/04/05 | 2363004   | 🟡     |
| `CIC_L5_1107 B1107-501-1121A` Build 12    | 2011/05/20 | 2363004   | 🟡     |
| `CIC_L5_1203 B1203-490-1207A` Build 77    | 2012/02/09 | 2363004   | 🟡     |

✅ supported, tested in a car · 🟡 supported, not tested in a car · ❌ not supported: update the CIC's software to a
supported build first

If your HmiMain or DSP image is not listed:

1. Plug the install stick (`com/instmenu`) into the running CIC and choose **Extract FS0** (on the main menu when
   the HmiMain build is not supported, else under **Config**). It changes nothing on the CIC and writes
   `CICVER/fs0.img` (raw copy of `/dev/fs0`) and the CIC's version files to `CICVER/` on the stick.
2. On a PC, extract `HmiMain` and `dvd_dm642.bin` from the dump:

   ```bash
   python3 cpl/tools/extract_fs0.py CICVER/fs0.img
   ```

3. Open an issue with `HmiMain`, `dvd_dm642.bin`, `CICVER/L6Version.txt`, `INSTMENU.TXT`, and your `plugin.log`. Do not share `fs0.img` itself:
   it contains private vehicle and owner data.

## Wireless

Wireless CarPlay needs a USB Wi-Fi + Bluetooth dongle with the Realtek **RTL8821CU** chip. Tested: TP-Link Archer
T2UB Nano. Other RTL8821CU Wi-Fi + Bluetooth dongles should work but are untested. Dongles with other Realtek chips
(RTL8811CU, RTL8812BU, RTL8188 and so on) are not supported.

## Button remapping (`CPLSET/buttons.txt`)

See [`CPLSET/buttons.txt`](stick/CPLSET/buttons.txt) on the USB stick. Defaults:

- **iDrive controller** (active while CarPlay is on screen and not under camera/PDC): `menu` (default `home`), `option` (`cic_home`), `media` / `cd` (`now_playing`), `radio` (`stock`), `tel` (`phone`), `nav` (`maps`), `back` (`back`), `knob` (turned: `knob`), `knob_press` (`select`), `tilt_up` / `tilt_down` / `tilt_left` / `tilt_right` (`pan`).
- **Steering wheel / center stack**: `mfl_voice` / `ptt` (`siri`), `mfl_tel` (`call`), `mfl_skip` (`skip`), `panel_skip` (`skip`), and on F-series wheels `mfl_wheel` / `wheel` (scroll wheel turned: `skip`, one track a flick), `mfl_wheel_press` / `wheel_press` (short push: `play_pause`), `mfl_wheel_hold` / `wheel_hold` (held 0.7 s or longer, sent on the release: `stock`, nothing).
- **Two-way inputs** (`mfl_skip`, `panel_skip`, `mfl_wheel`, `knob`) take `skip`, `knob` (CarPlay's knob, to scroll through lists and icons) or `stock`. `mfl_wheel_inverted=1` (default `0`) turns the scroll wheel the other way round (`skip`: up = next, down = previous; `knob`: the knob turns the other way); `mfl_wheel_up` / `mfl_wheel_down` set on their own are not swapped. Each direction can also have a single action of its own: `mfl_skip_next`, `mfl_skip_prev`, `panel_skip_next`, `panel_skip_prev`, `mfl_wheel_up`, `mfl_wheel_down`, `knob_left`, `knob_right`.
- **Single actions**: `stock` (pass through to CIC; nothing at all for `back`, `knob`, `knob_press`, `tilt_*`, `mfl_wheel_hold` and for one direction of an input CarPlay uses), `home`, `back`, `select` (the knob's push), `knob_left` / `knob_right` (one step), `pan` (`tilt_*` only), `cic_home` (leave CarPlay to CIC Main Menu), `maps`, `now_playing`, `phone`, `music`, `siri`, `play_pause`, `play`, `pause`, `next`, `prev`, `call` (answer/end active call even when hidden, else CarPlay Phone), `call_only` (answer/end calls, else stock CIC), `call_accept`, `call_end`, `mute`.

The skip keys and the scroll wheel are CarPlay's alone while it can act on their actions (the car does not react to them then), and the car's otherwise: `skip` and the other media actions need CarPlay audio to be the source, `knob` and most others need CarPlay on screen.

The scroll wheel as the iDrive knob: `mfl_wheel=knob`, `mfl_wheel_press=select`, `mfl_wheel_hold=back`.

If `CHmiApplicationManager` cannot be resolved at runtime, `menu` and any `cic_home` binding stay stock CIC so you cannot be stranded without a CIC Main Menu button.

## Android screen (`CPLSET/android.txt`)

Experimental; tried in one car (E84) with a Redmi Note 8 (Android 15) and a Galaxy S25 Edge (Android 17). The Multimedia entry **Android Screen** shows an Android phone's screen with its
sound, over the glovebox USB port, and the iDrive controller operates it. The phone runs the server part of
[scrcpy](https://github.com/Genymobile/scrcpy) 5.1 (`CPL/scrcpy-server` on the stick); nothing is installed on it. It needs
Android 11 or later for the sound, 10 or later for the car's own display.

- On the phone: turn on **USB debugging** (developer options). The first time it asks whether to allow this computer: tick
  "Always allow" and accept. That gives the CIC full access over USB to this phone, so use your own.
- Knob: turn = next / previous item, press = select. Push sideways = a cursor (Android 15 or later, else arrow keys): while it is
  shown, press = click and turn = scroll; it goes after 20 s unused. BACK = back, MENU = the phone's home,
  OPTION = leave to the CIC, skip and play/pause keys = media keys. MEDIA, TEL, NAV and the voice key stay the CIC's.
- `android.txt` has the settings (size of text, frame rate, the phone's own screen instead, an app to open).
- The phone's own screen goes dark after 5 s while the phone stays awake and **unlocked** (`phone_screen_off=0` leaves it on). Do not
  lock it with its power button: some phones (Samsung) then stop the picture.
- The loudness is set in the car. The phone's volume for this connection is turned up once something plays; its loudspeaker's is not touched.
- CarPlay, Android Screen and Android Auto cannot run at the same time: press Disconnect before changing over. Connect says so otherwise.
- The phone's keyboard opens on the car's display. The display stays 1280x480: upright apps get a part of it. The phone may be
  locked, its session keeps the car's display on.
- Protected video (Netflix and others) stays black. **Do not watch video or operate apps while driving.**

The entry is a plugin of its own, `CPAndroid.so` (5 KB of flash, `Plugins/CPA`), with only the page, its two buttons and its
keys. The session runs in CarPlay's `libcicplay.so`, which `CPPlugin.so` loads for it (`src/plugin/cpl_android_api.h`), so
CarPlay has to be installed; its MFi identity does not. Disconnect on either page ends the running session. Without a
press of Connect no session code runs. It is removed with CarPlay by this fork's menu and recovery stick; after upstream's
uninstaller the entry stays, without a function, until one of those is used. Test: `python3 tests/android_entry/run.py`.

## Languages

The CarPlay page follows the language set on the CIC: the button labels, the settings line under them and the status
line are shown in English, German, French, Italian, Spanish, Dutch, Portuguese or Polish (any other language: English).
CPPlugin.so reads the CIC's RHMI data model `mmi.language` the same way it reads `vehicle.location`, so no HmiMain
addresses are involved and every supported build gets it; a language change shows up while the page is open. Texts go
to the CIC as UTF-16, so accents and Polish letters come out right.

The English texts are in `src/cic/cpl_messages.h`, their translations in `src/cic/cpl_i18n.h`. CPPlugin.so (NOR flash)
holds only the button labels and the settings words; every other text is translated by libcicplay.so, so a status
shown before libcicplay.so is loaded (for example "Corrupt Install") stays English. `plugin.log` is always English and
records the CIC's language number (`mmi.language=`).

## Android Auto on the same CIC

CarPlay (or the Android screen) and Android Auto (`../aa/`, 1.1.3, on the same install stick or on its own) can be used
one after the other without a CIC reboot. In the car (E84, HmiMain 9283417A, 2026-12-23): both install from one stick, and
the Android screen has its picture before and after an Android Auto session. The sound hand-back below works
there too (`tests/aux_handback`). Only CarPlay does anything for this. Each plugin links its own patched DSP image over
the car's `dvd_dm642.bin` (a link in RAM, `dspload on`), and both hook the same steering-wheel keys.

- **DSP image.** CarPlay's `dspload on` removes Android Auto's link before it links its own image (the DSP is then
  rebooted, as in the first session of a boot). When Android Auto is installed (`/mnt/hbdebug/aap/dvd_dm642_aa.bin`
  exists), every CarPlay session removes its own link when it ends (`dspload release`, no DSP reboot), because
  Android Auto's `dspload on` links only over the stock image. So with both installed, each CarPlay session starts
  with a DSP reboot; with CarPlay alone the link stays for the whole boot, as before.
  An install or update of CarPlay takes Android Auto's link away first, or its image would pass for the car's own.
- **Screen.** Both wrap HmiMain's import of `lmgrShowDisplayables` (`src/cic/l1_layer.c`, `../aa/src/plugin/l1/`).
  Android Auto takes it only while it holds the client's own function, and keeps it until the CIC restarts. So with
  Android Auto installed CarPlay takes its hook out after each session, and goes in front of Android Auto's when it
  finds that one there. Without this, whichever plugin came second had no picture until the next CIC restart.
- **Steering-wheel keys.** CarPlay hooks its keys when a session starts and gives them back when it ends; Android
  Auto hooks the skip keys and the voice key at its first Connect of a boot and keeps them. A CarPlay session that
  finds Android Auto's hook goes in front of it: what CarPlay does not take goes on to Android Auto's hook (which
  gives it to the CIC), and at the end of the session the key goes back to Android Auto's hook. For the voice key
  CarPlay needs the CIC's own handler, which it remembers in `/mnt/hbdebug/cpl/ptt_stock.bin`: CPPlugin.so reads it
  when it is loaded at boot (before Android Auto's autoconnect can hook the key) and any session that finds it free
  writes it too.
- **Sound.** Both play music through AuxIn (0x80) by renaming its input `AUX1` to `DEC2` in the CIC's audio process.
  Android Auto (AA Audio) looks for `AUX1` and knows only its own state file. So with Android Auto installed CarPlay runs
  `auxsrc aux1` once its session and display are over (`aux_back()`); with the name left at `DEC2`, Android Auto fell back
  to the decoder of the CIC's own HDD player. In **BT Audio**, Android Auto's default, its music comes over Bluetooth, is
  heard only while Bluetooth is the CIC's source, and the skip keys are not sent to the phone.
- **Video and the stop file.** CarPlay has its own ring `/cpl_live` and stop file `/dev/shmem/cpl.live.stop`; Android
  Auto's `/cicaa_live` is only looked at. CarPlay does not start its `cicaalive` or relink the DSP while Android Auto's
  `cicaalive` reads `/cicaa_live`.

`../aa/` is release 1.1.3 plus three fixes from upstream's coming 1.1.4 (a9d7da9, bae0790, 1ded1d1): the empty, black
"Auto" page after a session, MENU during the PDC view, and a start during it. They are all in `libaahmi.so`, which
`tools/build_gcc14.sh` builds; the rest on the stick is the release's own.

Known limitations:

- Connect is refused with a text while the other one's `cicaalive` runs (`tests/one_session`; both ways in the car,
  2026-12-23). Android Auto does not see a CarPlay session without a picture yet (e.g. one still connecting): it
  would find CarPlay's DSP link and the video route in use. End the CarPlay session first (Disconnect, or
  the phone gone). The same goes for the Android screen: Android Auto resets the DSP under it.
- If Android Auto's first Connect of a boot falls inside a CarPlay session, Android Auto has no steering-wheel keys
  until the next CIC reboot (it tries to hook them only once).
- The voice key goes to Siri while Android Auto's hook is in the entry only if the CIC's handler is remembered
  (normally from the boot itself, see above; `plugin.log`: `voice key: HmiMain's handler remembered`). If it is not,
  the voice key starts BMW voice control during CarPlay in that boot. The skip keys do not need this.

## Troubleshooting

- **No call or Siri audio (voice connection refused):** Create an empty file named `nosvs.on` inside `CPLSET/` on the USB stick
  and reinstall.

## Licence

GPL-3.0 (`LICENSE`), except `src/dsp/` (cicaalive and dspload, AAPlugin's code with our changes: PolyForm
Noncommercial 1.0.0, `src/dsp/LICENSE.md`). The third-party components are in `../NOTICE`.

## References

- [DiPlay](https://github.com/shihabal3amri/DiPlay) (GPL-3.0): CarPlay for BYD Android head units. The AirPlay
  pairing (`src/airplay/ap_pairing.c`, `ap_crypto.c`), the timing channel (`ap_ntp.c`), the audio streams
  (`ap_audio.c`), the receiver identity (`ap_identity.c`) and the local MFi authentication (`src/mfi/mfi_local.c`)
  follow its implementation.
