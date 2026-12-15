# Changelog of the libretro core

What changed in the libretro core of this fork, newest first. Changes that come with a merge of upstream EKA2L1 are in upstream's own history; a merge is noted here with the upstream version it brought in.

## December 2026

- Internal Resolution (core option, 1x to 6x, issue #6): the phone's screen is composed that many times larger each way, and a game's EGL surfaces are made and drawn at that size, so 3D is rendered sharper rather than stretched. Upstream's window server and EGL already scale for a larger display; the core held them at 1x.
- Merged upstream EKA2L1 up to 4150e2dad (60 commits since c1d921acc: in-session save states in upstream's frontends, S60 2nd Edition and EKA1 fixes (application list, backup server, IPC, ROM exports), GLES fixes, guest timing frozen while paused, FFmpeg from the system as an option).
- Device has Automatic, the new default (issue #4): the core picks the installed device from the content's platform when it is loaded. An N-Gage 1.0 game card or an old `.sis` (Symbian 6 to 8) runs on an EKA1 device, the N-Gage first; an N-Gage 2.0 `.n-gage` or a `.sisx` (Symbian 9) on an S60 3rd Edition one, Feature Pack 1 first. A device chosen by name is used as before; a shortcut keeps the device there is. The option is new to RetroArch (RetroArch had stored the old default, the first device, for everyone), so a device chosen by hand has to be chosen once more.
- Touch Mapping (core option), for games played by touch alone (issue #3): pad buttons that touch a point of the screen, and the left stick as a finger dragged around a point, as far as Touch Stick Radius from it, for the on-screen pads such games draw. Buttons and the stick touch at the same time, each with a finger of its own. Set it to Bind, tap a point, then press a button or move the left stick; a button pressed without a tap first is a key again. Kept per game in `saves/eka2l1/touch/<content>.txt`; On uses it, Off leaves the pad as keys.
- N-Gage 2.0: a `.n-gage` game is copied to `E:\n-gage` on the device and the N-Gage application started, which installs it from there as on the phone; the installer for `.sis` packages could not take one, so it failed (issue #2). A `.n-gage` that is a SIS after all is still installed as one.
- A package whose application has a UID of its own, not the package's (the N-Gage 2.0 application, package 101f978e), starts: the core looked only for an application with the package's UID, found none and left the screen black (issue #2).
- A key press or touch no longer freezes the core: they reached the window server on RetroArch's thread, which is also the graphics driver's, and took the kernel lock there; a timer that held that lock while it waited for the driver (a screen redraw) waited forever. Input now goes to the window server from a thread of its own.
- Closing a game no longer crashes RetroArch (a crash that took minutes while the system wrote its core dump, and looked like a freeze): fonts freed after the graphics driver, from the window clients' redraw stores, skip the driver.

## November 2026

- Merged upstream EKA2L1 up to c1d921acc (480 commits since 11f5b6cd1: the ekalynx ARM recompiler faster, kernel fixes, host and guest paths as types of their own, devices from archives of Nokia flash files, libarchive with a RAR fix). The core follows upstream's path types.
- Closing content no longer hangs when no guest thread is running (a game card that did not start, or a title idling on a timer): the kernel's idle wait is woken until the emulator's thread is out. RetroArch waited for it forever.
- Game cards with a folder beside the game's that is no application (Tony Hawk's Pro Skater's "tony", an .app with no UID) install: such folders are left out when choosing the card's game, which failed with "more than one data folder".
- Content: a classic N-Gage game card - the contents of its MMC as a `.zip`, a `.7z`, a `.rar` or a folder - is copied onto drive E before the phone boots and its game launched; the next load of the same file launches it straight away. Until now only installable packages (`.sis`, `.sisx`, `.n-gage`) could be loaded, and the N-Gage's own games are not packages.
- Merged from the bring-up branch: the screen, controls, the Device option, sound and the system brought up as standalone does (below, under October); gouchi ran an S60v3 game with it.

## October 2026

- The phone's screen is shown: the core draws it into the frontend's framebuffer whenever the emulator has redrawn it, at the screen's own size, and tells the frontend that size when it changes (another device, or a title that turns the screen round). Until now nothing was drawn at all, so every title was a black screen.
- Controls: the phone's keys are on the RetroPad (d-pad, OK, the two soft keys, 5, 7, 0, *, #, the green and red keys, Clear and Menu), the number keys are on the keyboard as well, and the frontend's pointer (mouse or touch) is the phone's touch screen. There was no input.
- Core option "Device": which of the installed devices to run on. The core always used the first one.
- Sound: the core has an audio driver, which mixes the emulator's output streams for the frontend, each brought from its own rate and channel count to 44100 Hz stereo, one frame's worth per call. There was no sound at all.
- The system is brought up as the standalone does before content starts: the ROM drive is mounted, the patch libraries and the emulator's own functions are loaded, the after-boot services and the boot are started, and the package registries are read. Without it a game died in its main thread (gouchi, SSX 3).
- The shaders, the MIDI sound banks and the patch libraries are carried in the core and written under `system/eka2l1/` at start, so nothing has to be copied beside the firmware.
- The emulator's log goes to RetroArch's: warnings and errors from everywhere, and what installing and launching report. A package that would not install said only "Could not start" (gouchi).
- Linux: the core exports only the libretro API (a version script); it exported some thirty thousand of its own symbols, which could clash with libraries the frontend loads.
- Linux: the core builds without the X11, OpenGL, Wayland, GTK, PulseAudio and ALSA development packages. It linked none of them; the GLX and Wayland contexts of the standalone are no longer compiled into it.
- The libretro buildbot recipe covers Windows x64 (cross-built on Linux with llvm-mingw, FFmpeg included), Android arm64-v8a and macOS arm64 and x86_64, besides Linux x86_64 and arm64.
- Windows Media Foundation player: a seek goes to the time asked for; every seek went to 0.
- Content behind a URI is read through the frontend's VFS: a `.sis`, `.sisx` or `.n-gage` picked from Android's storage access framework (`saf://`, the Play Store RetroArch) is installed, and `.eka2l1` shortcuts are read the same way.
- OpenGL runs on the frontend's thread with the functions the frontend gives out. The core crashed at start on Linux in the graphics driver, which had loaded no GL functions and ran on a thread where the frontend's context is not current (gouchi).
- Android builds are arm64-v8a only, as upstream's app.
- Linux and Android check TLS certificates with mbedtls against the system's authorities, in place of the Qt and Java code the core does not have.
- The repository holds the core only: upstream's Qt, Android and iOS apps, its tests and tools are removed (`.upstream-excluded`). The core reports upstream's version with the upstream commit it is based on (`upstream.version`, 11f5b6cd1).
- CI builds Linux x86_64 and arm64, Windows x86_64, macOS arm64 and x86_64, and Android arm64-v8a.
- SDL2 is not linked into the core; the frontend owns the window, the gamepad and the rumble.
- The core no longer picks up the system's compression libraries through FreeType, which kept it from loading where their names differ (a Flatpak RetroArch).
- The dialogs a title can ask its host for (text input, a yes/no question, opening a browser) are answered without a window: text input returns what the title already had, a question is answered with no, and the log says what was answered.
- Content: a `.sis`, `.sisx` or `.n-gage` is installed onto the device and launched; an `.eka2l1` shortcut launches an application that is installed already, by its UID. A package is installed once, remembered by name and size.
- A device is installed from `system/eka2l1/firmware/` the first time the core starts: a firmware `.vpl`, or a `.rom` with its `.rpkg` beside it. Without a device the core says so in the log and does not start the emulator.
- Everything the core writes is under `system/eka2l1/`: configuration, installed devices and the C, D and E drives.
- The first libretro core of EKA2L1: a fourth frontend beside upstream's Qt, Android and iOS ones, rendering with OpenGL (GLES on Android) into the frontend's framebuffer.
