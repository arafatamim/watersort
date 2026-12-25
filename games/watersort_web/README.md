# Water Sort for the web

The browser build runs the same Blood simulation as the desktop and handheld
versions. It compiles to WebAssembly and draws with WebGPU; sound is played
through WebAudio from the game's baked WAV clips and synthesized music loop.

## Build

    games/watersort_web/build.sh

The output is in `games/watersort_web/build/web/` and packaged as
`games/watersort_web/build/watersort-web.zip`. Serve the folder over HTTP:

    python3 -m http.server 8080 --directory games/watersort_web/build/web

Then open `http://localhost:8080/`. A recent browser with WebGPU enabled is
required (Chrome/Edge 113+, Safari 18+, Firefox 141+).

## Layout

- `main.blood` — exported Wasm ABI around `watersort_sim` and `watersort_kit`
- `web/index.html`, `web/main.js` — WebGPU/WebAudio host and page
- `build.sh` — bakes `fonts.bin`, builds the Wasm module and copies the
  engine's browser helpers into the release folder

Progress is saved in `localStorage`. The game handles keyboard, mouse, touch
and gamepad input with the same controls as the desktop build.
