# Water Sort for Android

The Android host for Water Sort, for phones and TVs with Android 11 or newer and
Vulkan. One APK holds 64-bit ARM code for phones and 32-bit ARM code for TVs.

    games/watersort_android/build.sh
    adb install -r games/watersort_android/build/watersort.apk

It needs x86-64 Linux, `ANDROID_HOME` with an NDK, build-tools and platform
`android-36`, a JDK, Python 3 and Blood. The first build downloads `wgpu-native`
into `.wgpu` and `.wgpu-armv7`, and `wabt` into `.wabt`.

The APK is signed with the debug key in `~/.android/debug.keystore`, which is
fine for installing by hand but not for a store.

## The 32-bit library

Blood has no 32-bit Android target. `build.sh` compiles `games/watersort_tv` to
WebAssembly, turns that into C with `wasm2c`, and compiles the C with the NDK.
`tools/wasm_glue.py` writes the C between the module's imports and the functions
in `csrc/`, from the `extern service` blocks in the Blood sources. SIMD is off.

## On a TV

A remote's arrows, OK and Back reach every button. The game renders at 1280x720
and the TV scales it up. It draws on every second display refresh, for 30 frames
per second at 60 Hz.

## Layout

- `java/` holds one activity, for the surface, touch, keys and lifecycle.
- `games/watersort_mobile` is the game loop, run on the activity's game thread.
- `main.blood` is the 64-bit entry point, and `games/watersort_tv` the 32-bit one.
- `csrc/activity.c` passes the activity's events and files to the game thread.
- `csrc/gpu.c` and `csrc/audio.c` build the engine's graphics and audio shims
  for Android, adding an `ANativeWindow` surface and AAudio output.
- `csrc/tv.c` runs the WebAssembly module in the 32-bit library.
- `games/watersort_kit` holds what the desktop and Android hosts share.

Android has no FreeType, so `build.sh` bakes the font atlas with the desktop
build.

It follows a phone's rotation and rotation lock. The Back button works as Escape
does on desktop. Progress is stored in the app's private folder.
