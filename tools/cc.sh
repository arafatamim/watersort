#!/bin/sh
# clang that finds the wgpu-native in .wgpu, for desktop builds: BLOOD_CC=$PWD/tools/cc.sh
wgpu=$(cd "$(dirname "$0")/.." && pwd)/.wgpu
exec clang -I"$wgpu/include" -L"$wgpu/lib" -Wno-unused-command-line-argument "$@"
