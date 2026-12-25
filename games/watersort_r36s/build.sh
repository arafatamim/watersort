#!/usr/bin/env bash
# Builds Water Sort for the R36S and similar Linux handhelds (aarch64 and 32-bit
# ARM), and packages it in PortMaster layout. With user@host it also installs it
# over SSH.
#
#   games/watersort_r36s/build.sh [user@host]
#
# The build downloads Debian 10 (Buster, glibc 2.28) arm64 and armhf sysroots
# into .build, so the binaries run on ArkOS (glibc 2.30) and newer firmwares as
# well as dArkOS and ROCKNIX. It uses SDL2 and OpenGL ES 3.0, which these
# firmwares provide; Vulkan is not required. Blood has no 32-bit ARM backend,
# so the armhf binary is compiled through WebAssembly and wasm2c.
set -euo pipefail

here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../.." && pwd)
work=$here/.build
out=$here/build
pkg=$out/portmaster/watersort
portdir=$pkg/watersort
blood=$(command -v blood || echo "$HOME/.blood/bin/blood")
export R36S_SYSROOT=${R36S_SYSROOT:-$work/sysroot}
export R36S_SYSROOT_ARMHF=${R36S_SYSROOT_ARMHF:-$work/sysroot-armhf}
sysroot32=$R36S_SYSROOT_ARMHF

