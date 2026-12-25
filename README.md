# Water Sort

A water sorting puzzle written in [Blood](https://github.com/anomalyco/blood),
with 100 Easy, 100 Medium and 100 Hard levels. It runs on Linux, Android phones
and TVs, and the R36S handheld.

![Title screen](docs/title.png)

It uses the [Bloody](https://github.com/devteapot/bloody) engine, pinned as the
`engine` submodule. Bloody is a separate project by its own authors and is not
covered by this repository's license.

## Layout

`games/watersort_sim` holds the rules, levels, screens, animation and music loop.
It builds a list of shapes each frame and never touches the GPU.
`games/watersort_kit` holds the renderer, sound mixer and save file. Its
`shader.blood` draws every shape, including the glass, the liquid and the text.
`games/watersort` is the desktop window and input. For phones and TVs, see
[`games/watersort_android`](games/watersort_android/README.md); for the R36S handheld,
[`games/watersort_r36s`](games/watersort_r36s/README.md).

## Setup (Linux)

You need Blood 0.0.22, Clang 16+ and FreeType.

    git clone --recurse-submodules https://github.com/arafatamim/watersort
    cd watersort

`wgpu-native` is not in the repository. Download `wgpu-linux-x86_64-release.zip`
from the [v29.0.1.1 release](https://github.com/gfx-rs/wgpu-native/releases/tag/v29.0.1.1),
unpack it, and set this in every shell that builds or tests:

    unzip wgpu-linux-x86_64-release.zip -d .wgpu
    export BLOOD_CC=$PWD/tools/cc.sh

The Android and R36S build scripts need the same `.wgpu` folder, because they
bake the font atlas with the desktop build.

## Run

From the repository root:

    blood run watersort.main --release
    blood run watersort.main --release -- --fullscreen
    blood test games/watersort_sim
    blood test games/watersort
    blood test games/watersort_kit

Options:

- `--mute` turns audio off.
- `--portrait` opens a tall window. Any window taller than it is wide uses the
  portrait layout, with the tubes in two rows.
- `--assets DIR` finds the fonts and sounds when you run from another folder.
- `--save FILE` changes where progress is kept. The default is
  `~/.local/share/watersort-bloody/save.txt`.
- `--frames N` quits after N frames and prints the count and GPU errors.
- `--shot out.png` renders one screen without a window. Add `--scene` with
  `title`, `levels`, `levels-medium`, `levels-hard`, `settings`, `select`, `pour`,
  `pour-left`, `medium`, `hard`, `pause` or `won`, and `--at TICKS` to pick a
  moment (120 per second).
  `--portrait` renders it as a phone does, and `--handheld` as the R36S does.

## Controls

| Action | Mouse | Keyboard | Gamepad |
| --- | --- | --- | --- |
| Move | hover | Arrows, WASD | D-pad, stick |
| Choose, pour | click | Space, Enter | South, East |
| Undo | Undo button | Z, U, X, Backspace | West, LB |
| Restart | Restart button | R, Y | North, RB |
| Pause | pause button | P, Escape | Start, Select |
| Back | back button | Escape | Select |

Escape puts a lifted tube down before it pauses. Start and Select together quit.

## Stars

Each level stores its shortest solution. Matching it earns three stars, up to
three pours more earns two, and any other solve earns one.

## Assets

Sound and font credits are in
[`games/watersort/assets/CREDITS.md`](games/watersort/assets/CREDITS.md).
`tools/watersort/levels.py` regenerates and verifies the levels, and
`tools/watersort/sounds.py` rebuilds the sound clips.

## License

The game's code is [MIT](LICENSE). The sounds are CC0 and the Fredoka font is
under the [SIL Open Font License](games/watersort/assets/fonts/OFL.txt).
