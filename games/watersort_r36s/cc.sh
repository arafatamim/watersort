#!/bin/sh
# clang for the handheld, used by build.sh through BLOOD_CC.
exec clang --sysroot="$R36S_SYSROOT" -fuse-ld=lld \
	-isystem "$R36S_SYSROOT/usr/include/aarch64-linux-gnu" -Wno-unused-command-line-argument "$@"