# Downloads a Debian package, checks it and unpacks it into the sysroot.
fetch_deb() {
	local dest=$1 name=$2 sum=$3 path=$4
	local file=$dest/.debs/$name url
	if [[ ! -f $file ]]; then
		mkdir -p "$dest/.debs"
		case $path in
		debian/*|debian-security/*) url="https://archive.debian.org/$path" ;;
		*) url="https://archive.debian.org/debian/pool/main/$path" ;;
		esac
		curl -sSfL --retry 2 -o "$file" "$url"
	fi
	echo "$sum  $file" | sha256sum -c - >/dev/null
	local tmp
	tmp=$(mktemp -d)
	bsdtar -xf "$file" -C "$tmp"
	bsdtar -xf "$tmp"/data.tar.* -C "$dest"
	rm -rf "$tmp"
}

if [[ ! -f $R36S_SYSROOT/usr/lib/aarch64-linux-gnu/libSDL2.so ]]; then
	echo "Fetching Debian 10 arm64 sysroot..."
	rm -rf "$R36S_SYSROOT"
	mkdir -p "$R36S_SYSROOT"
	fetch_deb "$R36S_SYSROOT" libc6_2.28-10+deb10u1_arm64.deb \
		09f5e92b1527cdc06b757499bb4d97ddf1b064fc3d163f978e5de18b131cd330 \
		g/glibc/libc6_2.28-10+deb10u1_arm64.deb
	fetch_deb "$R36S_SYSROOT" libc6-dev_2.28-10+deb10u1_arm64.deb \
		04097716018288cef8b82339faa1a9847838b89f39574b5b169f4657da8bf269 \
		g/glibc/libc6-dev_2.28-10+deb10u1_arm64.deb
	fetch_deb "$R36S_SYSROOT" libgcc1_8.3.0-6_arm64.deb \
		2851ac25d12958586c035de5ec4f2fc17272dec48f776dd0dd24c62f62674fd9 \
		g/gcc-8/libgcc1_8.3.0-6_arm64.deb
	fetch_deb "$R36S_SYSROOT" libgcc-8-dev_8.3.0-6_arm64.deb \
		d8385c0106d4ac559ada75b162aecb9d507a67da3ac8742eb32258f501d07c7e \
		g/gcc-8/libgcc-8-dev_8.3.0-6_arm64.deb
	fetch_deb "$R36S_SYSROOT" libsdl2-2.0-0_2.0.9+dfsg1-1_arm64.deb \
		9b6095f134e3d65edd789ffc44a5ea727ebf6b30e5bc84af5068769f5499027f \
		libs/libsdl2/libsdl2-2.0-0_2.0.9+dfsg1-1_arm64.deb
	fetch_deb "$R36S_SYSROOT" libsdl2-dev_2.0.9+dfsg1-1_arm64.deb \
		f234435019e3178c4f89afe7fd2f38d098a016d0c2aafbadeaf87e8743839098 \
		libs/libsdl2/libsdl2-dev_2.0.9+dfsg1-1_arm64.deb
	fetch_deb "$R36S_SYSROOT" libasound2_1.1.8-1_arm64.deb \
		af663d07d10b085f590c539772dbf70b279df187210ea818446dfd896487adee \
		a/alsa-lib/libasound2_1.1.8-1_arm64.deb
	fetch_deb "$R36S_SYSROOT" libasound2-dev_1.1.8-1_arm64.deb \
		617ed035bd7caaab64c7f68e5b673bd60160eb536b9e7ca3c748cc9c46949ffe \
		a/alsa-lib/libasound2-dev_1.1.8-1_arm64.deb
	fetch_deb "$R36S_SYSROOT" libgles2_1.1.0-1_arm64.deb \
		b97d9afedf79d0cd39b11ab216c0f1a19475df0514e87846da3a07f731819229 \
		libg/libglvnd/libgles2_1.1.0-1_arm64.deb
	fetch_deb "$R36S_SYSROOT" libglvnd-dev_1.1.0-1_arm64.deb \
		9fc82c30a8fc56a9228979f5af1659279cbb90ddca83614fee4fd6e45d2e11ad \
		libg/libglvnd/libglvnd-dev_1.1.0-1_arm64.deb
	fetch_deb "$R36S_SYSROOT" libgles2-mesa-dev_18.3.6-2+deb10u1_arm64.deb \
		5f33b8e15718ef967431667b11bfc26006e706d9a622434453ec078846d46d5e \
		m/mesa/libgles2-mesa-dev_18.3.6-2+deb10u1_arm64.deb
	fetch_deb "$R36S_SYSROOT" mesa-common-dev_18.3.6-2+deb10u1_arm64.deb \
		8904ad81e0441a61a7a87ac0828c920cd171a6ef4538b392f0ea0175950f1184 \
		m/mesa/mesa-common-dev_18.3.6-2+deb10u1_arm64.deb
	fetch_deb "$R36S_SYSROOT" linux-libc-dev_4.19.249-2_arm64.deb \
		e9a92d71d62655f673433c345a03fecaa4292f93c6572b28fd3d16dcfd1cc7f6 \
		l/linux/linux-libc-dev_4.19.249-2_arm64.deb

	# Make absolute symlinks relative so lld finds the libraries inside the
	# sysroot rather than falling back to static archives.
	python3 - "$R36S_SYSROOT" <<'PY'
import os, sys
from pathlib import Path
root = Path(sys.argv[1]).resolve()
for dirpath, dirnames, filenames in os.walk(root):
    if '.debs' in Path(dirpath).parts:
        continue
    for name in dirnames + filenames:
        link = Path(dirpath) / name
        if not link.is_symlink():
            continue
        target = os.readlink(link)
        if target.startswith('/'):
            inside = root / target.lstrip('/')
            if inside.exists():
                link.unlink()
                link.symlink_to(os.path.relpath(inside, link.parent))
PY
	# lld resolves -lgcc_s from a real shared object on this old gcc layout.
	rm -f "$R36S_SYSROOT/usr/lib/gcc/aarch64-linux-gnu/8/libgcc_s.so"
	cp "$R36S_SYSROOT/lib/aarch64-linux-gnu/libgcc_s.so.1" \
		"$R36S_SYSROOT/usr/lib/gcc/aarch64-linux-gnu/8/libgcc_s.so"
fi

if [[ ! -f $sysroot32/usr/lib/arm-linux-gnueabihf/libSDL2.so ]]; then
	echo "Fetching Debian 10 armhf sysroot..."
	rm -rf "$sysroot32"
	mkdir -p "$sysroot32"
	fetch_deb "$sysroot32" libc6_2.28-10+deb10u4_armhf.deb \
		2a4011fdb08ff3da45e2f1b2feff2ac39596aad7c683e51e696cfd8c8bcf0656 \
		debian-security/pool/updates/main/g/glibc/libc6_2.28-10%2bdeb10u4_armhf.deb
	fetch_deb "$sysroot32" libc6-dev_2.28-10+deb10u4_armhf.deb \
		cb161eddb734667edd2b4590944c5afb1276b964c3d60b86da1140b377a079bf \
		debian-security/pool/updates/main/g/glibc/libc6-dev_2.28-10%2bdeb10u4_armhf.deb
	fetch_deb "$sysroot32" libgcc1_8.3.0-6_armhf.deb \
		2303bab1cc54099a8de5ced6601c10d4abedc62d3c12addc097f03cba1355d2d \
		g/gcc-8/libgcc1_8.3.0-6_armhf.deb
	fetch_deb "$sysroot32" libgcc-8-dev_8.3.0-6_armhf.deb \
		a777364c62385597dd1c4064bbea81d6d445f1a7965d9d61880e1b39b9fc3ba0 \
		g/gcc-8/libgcc-8-dev_8.3.0-6_armhf.deb
	fetch_deb "$sysroot32" libsdl2-2.0-0_2.0.9+dfsg1-1_armhf.deb \
		e01256ffb719018ed7ba275ca4d2c5939c58b5d3adbeb182ca042cce50088aa9 \
		libs/libsdl2/libsdl2-2.0-0_2.0.9+dfsg1-1_armhf.deb
	fetch_deb "$sysroot32" libsdl2-dev_2.0.9+dfsg1-1_armhf.deb \
		0bfe424d710687d5704577ecb7be623701212347e1d507ae3e124514588602e4 \
		libs/libsdl2/libsdl2-dev_2.0.9+dfsg1-1_armhf.deb
	fetch_deb "$sysroot32" libasound2_1.1.8-1_armhf.deb \
		644a76a9e3bb138a45aa49419f73dd7dfd560e3ae2f290c490e33eca924b7618 \
		a/alsa-lib/libasound2_1.1.8-1_armhf.deb
	fetch_deb "$sysroot32" libasound2-dev_1.1.8-1_armhf.deb \
		9afa05ad5a79d98a656342c078499629eb821ed1721babad930a49f9e40ae388 \
		a/alsa-lib/libasound2-dev_1.1.8-1_armhf.deb
	fetch_deb "$sysroot32" libgles2_1.1.0-1_armhf.deb \
		08c73c356454bd7b551f2b2a97d2173bd5338206ea3988ff38ecc24e44e6c41f \
		libg/libglvnd/libgles2_1.1.0-1_armhf.deb
	fetch_deb "$sysroot32" libglvnd-dev_1.1.0-1_armhf.deb \
		19d31aa352be257979ed38a376cc36d056da24b7825297fb3ee39c28b87a349a \
		libg/libglvnd/libglvnd-dev_1.1.0-1_armhf.deb
	fetch_deb "$sysroot32" libgles2-mesa-dev_18.3.6-2+deb10u1_armhf.deb \
		970ae35c25c0fc85f51ad7afbcc089a31ab8d139f3a1c15dab201412042d5d50 \
		m/mesa/libgles2-mesa-dev_18.3.6-2%2bdeb10u1_armhf.deb
	fetch_deb "$sysroot32" mesa-common-dev_18.3.6-2+deb10u1_armhf.deb \
		09cc6e6407ca4646784b3e341b027e11ac2744001bf92c5058a73d84b5db89ea \
		m/mesa/mesa-common-dev_18.3.6-2%2bdeb10u1_armhf.deb
	fetch_deb "$sysroot32" linux-libc-dev_4.19.249-2_armhf.deb \
		28a25c62bd59f43ec6ae57e314e9af2326e775b1281e05478e40e830fed1003e \
		l/linux/linux-libc-dev_4.19.249-2_armhf.deb

	# Make absolute symlinks relative so lld finds the libraries inside the
	# sysroot rather than falling back to static archives.
	python3 - "$sysroot32" <<'SYMLINKS'
import os, sys
from pathlib import Path
root = Path(sys.argv[1]).resolve()
for dirpath, dirnames, filenames in os.walk(root):
    if '.debs' in Path(dirpath).parts:
        continue
    for name in dirnames + filenames:
        link = Path(dirpath) / name
        if not link.is_symlink():
            continue
        target = os.readlink(link)
        if target.startswith('/'):
            inside = root / target.lstrip('/')
            if inside.exists():
                link.unlink()
                link.symlink_to(os.path.relpath(inside, link.parent))
SYMLINKS
	# lld resolves -lgcc_s from a real shared object on this old gcc layout.
	rm -f "$sysroot32/usr/lib/gcc/arm-linux-gnueabihf/8/libgcc_s.so"
	cp "$sysroot32/lib/arm-linux-gnueabihf/libgcc_s.so.1" \
		"$sysroot32/usr/lib/gcc/arm-linux-gnueabihf/8/libgcc_s.so"
fi

cd "$root"
rm -rf "$out"
mkdir -p "$work" "$portdir" "$portdir/licenses" "$out/ports"

# The GLES shader source, as a C header for host.c.
python3 - "$here/csrc/shader.vert" "$here/csrc/shader.frag" "$work/shader_gles.h" <<'PY'
import json, sys
vert = open(sys.argv[1]).read()
frag = open(sys.argv[2]).read()
with open(sys.argv[3], "w") as out:
    out.write("static const char VERTEX_SHADER[] = " + json.dumps(vert) + ";\n")
    out.write("static const char FRAGMENT_SHADER[] = " + json.dumps(frag) + ";\n")
PY

# Sounds and the baked font atlas; only the atlas needs the desktop build
# because the handheld has no FreeType.
cp games/watersort/assets/*.wav "$portdir/"
BLOOD_CC="$root/tools/cc.sh" "$blood" run watersort.main --release \
	-- --assets games/watersort/assets --bake-fonts "$portdir/fonts.bin"
chmod 644 "$portdir/fonts.bin"

echo "Building Water Sort for aarch64..."
BLOOD_CC="$here/cc.sh" BLOOD_CPU=generic "$blood" build watersort_r36s.main --release \
	--target aarch64-unknown-linux-gnu -o "$portdir/watersort.aarch64"

# Blood has no 32-bit ARM target, so the armhf binary goes by way of
# WebAssembly and C. SIMD is off because wasm2c would need SIMDe for it.
wabt=$work/wabt
if [[ ! -x $wabt/bin/wasm2c ]]; then
	echo "Fetching wabt..."
	rm -rf "$wabt"
	mkdir -p "$wabt"
	file=$(mktemp)
	curl -sSfL --retry 2 -o "$file" \
		https://github.com/WebAssembly/wabt/releases/download/1.0.42/wabt-1.0.42-linux-x64.tar.gz
	echo "84895407a6bbb80e918f33b16b2fb2206021c150b6bc9ff6f761263a745ab131  $file" |
		sha256sum -c - >/dev/null
	tar -xzf "$file" --strip-components=1 -C "$wabt"
	rm -f "$file"
fi

echo "Building Water Sort for armhf..."
arm32=$work/arm32
rm -rf "$arm32"
mkdir -p "$arm32"
env -u BLOOD_CC BLOOD_CPU=-mno-simd128 "$blood" build watersort_arm32 --release \
	--emit cdylib --target wasm32-unknown-unknown -o "$arm32/game.wasm"
"$wabt/bin/wasm2c" "$arm32/game.wasm" -n game -o "$arm32/game.c"
python3 -I "$root/tools/wasm_glue.py" "$arm32" "$arm32/game.h" \
	engine/pkg/audio_native/audio_native.blood games/watersort_arm32/main.blood
R36S_SYSROOT_ARMHF="$sysroot32" "$here/cc32.sh" \
	-O2 -std=c11 -s -Wl,-z,max-page-size=16384 \
	-D_GNU_SOURCE -DWASM_RT_MEMCHECK_BOUNDS_CHECK=1 \
	-I"$arm32" -I"$here/csrc" -I"$work" -I"$wabt/include" -I"$wabt/share/wabt/wasm2c" \
	"$here/csrc/host.c" games/watersort_arm32/csrc/launcher.c "$arm32/game.c" \
	"$wabt"/share/wabt/wasm2c/{wasm-rt-impl,wasm-rt-mem-impl,wasm-rt-exceptions-impl}.c \
	engine/pkg/audio_native/csrc/audio_native_shim.c \
	-lSDL2 -lGLESv2 -lasound -lpthread -lm -ldl \
	-o "$portdir/watersort.armhf"

# The Cortex-A35 is plain Armv8.0, and the sysroot's oldest firmware target is
# ArkOS with glibc 2.30. Refuse to ship anything newer for either architecture.
check_glibc() {
	local file=$1 need
	need=$(objdump -T "$file" | grep -o "GLIBC_[0-9.]*" |
		cut -d_ -f2 | sort -V | tail -1)
	echo "$(basename "$file") highest GLIBC required: $need"
	if [[ $(printf '%s\n2.28\n' "$need" | sort -V | tail -1) != 2.28 ]]; then
		echo "error: $file needs glibc $need, newer than the 2.28 baseline" >&2
		exit 1
	fi
}
check_glibc "$portdir/watersort.aarch64"
check_glibc "$portdir/watersort.armhf"

# Package metadata and launch script. The repository-style folder keeps the
# metadata beside the script; the release zip moves it into the game folder,
# as PortMaster's release builder does.
cp "$here/Water Sort.sh" "$here/port.json" "$here/gameinfo.xml" "$here/README.md" \
	"$here/screenshot.jpg" "$here/cover.png" "$pkg/"
cp "$root/LICENSE" "$portdir/licenses/LICENSE.watersort.txt"
cp "$here/../watersort/assets/fonts/OFL.txt" "$portdir/licenses/LICENSE.fredoka.txt"
cp "$here/licenses/LICENSE.sounds.txt" "$portdir/licenses/LICENSE.sounds.txt"
chmod 755 "$portdir/watersort.aarch64" "$portdir/watersort.armhf"

# Copyable tree and release zip layout: launch script at the root, game folder
# with its metadata inside.
cp "$here/Water Sort.sh" "$out/ports/"
chmod 755 "$out/ports/Water Sort.sh"
cp -a "$portdir" "$out/ports/watersort"
cp "$here/port.json" "$here/gameinfo.xml" "$here/screenshot.jpg" "$here/cover.png" \
	"$out/ports/watersort/"
cp "$here/README.md" "$out/ports/watersort/watersort.md"
python3 - "$out/ports" "$out/watersort.zip" <<'PY'
import os, sys, zipfile
root, dest = sys.argv[1], sys.argv[2]
with zipfile.ZipFile(dest, 'w', zipfile.ZIP_DEFLATED) as z:
    for folder, _, files in os.walk(root):
        for name in sorted(files):
            path = os.path.join(folder, name)
            z.write(path, os.path.relpath(path, root))
PY
ls -lh "$portdir/watersort.aarch64" "$portdir/watersort.armhf" "$out/watersort.zip"

if [[ $# -gt 0 ]]; then
	host=$1
	tar -C "$out/ports" --exclude=watersort/save.txt --exclude=watersort/log.txt -cf - . |
		ssh "$host" 'mkdir -p /roms/ports && tar -C /roms/ports --no-same-owner --no-same-permissions -xf - && sync'
	ssh "$host" python3 - <<'PY'
from pathlib import Path

path = Path("/roms/ports/gamelist.xml")
entry = (
    "<game><path>./Water Sort.sh</path><name>Water Sort</name>"
    "<image>./watersort/cover.png</image></game>"
)
text = path.read_text() if path.exists() else '<?xml version="1.0" encoding="utf-8"?>\n<gameList></gameList>\n'
found = text.find("<path>./Water Sort.sh</path>")
if found >= 0:
    start = text.rfind("<game>", 0, found)
    end = text.index("</game>", found) + len("</game>")
    text = text[:start] + entry + text[end:]
else:
    text = text.replace("</gameList>", entry + "</gameList>")
path.write_text(text)
PY
	echo "Copied to $host. Launch Water Sort from the Ports menu."
fi
