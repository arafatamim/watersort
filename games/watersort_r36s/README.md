# Water Sort for the R36S

The host for the R36S and similar Linux handhelds with SDL3 and Vulkan, at
640x480.

    games/watersort_r36s/build.sh                    # build only
    games/watersort_r36s/build.sh ark@192.168.7.2    # build and copy over SSH

The result is in `build/ports`. Copy its contents to `/roms/ports` and launch
`WaterSortRemake` from the Ports menu. It keeps progress
in `watersort-bloody/save.txt`. `watersort-bloody/log.txt`
holds the last run's messages, with the frame rate every 300 frames.

`cover.png` is the Ports menu cover. `build.sh` copies it into
`watersort-bloody/` and, when deploying over SSH, adds the game with that cover
to `/roms/ports/gamelist.xml`.

## Building

It needs clang, lld, cargo, Python 3 and Blood, and the handheld's system files
in `R36S_SYSROOT` (by default `../r36s-sysroot`, beside this repository):
`/usr/include`, the crt files and libraries, and SDL3 and Vulkan headers under
`extra/include`. The first build downloads Debian's ALSA library and kernel
headers into `.alsa` and `.uapi`, and builds `naga` into `.naga`.

## How it works

The handheld's SDL3 gives Vulkan no window to draw into, and the engine's
`wgpu` needs one. So `csrc/host.c` draws `watersort_kit`'s shapes with Vulkan
itself, and `build.sh` translates the shader to SPIR-V. SDL is used for the
buttons.

With no window system running, Vulkan drives the screen through
`VK_KHR_display`. Otherwise the picture is read back and SDL shows it, which is
how it runs on a desktop. On the R36S the first way reaches 55 to 58 frames a
second on a 59 Hz panel, and the second about 28.

That needs full clock speeds: the default governors leave the chip at 400 MHz.
The launcher sets them to `performance` while the game runs, then restores them.

The wide layout hangs its empty margins off the 4:3 screen, so everything is
drawn about an eighth larger than a plain fit would give.

To try it on a desktop, build for the PC and run it in a folder holding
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
