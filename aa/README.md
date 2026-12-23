# AAPlugin: Android Auto for BMW CIC HIGH

Native plugin that runs **wired Android Auto** on the screen of a BMW with a **CIC HIGH**
head unit (SH4, QNX 6.3.2). No extra hardware, no screen replacement: it uses the CIC's own
video DSP (TI DM642) to decode the picture, the car's audio path, the iDrive controller and
the steering-wheel buttons.

> [Versión en español](README.es.md)

## What you get

| | |
|---|---|
| **Video** | H.264 decoded on the CIC's DSP by our own decoder, straight to the display layer. **720p** on every supported DSP image, 25 fps with flow control. |
| **Audio** | AA music, navigation and assistant through the car speakers. Choose **AA Audio** (music over USB, on the CIC's music DSP) or **BT Audio** (music over the car's Bluetooth). |
| **Microphone** | Car microphone streamed to the phone: Google Assistant, voice search, replies. |
| **iDrive** | Rotary, push, 4 directions, BACK. **MENU** → AA Home, **NAV** → Maps, **MEDIA** → media, **TEL** → phone, **OPTION** → plugin page (AA keeps running). |
| **Steering wheel** | Voice button starts the Assistant; skip keys and F-series scroll wheel change tracks. |
| **Reverse / PDC** | AA steps aside for the camera and PDC view and comes back by itself. |
| **GPS** | The CIC's dead-reckoning position is sent to the phone (tunnels, parking garages). |
| **Autoconnect** | Optional: AA starts by itself when the phone is plugged in. |
| **Language** | The plugin page follows the CIC language (EN, ES, DE, FR, IT, NL, PT, PL). |
| **Recovery** | Broken sessions reconnect by themselves; USB and DSP hangs are recovered without a CIC restart. |

Phone calls go through the car's Bluetooth (HFP), as usual.

## Compatibility

**CIC HIGH only.** NBT, NBT EVO, CIC MID and CCC are not supported.

The plugin needs two things to match your car: the **HmiMain build** (the CIC's HMI
software) and the **DSP image**. The installer checks both and touches nothing if they are
unknown. Both are written to `AAINSTALL.TXT` and `AASETTINGS.TXT` on the install stick.

Legend: ✅ confirmed in a car with Android Auto · 🟢 supported, waiting for a first AA report · 🧪 experimental

### HmiMain builds

| HmiMain build | CIC software | Confirmed in | Status |
|---|---|---|---|
| B1107-501-1123L Build 32 (9283417A) | C1A | E81, E82, E90, E91, E92 (incl. Japan), E93 | ✅ |
| B1107-501-1121A Build 11 | C1A | E60, E61, E70, E71 | ✅ |
| B1107-501-1123S Build 46 (Rev 76617) | C1A | F07, F25, F30 | ✅ |
| B1107-501-1123B Build 14 | C1A | F10, F11 | ✅ |
| B1103-500-1048A Build 43 | C16A | E9x LCI | ✅ |
| B1009-500-1019C Build 91 | C13 | E90 LCI | ✅ |
| B1003-500-0947B Build 51 | C10 | E90 LCI | ✅ |
| B1107-501-1123Q Build 41 (Rev 71363) | C1A | | 🟢 |
| B1107-501-1123I Build 23 | C1A | | 🟢 |
| B1107-501-1123C Build 15 | C1A, Japan | | 🟢 |
| B1103-500-1049A Build 44 | C16A | | 🟢 |
| B1009-500-1023AJ Build 100 | | | 🟢 |
| B1009-500-1023B Build 103 | | | 🟢 |
| B1009-500-1023BJ Build 106 | | | 🟢 |
| B1009-500-1023C Build 107 | | | 🟢 |
| B1203-490-1135A Build 68 | China | | 🟢 |
| B1203-490-1143A Build 72 | E89 China | | 🟢 |
| B1203-490-1215A Build 105 | F-series China | | 🟢 |
| L5 B1107-501-1121A | Rolls-Royce | | 🟢 |
| L5 B1203-490-1207A Build 77 | Rolls-Royce China | | 🟢 |
| B0909-500-0920E Build 84 | 2009 | | 🧪 |

