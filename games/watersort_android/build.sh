#!/usr/bin/env bash
# Builds games/watersort_android/build/watersort.apk for Android 11+, with
# 64-bit ARM code for phones and 32-bit ARM code for TVs.
#
# Needs an Android SDK with an NDK, build-tools and platform android-36, a JDK,
# Python 3 and Blood, on x86-64 Linux. Fetches wgpu-native and wabt on the
# first run.
set -euo pipefail

here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../.." && pwd)
out=$here/build
sdk=${ANDROID_HOME:?set ANDROID_HOME to the Android SDK}
ndk=${ANDROID_NDK_HOME:-$(ls -d "$sdk"/ndk/* | sort -V | tail -1)}
tools=$(ls -d "$sdk"/build-tools/* | sort -V | tail -1)
platform=$sdk/platforms/android-36/android.jar
blood=$(command -v blood || echo "$HOME/.blood/bin/blood")
export ANDROID_NDK_HOME=$ndk

# Downloads a release archive, checks it and unpacks the named files.
fetch() {
	local url=$1 sum=$2 into=$3 file
	shift 3
	file=$(mktemp)
	curl -sSfL -o "$file" "$url"
	echo "$sum  $file" | sha256sum -c -
	mkdir -p "$into"
	case $url in
	*.zip) unzip -q -o "$file" "$@" -d "$into" ;;
	*) tar -xzf "$file" --strip-components=1 -C "$into" ;;
	esac
	rm -f "$file"
}

# wgpu-native, the same version as the desktop build, for both ARM sizes.
releases=https://github.com/gfx-rs/wgpu-native/releases/download/v29.0.1.1
wgpu=$here/.wgpu
[[ -f $wgpu/lib/libwgpu_native.a ]] || fetch "$releases/wgpu-android-aarch64-release.zip" \
	721741f1b05a20c1738166bedf7a5efb2ba4b382da689526d3fc33de22bdd573 "$wgpu" 'include/*' lib/libwgpu_native.a
wgpu32=$here/.wgpu-armv7
[[ -f $wgpu32/lib/libwgpu_native.a ]] || fetch "$releases/wgpu-android-armv7-release.zip" \
	f9d76c77b3fda3f7121476884eb16ec067f7dada83276298a3cc8bf6a8403d60 "$wgpu32" 'include/*' lib/libwgpu_native.a
# wabt, for wasm2c.
wabt=$here/.wabt
[[ -x $wabt/bin/wasm2c ]] || fetch https://github.com/WebAssembly/wabt/releases/download/1.0.42/wabt-1.0.42-linux-x64.tar.gz \
	84895407a6bbb80e918f33b16b2fb2206021c150b6bc9ff6f761263a745ab131 "$wabt"

rm -rf "$out"
mkdir -p "$out"/{assets,classes,dex,tv,lib/arm64-v8a,lib/armeabi-v7a}

# Assets: the sounds as they are, and the font atlas baked here because the
# phone has no FreeType.
cd "$root"
cp games/watersort/assets/*.wav games/watersort/assets/CREDITS.md games/watersort/assets/fonts/OFL.txt "$out/assets/"
BLOOD_CC="$root/tools/cc.sh" "$blood" run watersort.main --release -- --assets games/watersort/assets --bake-fonts "$out/assets/fonts.bin"

"$blood" build watersort_android --release --emit cdylib --target aarch64-linux-android \
	-o "$out/lib/arm64-v8a/libwatersort.so"

# Blood has no 32-bit Android target, so the TV library goes by way of
# WebAssembly and C. SIMD is off because wasm2c would need SIMDe for it.
tv=$out/tv
BLOOD_CPU=-mno-simd128 "$blood" build watersort_tv --release --emit cdylib --target wasm32-unknown-unknown \
	-o "$tv/tv.wasm"
"$wabt/bin/wasm2c" "$tv/tv.wasm" -n tv -o "$tv/tv.c"
python3 -I "$here/tools/wasm_glue.py" "$tv" "$tv/tv.h" \
	engine/pkg/gpu_native/gpu_native.blood engine/pkg/audio_native/audio_native.blood games/watersort_mobile/main.blood
"$ndk"/toolchains/llvm/prebuilt/linux-x86_64/bin/armv7a-linux-androideabi30-clang \
	-shared -fPIC -O2 -std=c11 -s -Wl,-z,max-page-size=16384 \
	-D_GNU_SOURCE -DWSA_TV -DWASM_RT_MEMCHECK_BOUNDS_CHECK=1 \
	-I"$tv" -I"$here/csrc" -I"$wgpu32/include" -I"$wabt/include" -I"$wabt/share/wabt/wasm2c" \
	"$here"/csrc/{activity,gpu,audio,tv}.c "$tv/tv.c" \
	"$wabt"/share/wabt/wasm2c/{wasm-rt-impl,wasm-rt-mem-impl,wasm-rt-exceptions-impl}.c \
	"$wgpu32/lib/libwgpu_native.a" -landroid -laaudio -llog -lm -ldl \
	-o "$out/lib/armeabi-v7a/libwatersort.so"

"$tools/aapt2" compile --dir "$here/res" -o "$out/res.zip"
"$tools/aapt2" link -I "$platform" --manifest "$here/AndroidManifest.xml" \
	-A "$out/assets" -o "$out/unaligned.apk" "$out/res.zip"

javac -Xlint:-options --release 17 -classpath "$platform" -d "$out/classes" \
	"$here"/java/dev/bloody/watersort/*.java
"$tools/d8" --release --min-api 30 --lib "$platform" --output "$out/dex" \
	"$out"/classes/dev/bloody/watersort/*.class

jar --update --no-manifest --file "$out/unaligned.apk" -C "$out/dex" classes.dex
# Native libraries are stored uncompressed and page aligned, so they load in place.
jar --update --no-manifest --no-compress --file "$out/unaligned.apk" -C "$out" lib/arm64-v8a/libwatersort.so
jar --update --no-manifest --no-compress --file "$out/unaligned.apk" -C "$out" lib/armeabi-v7a/libwatersort.so
"$tools/zipalign" -f -P 16 4 "$out/unaligned.apk" "$out/aligned.apk"

# A debug signature: good for installing by hand, not for a store.
keystore=$HOME/.android/debug.keystore
if [[ ! -f $keystore ]]; then
	mkdir -p "$(dirname "$keystore")"
	keytool -genkeypair -keystore "$keystore" -storepass android -keypass android -alias androiddebugkey \
		-keyalg RSA -keysize 2048 -validity 10000 -dname "CN=Android Debug,O=Android,C=US"
fi
"$tools/apksigner" sign --ks "$keystore" --ks-pass pass:android --key-pass pass:android \
	--ks-key-alias androiddebugkey --out "$out/watersort.apk" "$out/aligned.apk"
rm -f "$out"/{unaligned,aligned}.apk "$out"/watersort.apk.idsig
ls -l "$out/watersort.apk"
