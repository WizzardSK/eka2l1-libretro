# EKA2L1 libretro core

A [libretro](https://www.libretro.com/) core of [EKA2L1](https://github.com/EKA2L1/EKA2L1), the Symbian OS and N-Gage emulator, for RetroArch and other libretro frontends.

The emulator is upstream's: this repository follows EKA2L1's `master` and adds the libretro frontend in `src/emu/libretro`. It holds the core only; upstream's Qt, Android and iOS apps, its tests and tools are not part of it (the paths are listed in `.upstream-excluded`). The version the core reports is upstream's, with the upstream commit it is rebased on (`upstream.version`).

## Downloads

The core is built by the libretro buildbot ([git.libretro.com/libretro/eka2l1-libretro](https://git.libretro.com/libretro/eka2l1-libretro)): install it in RetroArch with Online Updater → Core Downloader, or get a nightly build from [buildbot.libretro.com](https://buildbot.libretro.com/nightly/).

## Setup

The core needs a device made from a firmware dump of a Symbian phone or an N-Gage, which you have to dump yourself:

- Put the firmware (an RPKG, or a ROM with its ROFS images) into RetroArch's system directory, under `system/eka2l1/firmware/`. The core installs it the first time it starts.
- Nothing else has to be copied: the emulator's own data files (its shaders, MIDI sound banks and patch libraries) are inside the core, which writes them to `system/eka2l1/resources/` and `system/eka2l1/patch/` when it starts.

When more than one device is installed, the core option "Device" chooses which one to run on; it is read when the core starts. Its default, Automatic, picks the device from the content: N-Gage 1.0 game cards and old `.sis` packages (Symbian 6 to 8) run on an EKA1 device, the N-Gage first, and N-Gage 2.0 `.n-gage` games and `.sisx` packages (Symbian 9) on an S60 3rd Edition device.

## Controls

| RetroPad | Phone |
| --- | --- |
| D-pad | Up, down, left, right |
| A | OK (the middle key) |
| B | 5 |
| Y | 7 |
| X | 0 |
| L / R | Left / right soft key |
| L2 / R2 | * / # |
| L3 | Menu key |
| R3 | End key (red) |
| Start | Call key (green) |
| Select | Clear key (C) |

The number keys are also on the keyboard (the number row and the keypad, with keypad `*` and `/` for `*` and `#`). The frontend's pointer - the mouse, or a touch screen - is the phone's touch screen.

Games played by touch alone can be played on a pad with the core option Touch Mapping: set it to Bind, tap a point of the screen (with the mouse or a touch screen), then press the button that is to touch there, or move the left stick to have it drag a finger around that point (an on-screen pad); Touch Stick Radius says how far. A button pressed in Bind without a tap first is a key again. Set it back to On to play. The points are kept per game in `saves/eka2l1/touch/`.

The core option Internal Resolution (1x to 6x, applied on restart) draws the phone's screen that many times larger each way. 3D games are rendered at that size, so they are sharper on a large display, and the phone's 2D interface is scaled up with them.

## Content

- `.sis`, `.sisx`: the core installs the package onto the device and launches it.
- `.n-gage` (N-Gage 2.0): the core copies the game to `E:\n-gage` and starts the N-Gage application, which installs it; the application (the N-Gage 2.0 client `.sis`) has to be loaded once before, on an S60 3rd Edition device.
- `.zip`, `.7z`, `.rar` or a folder: a classic N-Gage game card, the contents of its MMC (`system/apps/<game>/<game>.app` and the rest, as in the No-Intro set). The core copies it onto drive E before the phone boots and launches the game. Original cards carry a copy protection EKA2L1 does not get past; cracked dumps run.
- `.eka2l1`: a small text file naming an application that is installed already, as `uid: 0x<application UID>`.

How a Symbian title is mapped onto the single file a frontend hands a core is described in [src/emu/libretro/CONTENT_MODEL.md](src/emu/libretro/CONTENT_MODEL.md).

## Changes

What changed in the core is in [CHANGELOG.md](CHANGELOG.md).

## Building

```
git clone --recursive https://github.com/WizzardSK/eka2l1-libretro.git
cd eka2l1-libretro
cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCI=ON -DEKA2L1_SCRIPTING_LUA=OFF
cmake --build build --target eka2l1_libretro
```

The core is `build/bin/eka2l1_libretro.so` (`.dll`, `.dylib`). The CI workflow `.github/workflows/libretro.yml` builds every platform.

## License

GPL-3.0, as EKA2L1. See [LICENSE](LICENSE).