Your build is not listed? Open a **New HmiMain / DSP support** issue: the installer can copy
what is needed to the stick (see [Adding support for your car](#adding-support-for-your-car)).

### DSP images

| DSP image (bytes) | Found on | Video | Status |
|---|---|---|---|
| 2363004 | C1A | 720p | ✅ |
| 2356132 | C13 | 720p | ✅ |
| 2362340 | 1023C | 720p | 🟢 |
| 2362232 | 1023B | 720p | 🟢 |
| 2026684 | C10 0947B, 0920E | 720p | ✅ |

The original DSP image in flash is never modified: the patched copy is built **in the car**
from your own image and swapped in RAM only. Every CIC restart starts from the original.

## Installation

1. Download `AAPlugin-<version>.zip` from [Releases](../../releases).
2. Extract it to the **root** of a FAT32 USB stick (`copie_scr.sh`, `AAP/`, `AAHU.CRT`, `AAHU.KEY`).
3. Start the car and wait until the CIC has **fully started**.
4. Plug in the stick. The CIC shows the installer's progress on screen.
5. Leave the stick in until the CIC **restarts by itself** (only when something changed).
6. Unplug the stick and plug in your phone.

The installer only copies what changed, keeps a backup of everything it replaces and
restores it if anything goes wrong. It writes its report to `AAINSTALL.TXT` and the
settings it found to `AASETTINGS.TXT`.

**Requirement:** the CIC coding `REMOTE_HMI` must be `aktiv`, otherwise the CIC does not
list plugins in the Multimedia menu.

**To update:** do the same with the new version.

**To uninstall:** extract `AAPlugin-Uninstaller-<version>.zip` to an otherwise empty FAT32
stick and plug it in once the CIC has fully started. It copies the plugin logs to the stick,
removes the plugin from the flash and the HDD (with its settings and certificate) and
restarts the CIC. Nothing else on the CIC is touched. Report: `AAUNINSTALL.TXT`.

What is installed:

| Where | What |
|---|---|
| Flash `/mnt/EFS_RO/Hmi/data/ro/Plugins/AAP/` | `AAPlugin.so` (6 KB loader), `AAPlugin.xml`, `AAPlugin.manifest` |
| HDD `/mnt/hbdebug/aap/` | `libaahmi.so`, `libcicaa.so`, `cicaalive`, `aadsp`, `dspload`, certificate, patched DSP image, settings |

## Using it

**Multimedia → Android Auto** opens the plugin page:

* **Connect / Disconnect**: start or stop Android Auto. AA comes up a few seconds after the
  phone is plugged in.
* **AA Audio / BT Audio**: music over USB through the CIC's music DSP, or over Bluetooth.
* **Autoconnect**: AA starts by itself once the CIC has finished loading and the phone is
  plugged in.
* **Logs**: off by default. With logs on, files are kept on the CIC and moved to the stick
  (`AALOGS/1`, `AALOGS/2`, …) the next time the install stick is plugged in.

Leaving AA (MENU, a car button, the AA exit icon) only hides the picture: the session keeps
running and comes back at once.

## Settings (optional)

Put the file in the root of the install stick: the installer copies it to the CIC (no
restart, used from the next AA start). Remove the file from the stick, or write `default`
as its first word, to go back to the built-in value.

| File | Content | Default |
|---|---|---|
| `maxfps.txt` | video pace in fps (`0` = no pacing) | `25` |
| `keymap.txt` | lines `cic_key android_key` | built-in map |
| `video.txt` | `margin_w margin_h [dpi]` asked from the phone | built-in |
| `driver.txt` | `right` for right-hand drive | `left` |
| `gps.txt` | `off`: the phone uses its own GPS | on |
| `connector.txt` | MOST connector id for the menu entry (`0` or `124`) | detected |

## Reporting a problem

Use the issue templates: they ask for exactly what is needed.

1. Turn **Logs** on in the plugin page and reproduce the problem.
2. Plug in the install stick: logs are moved to `AALOGS/`.
3. Attach `AAINSTALL.TXT`, `AASETTINGS.TXT` and the newest `AALOGS/<n>` folder (zip them).

## Adding support for your car

If the installer says the HmiMain build or DSP image is unknown:

* **DSP image:** the installer copies your image to `AADUMP/` on the stick by itself.
* **HmiMain:** create an empty file `AAP/dumpflash` on the stick; the installer copies the
  CIC flash to `AADUMP/fs0.img` (takes a few minutes, progress on screen). Remove the file
  afterwards.

Open a **New HmiMain / DSP support** issue and share the `AADUMP` files (cloud link).
Developers: `tools/hmi_profile.py` builds a profile from that dump; see
[docs/ARQUITECTURA.md](docs/ARQUITECTURA.md).

## Building

Needs **QNX Momentics 6.3.x** (SDK + GPL components with the SH target, own license, not
distributed here) and Python 3.8+. mbed TLS 3.6.7 is a submodule.

```bash
git clone --recursive https://github.com/josemalm32/bmw-cic-androidauto.git
cd bmw-cic-androidauto
python tools/build.py
```

| Variable | Default |
|---|---|
| `QNX_HOST` | `C:/QNX630/host/win32/x86` |
| `QNX_TARGET` | `C:/QNX630/target/qnx6` |
| `MBEDTLS_DIR` | `third_party/mbedtls` |

Output: `out/usb/` (stick content) and `out/AAPlugin-<version>.zip`. A head-unit
certificate in `certs/` (`*.crt` + `*.key`, git-ignored) is added to the stick as
`AAHU.CRT` / `AAHU.KEY`. `python tools/build_uninstaller.py` (after a build) makes
`out/AAPlugin-Uninstaller-<version>.zip`.
The car's libraries are not needed: link stubs are generated from `tools/`.

## Layout

```
src/plugin/        HMI plugin: flash loader (loader.cpp) + libaahmi.so (UI, keys, display, audio routing, profiles)
src/libcicaa/      Android Auto protocol: USB/AOA, TLS, channels
src/cicaalive/     feeds the DSP: video pacing, L1 display, AAC clock
src/c64avc/        H.264 decoder for the DM642 (CAVLC + CABAC)
src/aadsp/         AA Audio on the CIC's music DSP
src/dspload/       DSP image patch, link and reboot
installer/         installer and uninstaller scripts
tools/             build, profile generator, tests
docs/              internals (Spanish)
```

## Credits

* [bmw-cic-mmi](https://github.com/wdijahah/bmw-cic-mmi) (CarPlay port): DSP decoder base,
  L1 display route, camera guard, iDrive and scroll-wheel keys, USB recovery, HmiMain
  profiles and DSP images.
* Everyone who contributed code, translations, profiles, logs and car tests: see the
  release notes.

## License

[PolyForm Noncommercial 1.0.0](LICENSE.md): free to use, study, modify and share for any
**noncommercial** purpose. Selling it, selling it pre-installed, or including it in a paid
product or service requires written permission from
[josemalm32](https://github.com/josemalm32). See [NOTICE.md](NOTICE.md) (includes mbed TLS,
Apache-2.0).

## Disclaimer

Not affiliated with BMW or Google. It installs a plugin in the CIC flash and uses internal
CIC functions. Use at your own risk and never operate the screen while driving.
