# Water Sort for the R36S

The host for the R36S and similar aarch64 Linux handhelds with SDL2 and
OpenGL ES 3.0, at 640x480. It runs on stock ArkOS (glibc 2.30), dArkOS,
ROCKNIX, Arch-R and other firmwares that ship SDL2 and the Mali GLES drivers,
including the 5.10 kernel images.

## PortMaster

    games/watersort_r36s/build.sh                    # build and package
    games/watersort_r36s/build.sh ark@192.168.7.2    # build and copy over SSH

The result is a PortMaster-ready port in `build/portmaster/watersort/` and the
installable `build/watersort.zip`. `build/ports/` holds the same launch script
and game folder in `/roms/ports` layout for copying to an SD card by hand.
The launch script is `Water Sort.sh`; the game folder is `watersort/`, which
keeps progress in `save.txt` and the last run's log in `log.txt`.

`port.json`, `gameinfo.xml`, `README.md`, `screenshot.jpg` and `cover.png`
are the PortMaster metadata and 640x480 artwork. `build.sh` copies them into
the package and, when deploying over SSH, adds the game to
`/roms/ports/gamelist.xml`.

## Building

It needs Blood 0.0.22, clang, lld, curl, bsdtar, Python 3 and FreeType on the
build machine. The first build downloads the Debian 10 (Buster) arm64
development packages into `.build/sysroot`; set `R36S_SYSROOT` to use another
sysroot. The binary is compiled for plain Armv8.0 (`BLOOD_CPU=generic`), and
its highest required glibc symbol is checked against 2.28 before packaging.

## How it works

`csrc/host.c` draws `watersort_kit`'s shapes with SDL2 + OpenGL ES 3.0, using
the GLES translation of the engine shader in `csrc/shader.vert` and
`csrc/shader.frag`. SDL2 owns the KMS/DRM screen and the buttons; sound goes
to ALSA through the engine's mixer. The font atlas is baked into `fonts.bin`
by the desktop build, because the handheld has no FreeType.

The binary needs the firmware's own `libSDL2-2.0.so.0`, `libGLESv2.so.2` and
`libasound.so.2`; it does not require Vulkan, SDL3 or a newer glibc.

That needs full clock speeds to hold 60 frames a second; PortMaster's
`pm_platform_helper` handles the platform setup.

To try the host on a desktop, build for the PC and run it in a folder holding
`fonts.bin` and the sounds. `WATERSORT_WINDOW=1` opens a window, and
`WATERSORT_SHOT=shot.ppm` saves the screen after two seconds and quits.

Over SSH, the screen is free only while EmulationStation is stopped
(`sudo systemctl stop emulationstation`).

## Controls

| Action | Button |
| --- | --- |
| Move | D-pad, left stick |
| Choose, pour | A |
| Back; puts a lifted tube down, then pauses | B |
| Undo | Y, L1 |
| Restart | X, R1 |
| Pause | Start, Select |
| Quit | Start and Select together |

## Notes

Thanks to the [Blood](https://github.com/anomalyco/blood) and
[Bloody](https://github.com/devteapot/bloody) projects for the language and
engine.

## Compile

See [Building](#building), or the
[repository](https://github.com/arafatamim/watersort) for source and updates.
