# bmw-cic-mmi: CarPlay, Android Auto and an Android phone's screen for the BMW CIC head unit

A fork of [wdijahah/bmw-cic-mmi](https://github.com/wdijahah/bmw-cic-mmi) that adds **Android Screen**: an Android phone's
screen, sound and iDrive control over USB, with [scrcpy](https://github.com/Genymobile/scrcpy). One USB stick installs all three.

## What this fork's releases install

| Feature                          | In the [releases](https://github.com/devararendy/bmw-cic-mmi/releases) | Needs |
| -------------------------------- | --- | --- |
| Apple CarPlay                    | Yes | Your own [MFi files](FAQ.md#where-do-i-get-the-carplay-mfi-files) |
| Android screen (**experimental**) | Yes | USB debugging on the phone; no certificate |
| Android Auto                     | Yes, from 2026.12.23: 1.1.3 with fixes ([`aa/`](aa/CHANGELOG.md)) | `AAHU.CRT` and `AAHU.KEY`, not included: copy them from the install zip of [its own project](https://github.com/josemalm32/bmw-cic-androidauto/releases) to the root of the stick |

**The Android screen is not Android Auto.** It shows the phone's own apps on the CIC, under **Android Screen**
in Multimedia. CarPlay's plugin runs it, so both are installed and removed together (up to release 2026.12.16-scrcpy1 it was
a button on the CarPlay page). It has been tried in
one car, with two phones. How to use it: [Android screen](cpl/README.md#android-screen-cplsetandroidtxt).

## What is in this repository

Two plugins for the BMW CIC HIGH head unit, each installed by its own USB stick or both from one stick with an
on-screen menu, and the libraries they share.
Each plugin's README says how to build it.

> [!IMPORTANT]
> **Before opening an issue, read the [FAQ](FAQ.md).**

| Path                                  | What                                                    |
| ------------------------------------- | ------------------------------------------------------- |
| [`aa/`](aa/README.md)                 | AAPlugin: Android Auto                                  |
| [`cpl/`](cpl/README.md)               | CPPlugin: Apple CarPlay and the Android screen          |
| [`scrcpy/`](scrcpy/README.md)         | Test bench and measurements for the Android screen      |
| [`com/c64avc/`](com/c64avc/README.md) | H.264 High-profile decoder blob for the CIC's DM642 DSP |
| `com/wireless/realtek/`               | Realtek's RTL8821CU Wi-Fi and Bluetooth firmware        |
| [`com/instmenu/`](com/instmenu/README.md) | One stick for both plugins, chosen with the iDrive knob |

Clone with `--recurse-submodules` (or run `git submodule update --init --recursive` after a plain clone).

## Required CIC coding

Code the CIC, then the Combox or MULF2 if the car has one (e.g. with NCS Expert on E-series or E-Sys on F-series), and
restart the CIC:

| Component             | Field           | Set to                                                                 |
| --------------------- | --------------- | ---------------------------------------------------------------------- |
| CIC (`CIC`/`HU_CIC`)  | `REMOTE_HMI`    | `aktiv`                                                                |
| CIC                   | `SVS`           | `aktiv`                                                                |
| CIC                   | `MIC_OVER_MOST` | `aktiv` (`nicht_aktiv` if the microphone is wired directly to the CIC) |
| Combox                | `BT_EIN_AUS`    | `aktiv`                                                                |
| MULF2 High, no TCU    | `MIC_SOURCE`    | `mic_from_wire` (not confirmed on a car yet)                           |
| MULF2 High with a TCU | `MIC_SOURCE`    | `mic_from_most_or_no_mic` (not confirmed on a car yet)                 |
| MULF2 basic           | nothing to code |                                                                        |
| TCU                   | nothing to code |                                                                        |

Without `REMOTE_HMI` the plugins do not appear in Multimedia. The other fields are for voice/call audio and the
microphone: [Troubleshoot CarPlay](cpl/README.md#troubleshooting).

Licences are per directory: `aa/LICENSE.md`, `cpl/LICENSE`, `com/c64avc/LICENSE`, `com/instmenu/LICENSE.md`,
`com/wireless/realtek/LICENCE.rtlwifi-firmware.txt`; `NOTICE` lists the third-party components.
