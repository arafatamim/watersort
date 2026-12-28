#!/usr/bin/env bash
# Cross-builds the public x86-64 Linux desktop release with Blood against a
# Debian 11 (Bullseye, glibc 2.31) sysroot. No container is needed: Blood runs
# on the host and clang is pointed at the old headers and libraries, so the
# result runs on Debian 11+, Ubuntu 20.04+ and newer distributions.
set -euo pipefail

here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../.." && pwd)
work=$here/.build
out=$here/build/watersort-linux-x64
sysroot=${DESKTOP_SYSROOT:-$work/sysroot}
blood=$(command -v blood || echo "$HOME/.blood/bin/blood")
cc=$work/cc-desktop.sh

if [[ ! -f $root/.wgpu/lib/libwgpu_native.a ]]; then
	echo "error: wgpu-native is missing from .wgpu (see README.md)" >&2
	exit 1
fi

# Downloads a Debian package, checks it and unpacks it into the sysroot.
fetch_deb() {
	local name=$1 sum=$2 url=$3
	local file=$sysroot/.debs/$name
	if [[ ! -f $file ]]; then
		mkdir -p "$sysroot/.debs"
		curl -sSfL --retry 2 -o "$file" "https://archive.debian.org/$url"
	fi
	echo "$sum  $file" | sha256sum -c - >/dev/null
	local tmp
	tmp=$(mktemp -d)
	bsdtar -xf "$file" -C "$tmp"
	bsdtar -xf "$tmp"/data.tar.* -C "$sysroot"
	rm -rf "$tmp"
}

if [[ ! -f $sysroot/usr/include/X11/Xlib.h || ! -f $sysroot/usr/lib/gcc/x86_64-linux-gnu/10/crtbegin.o ]]; then
	echo "Fetching Debian 11 amd64 sysroot..."
	rm -rf "$sysroot"
	mkdir -p "$sysroot"
	fetch_deb libc6_2.31-13+deb11u14_amd64.deb \
		718e3ed8c92207caf5b541e7332affad4f62501cbab3f0cffbe9e6db0b89eae9 \
		debian-security/pool/updates/main/g/glibc/libc6_2.31-13%2bdeb11u14_amd64.deb
	fetch_deb libc6-dev_2.31-13+deb11u14_amd64.deb \
		7d4002192e09c3cc97f31dcc85ecd7741adbec9011abbdd14fb1790cab20bffa \
		debian-security/pool/updates/main/g/glibc/libc6-dev_2.31-13%2bdeb11u14_amd64.deb
	fetch_deb libgcc-s1_10.2.1-6_amd64.deb \
		e478f2709d8474165bb664de42e16950c391f30eaa55bc9b3573281d83a29daf \
		debian/pool/main/g/gcc-10/libgcc-s1_10.2.1-6_amd64.deb
	fetch_deb libgcc-10-dev_10.2.1-6_amd64.deb \
		3b711374092b84e732c4e73cf33e02cff02e34a5f105eb6467de8d9038e4cd9d \
		debian/pool/main/g/gcc-10/libgcc-10-dev_10.2.1-6_amd64.deb
	fetch_deb linux-libc-dev_5.10.262-1_amd64.deb \
		77e61a88d14b5dabfea170587fc2cb1020b950c6326d54915f54c4f16fb819e8 \
		debian-security/pool/updates/main/l/linux/linux-libc-dev_5.10.262-1_amd64.deb
	fetch_deb libfreetype-dev_2.10.4+dfsg-1+deb11u2_amd64.deb \
		7e05b3cb94e5b3590189285e842df442c15eff04ecefb8a88287997daed27308 \
		debian-security/pool/updates/main/f/freetype/libfreetype-dev_2.10.4%2bdfsg-1%2bdeb11u2_amd64.deb
	fetch_deb libfreetype6_2.10.4+dfsg-1+deb11u2_amd64.deb \
		85280a9859a98062b8216e8f27ecce3d19a46d9e95c990faeab396a054c8a634 \
		debian-security/pool/updates/main/f/freetype/libfreetype6_2.10.4%2bdfsg-1%2bdeb11u2_amd64.deb
	fetch_deb libpng-dev_1.6.37-3+deb11u4_amd64.deb \
		b0af35e1ee414b1503e84b8d76fd55d69f42e8899363e26a2e41817a18b82e04 \
		debian-security/pool/updates/main/libp/libpng1.6/libpng-dev_1.6.37-3%2bdeb11u4_amd64.deb
	fetch_deb libpng16-16_1.6.37-3+deb11u4_amd64.deb \
		810c4e85476d834a93eadfe4709f42d29969d63d64f0ce1668db131798662a5f \
		debian-security/pool/updates/main/libp/libpng1.6/libpng16-16_1.6.37-3%2bdeb11u4_amd64.deb
	fetch_deb zlib1g_1.2.11.dfsg-2+deb11u2_amd64.deb \
		03d2ab2174af76df6f517b854b77460fbdafc3dac0dca979317da67538159a3e \
		debian/pool/main/z/zlib/zlib1g_1.2.11.dfsg-2%2bdeb11u2_amd64.deb
	fetch_deb zlib1g-dev_1.2.11.dfsg-2+deb11u2_amd64.deb \
		f49fc849870c4e64fed2794722841ee950c1788f7fe90b3a091e6a098a46cd33 \
		debian/pool/main/z/zlib/zlib1g-dev_1.2.11.dfsg-2%2bdeb11u2_amd64.deb
	fetch_deb libasound2_1.2.4-1.1+deb11u1_amd64.deb \
		a689b0b4bd50f40141ccb0079e1d51b02b38da2d59d9228728c4adeaf75b490d \
		debian-security/pool/updates/main/a/alsa-lib/libasound2_1.2.4-1.1%2bdeb11u1_amd64.deb
	fetch_deb libasound2-dev_1.2.4-1.1+deb11u1_amd64.deb \
		5ea63c3b903e8ce6184659b3cab5cdcca6214017c9f7f167c5d05ae046ad19cb \
		debian-security/pool/updates/main/a/alsa-lib/libasound2-dev_1.2.4-1.1%2bdeb11u1_amd64.deb
	fetch_deb libx11-6_1.7.2-1+deb11u2_amd64.deb \
		2b3b959cb10c07be065eb638a8577fe20f282045aaef76425dbd7310d1244b8c \
		debian/pool/main/libx/libx11/libx11-6_1.7.2-1%2bdeb11u2_amd64.deb
	fetch_deb libx11-dev_1.7.2-1+deb11u2_amd64.deb \
		9fbcda6af06d8db9cd8a48b581570aa8fee862bfc43b6f569a66503ae7d83211 \
		debian/pool/main/libx/libx11/libx11-dev_1.7.2-1%2bdeb11u2_amd64.deb
	fetch_deb x11proto-dev_2020.1-1_all.deb \
		d5568d587d9ad2664c34c14b0ac538ccb3c567e126ee5291085a8de704a565f5 \
		debian/pool/main/x/xorgproto/x11proto-dev_2020.1-1_all.deb
	fetch_deb libxcb1_1.14-3_amd64.deb \
		d5e0f047ed766f45eb7473947b70f9e8fddbe45ef22ecfd92ab712c0671a93ac \
		debian/pool/main/libx/libxcb/libxcb1_1.14-3_amd64.deb
	fetch_deb libxcb1-dev_1.14-3_amd64.deb \
		b75544f334c8963b8b7b0e8a88f8a7cde95a714dddbcda076d4beb669a961b58 \
		debian/pool/main/libx/libxcb/libxcb1-dev_1.14-3_amd64.deb
	fetch_deb libxau6_1.0.9-1_amd64.deb \
		679db1c4579ec7c61079adeaae8528adeb2e4bf5465baa6c56233b995d714750 \
		debian/pool/main/libx/libxau/libxau6_1.0.9-1_amd64.deb
	fetch_deb libxau-dev_1.0.9-1_amd64.deb \
		d1a7f5d484e0879b3b2e8d512894744505e53d078712ce65903fef2ecfd824bb \
		debian/pool/main/libx/libxau/libxau-dev_1.0.9-1_amd64.deb
	fetch_deb libxdmcp6_1.1.2-3_amd64.deb \
		ecb8536f5fb34543b55bb9dc5f5b14c9dbb4150a7bddb3f2287b7cab6e9d25ef \
		debian/pool/main/libx/libxdmcp/libxdmcp6_1.1.2-3_amd64.deb
	fetch_deb libxdmcp-dev_1.1.2-3_amd64.deb \
		c6733e5f6463afd261998e408be6eb37f24ce0a64b63bed50a87ddb18ebc1699 \
		debian/pool/main/libx/libxdmcp/libxdmcp-dev_1.1.2-3_amd64.deb
	fetch_deb xtrans-dev_1.4.0-1_all.deb \
		9ce1af9464faee0c679348dd11cdf63934c12e734a64e0903692b0cb5af38e06 \
		debian/pool/main/x/xtrans/xtrans-dev_1.4.0-1_all.deb
	fetch_deb libpthread-stubs0-dev_0.4-1_amd64.deb \
		54632f160e1e8a43656a87195a547391038c4ca0f53291b849cd4457ba5dfde9 \
		debian/pool/main/libp/libpthread-stubs/libpthread-stubs0-dev_0.4-1_amd64.deb

	# Absolute symlinks point outside the sysroot; make them relative.
	python3 - "$sysroot" <<'PY'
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
fi

