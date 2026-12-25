#!/usr/bin/env bash
# Builds the browser (WebGPU + WebAudio) version of Water Sort into
# games/watersort_web/build/web and packages it as watersort-web.zip.
#
# Needs Blood 0.0.22, clang (with wasm-ld), Python 3, curl, bsdtar and the
# desktop build dependencies for baking fonts.bin (FreeType and wgpu-native in
# .wgpu, as described in the root README).
set -euo pipefail

here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../.." && pwd)
out=$here/build/web
zip=$here/build/watersort-web.zip
blood=$(command -v blood || echo "$HOME/.blood/bin/blood")

cd "$root"
rm -rf "$here/build"
mkdir -p "$out/vendor" "$out/assets"

# fonts.bin holds the glyph advances and alpha atlas; it is baked by the native
# desktop build because the browser side only has a tiny font loader.
BLOOD_CC="$root/tools/cc.sh" "$blood" run watersort.main --release \
	-- --assets games/watersort/assets --bake-fonts "$out/fonts.bin"

# The wasm module contains the simulation, render encoder and audio mixer. It
# emits command buffers that the JS host executes through WebGPU/WebAudio.
env -u BLOOD_CC "$blood" build watersort_web --release --emit cdylib \
	--target wasm32-unknown-unknown -o "$out/watersort.wasm"

cp games/watersort/assets/*.wav "$out/assets/"
cp games/watersort_web/web/index.html games/watersort_web/web/main.js "$out/"
cp engine/pkg/platform_wasm/web/bloody_webgpu.js \
	engine/pkg/platform_wasm/web/bloody_webaudio.js \
	engine/pkg/platform_wasm/web/bloody_webinput.js "$out/vendor/"
cp "$root/LICENSE" "$root/games/watersort/assets/CREDITS.md" \
	"$root/games/watersort/assets/fonts/OFL.txt" "$out/"
cp "$here/README.md" "$out/README.md"
chmod 644 "$out/fonts.bin"

python3 - "$out" "$zip" <<'PY'
import os, sys, zipfile
root, dest = sys.argv[1], sys.argv[2]
with zipfile.ZipFile(dest, "w", zipfile.ZIP_DEFLATED, compresslevel=9) as z:
    for folder, _, files in os.walk(root):
        for name in sorted(files):
            path = os.path.join(folder, name)
            z.write(path, os.path.relpath(path, root))
PY
ls -lh "$out/watersort.wasm" "$out/fonts.bin" "$zip"
