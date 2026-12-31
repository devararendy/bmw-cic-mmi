# bmw-cic-mmi: CarPlay, Android Auto and an Android phone's screen for the BMW CIC

Apple CarPlay, Android Auto and **Android Screen** on the original BMW CIC HIGH head unit: its own screen, iDrive
controller, steering-wheel keys and loudspeakers, with no extra screen or video interface. One USB stick installs all three.

![CD/Multimedia menu of the CIC with Apple CarPlay, Android Screen and Android Auto](docs/images/multimedia-menu.jpg)

This is a fork of [wdijahah/bmw-cic-mmi](https://github.com/wdijahah/bmw-cic-mmi) (CarPlay), with Android Auto from
[josemalm32/bmw-cic-androidauto](https://github.com/josemalm32/bmw-cic-androidauto). It adds Android Screen, built on
[scrcpy](https://github.com/Genymobile/scrcpy), and makes the three work one after the other without restarting the CIC.

**[Download the latest release](https://github.com/devararendy/bmw-cic-mmi/releases/latest)** ·
[Install](#install) · [Required coding](#required-cic-coding) · [FAQ](FAQ.md)

> [!WARNING]
> Do not watch video or operate apps while driving. You install this at your own risk.

## Features

| | Apple CarPlay | Android Screen | Android Auto |
| --- | --- | --- | --- |
| Shows | CarPlay | The phone's own apps, on a display of their own | Android Auto |
| Connection | USB, or wireless with an [RTL8821CU dongle](cpl/README.md#wireless) | USB | USB |
| Needs | Your own [MFi files](FAQ.md#where-do-i-get-the-carplay-mfi-files) | USB debugging on the phone; no certificate | `AAHU.CRT` and `AAHU.KEY` ([where from](#install)) |
| Sound in the car | Yes | Yes, Android 11 or later | Yes, with **AA Audio** chosen |
| iDrive controller | Yes | Yes, with a mouse cursor on Android 15 or later | Yes |
| Details | [`cpl/`](cpl/README.md) | [Android screen](cpl/README.md#android-screen-cplsetandroidtxt) | [`aa/`](aa/README.md) |

Only one runs at a time: press **Disconnect** before changing to another. Connect tells you if one is still running.

### Android Screen

Android apps on the CIC, not only those made for cars. On a Samsung with DeX it looks like a small desktop. Nothing is
installed on the phone.

![Android Screen: the desktop of a Galaxy S25 Edge on the CIC, with the cursor](docs/images/android-screen-desktop.jpg)

| Browser | YouTube |
| --- | --- |
| ![Chrome on the CIC](docs/images/android-screen-browser.jpg) | ![YouTube on the CIC](docs/images/android-screen-youtube.jpg) |

- **Cursor:** push the controller sideways to move it, press to click, turn to scroll.
- **Keys:** BACK is back, MENU is the phone's home, and the skip keys change tracks.
- **Keyboard:** the phone's keyboard opens on the CIC.
- **Phone:** its own screen goes dark by itself and comes back when you disconnect.
- **Limits:** protected video (Netflix and others) stays black. Used for over a week in one car, with a
  Galaxy S25 Edge and a Redmi Note 8; other phones and cars are untried.

![The Android Screen page: Connect, Disconnect and the status line](docs/images/android-screen-menu.jpg)

### Apple CarPlay

![CarPlay on the CIC; the map is blurred in this picture](docs/images/carplay.jpg)

- Music, calls, Siri and navigation prompts, by cable or wireless.
- The steering-wheel and iDrive keys can be [remapped](cpl/README.md#button-remapping-cplsetbuttonstxt).
- New since release 2026.12.23: the **Phones** and **Settings** pages, [Dark mode](cpl/README.md#dark-mode), and the
  connection's progress in percent.
- Fixed since release 2026.12.23: the CIC could restart while an iPhone was paired by cable for the first time.

![The Apple CarPlay page: Connect, Disconnect, Phones and Settings](docs/images/carplay-menu.jpg)

### Android Auto

![Android Auto on the CIC; the map and destinations are blurred in this picture](docs/images/android-auto.jpg)

- Version 1.1.3 with [fixes](aa/CHANGELOG.md): maps, music, the Assistant and the steering-wheel keys.
- **AA Audio** plays the music over USB; without it the music comes over the car's Bluetooth.
- **Autoconnect** starts it when the phone is plugged in.

![The Android Auto page while it connects](docs/images/android-auto-menu.jpg)

## Install

![The install menu on the CIC](docs/images/install-menu.jpg)

1. Check the [required coding](#required-cic-coding) and that your CIC's [HmiMain build is supported](cpl/README.md#supported-hmimain-builds).
2. Unpack `cic_install-<version>.zip` from the [releases](https://github.com/devararendy/bmw-cic-mmi/releases) to the root
   of a FAT32 USB stick.
3. Add the files that cannot be included:
   - **CarPlay:** your own [MFi files](FAQ.md#where-do-i-get-the-carplay-mfi-files).
   - **Android Auto:** `AAHU.CRT` and `AAHU.KEY` from the install zip of
     [its own project](https://github.com/josemalm32/bmw-cic-androidauto/releases), in the root of the stick.
   - **Android Screen:** nothing. It is installed with CarPlay and works without the MFi files.
4. Plug the stick into the running CIC, choose with the iDrive knob and press. The CIC restarts by itself.
5. The new entries are in **CD/Multimedia**. For a right-hand drive car set **Drive side** in the menu's **Config**.

The same menu updates and uninstalls. Uninstalling CarPlay also removes Android Screen, the settings and the MFi files from
the CIC, so keep a copy of those. If the menu does not come up, `cic_uninstall-<version>.zip` removes everything without it.
More: [install menu](com/instmenu/README.md).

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