# clang wrapper: cross-target the old sysroot and rewrite the absolute
# FreeType include path that the `watersort` package passes.
mkdir -p "$work"
cat >"$cc" <<EOF
#!/usr/bin/env bash
root=$root
sys=$sysroot
args=()
for a in "\$@"; do
	case "\$a" in
		-I/usr/include/*) args+=("-I\$sys\${a#-I}") ;;
		-L/usr/local/lib) ;;
		-Wl,-rpath,/usr/local/lib) ;;
		*) args+=("\$a") ;;
	esac
done
exec clang --target=x86_64-unknown-linux-gnu --sysroot="\$sys" -fuse-ld=lld \\
	-I"\$root/.wgpu/include" -L"\$root/.wgpu/lib" \\
	-Wno-unused-command-line-argument "\${args[@]}"
EOF
chmod +x "$cc"

cd "$root"
rm -rf "$here/build"
mkdir -p "$out"
echo "Building Water Sort for x86-64 Linux..."
BLOOD_CC="$cc" BLOOD_CPU=x86-64 "$blood" build watersort.main --release \
	--target x86_64-unknown-linux-gnu -o "$out/watersort"

need=$(objdump -T "$out/watersort" | grep -o "GLIBC_[0-9.]*" |
	cut -d_ -f2 | sort -V | tail -1)
echo "highest GLIBC required: $need"
if [[ $(printf '%s\n2.31\n' "$need" | sort -V | tail -1) != 2.31 ]]; then
	echo "error: desktop binary needs glibc $need, newer than 2.31" >&2
	exit 1
fi

cp -a "$root/games/watersort/assets" "$out/assets"
cp "$root/LICENSE" "$out/LICENSE"
tar -czf "$here/build/watersort-linux-x64.tar.gz" -C "$here/build" watersort-linux-x64
ls -lh "$out/watersort" "$here/build/watersort-linux-x64.tar.gz"
