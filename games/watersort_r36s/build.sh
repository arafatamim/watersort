#!/usr/bin/env bash
# Builds Water Sort for the R36S into games/watersort_r36s/build/ports, and
# copies it to the handheld when given user@host.
#
#   games/watersort_r36s/build.sh [ark@192.168.7.2]
#
# R36S_SYSROOT must hold the device's /usr/include, crt files and libraries
# (glibc, SDL3, libvulkan), with SDL3 and Vulkan headers under extra/include.
# Also needs clang, lld, cargo, Python 3 and Blood. Fetches the ALSA library and
# kernel headers and builds naga on the first run.
set -euo pipefail

here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../.." && pwd)
work=$here/.build
out=$here/build/ports
blood=$(command -v blood || echo "$HOME/.blood/bin/blood")
export R36S_SYSROOT=${R36S_SYSROOT:-$root/../r36s-sysroot}
export R36S_ALSA=$here/.alsa
export R36S_UAPI=$here/.uapi
[[ -f $R36S_SYSROOT/usr/lib/aarch64-linux-gnu/libSDL3.so ]] || {
	echo "no R36S sysroot at $R36S_SYSROOT" >&2
	exit 1
}

# Downloads a Debian package of the release the sysroot comes from, checks it and
# unpacks it into a directory of its own.
unpack() {
	local path=$1 sum=$2 temp
	temp=$(mktemp -d)
	curl -sSfL -o "$temp/package.deb" "http://deb.debian.org/debian/pool/main/$path"
	echo "$sum  $temp/package.deb" | sha256sum -c - >&2
	mkdir "$temp/deb" "$temp/data"
	bsdtar -xf "$temp/package.deb" -C "$temp/deb"
	bsdtar -xf "$temp"/deb/data.tar.* -C "$temp/data"
	echo "$temp/data"
}

# The sysroot has the ALSA headers but no library to link. The handheld runs its
# own.
if [[ ! -f $R36S_ALSA/libasound.so ]]; then
	data=$(unpack a/alsa-lib/libasound2t64_1.2.14-1+deb13u1_arm64.deb \
		9c808d819ccddc37c793dd3186c2ecd858b2feb2474cebb883f70386e7890d39)
	mkdir -p "$R36S_ALSA"
	cp "$data"/usr/lib/aarch64-linux-gnu/libasound.so.2.0.0 "$R36S_ALSA/libasound.so"
fi

# The sysroot's kernel headers are links into a folder it may lack.
if [[ ! -f $R36S_UAPI/asm/errno.h ]]; then
	data=$(unpack l/linux/linux-libc-dev_6.12.107-1_all.deb \
		dc68dd53c7356598d005866da0d19d7bd33af2a62971aced624cdf04492902b4)
	mkdir -p "$R36S_UAPI"
	cp -r "$data"/usr/lib/linux/uapi/arm64/asm "$R36S_UAPI/"
fi

# naga, of the same release as the wgpu the other builds use.
naga=$here/.naga/bin/naga
[[ -x $naga ]] || cargo install naga-cli --version '^29' --locked --root "$here/.naga"

rm -rf "$here/build"
mkdir -p "$work" "$out/watersort-bloody"
cd "$root"

# The shader from watersort_kit, as the SPIR-V that Vulkan loads.
python3 -I - games/watersort_kit/shader.blood "$work/shader.wgsl" <<'EOF'
import sys
source = open(sys.argv[1]).read()
open(sys.argv[2], "w").write(source.split('SHADER: str = r#"', 1)[1].split('"#', 1)[0])
EOF
"$naga" "$work/shader.wgsl" "$work/shader.spv"
python3 -I - "$work/shader.spv" "$work/shader_spv.h" <<'EOF'
import struct, sys
data = open(sys.argv[1], "rb").read()
words = ",".join(f"0x{word:08x}" for (word,) in struct.iter_unpack("<I", data))
open(sys.argv[2], "w").write(f"static const uint32_t shader_spv[] = {{{words}}};\n")
EOF

# The sounds as they are, and the font atlas baked here, so that the handheld
# needs no FreeType.
cp games/watersort/assets/*.wav games/watersort/assets/CREDITS.md games/watersort/assets/fonts/OFL.txt \
	"$out/watersort-bloody/"
cp "$here/cover.png" "$out/watersort-bloody/"
BLOOD_CC="$root/tools/cc.sh" "$blood" run watersort.main --release -- --assets games/watersort/assets \
	--bake-fonts "$out/watersort-bloody/fonts.bin"

# The Cortex-A35 is plain Armv8.0.
BLOOD_CC="$here/cc.sh" BLOOD_CPU=generic "$blood" build watersort_r36s.main --release \
	--target aarch64-unknown-linux-gnu -o "$out/watersort-bloody/watersort"
cp "$here/WaterSortRemake.sh" "$out/"
chmod +x "$out/WaterSortRemake.sh" "$out/watersort-bloody/watersort"
ls -l "$out/watersort-bloody/watersort"

if [[ $# -gt 0 ]]; then
	ssh "$1" 'mkdir -p /roms/ports/watersort-bloody'
	# The save file stays, since nothing here is called save.txt.
	scp -q "$out"/watersort-bloody/* "$1:/roms/ports/watersort-bloody/"
	scp -q "$out/WaterSortRemake.sh" "$1:/roms/ports/"
	# Add this port to the menu's list, keeping the other entries.
	ssh "$1" python3 - <<'PY'
from pathlib import Path

path = Path("/roms/ports/gamelist.xml")
entry = (
    "<game><path>./WaterSortRemake.sh</path><name>Water Sort Remake</name>"
    "<image>./watersort-bloody/cover.png</image></game>"
)
text = path.read_text() if path.exists() else '<?xml version="1.0" encoding="utf-8"?>\n<gameList></gameList>\n'
found = text.find("<path>./WaterSortRemake.sh</path>")
if found >= 0:
    start = text.rfind("<game>", 0, found)
    end = text.index("</game>", found) + len("</game>")
    text = text[:start] + entry + text[end:]
else:
    text = text.replace("</gameList>", entry + "</gameList>")
path.write_text(text)
PY
	echo "Copied to $1. Launch WaterSortRemake from the Ports menu."
fi
