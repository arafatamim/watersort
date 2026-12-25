#!/bin/sh
# clang for the handheld, used by build.sh through BLOOD_CC.
exec clang --sysroot="$R36S_SYSROOT" -fuse-ld=lld \
	-isystem "$R36S_SYSROOT/extra/include" -isystem "$R36S_UAPI" -isystem "$R36S_SYSROOT/usr/include/aarch64-linux-gnu" -L"$R36S_ALSA" -Wno-unused-command-line-argument "$@"
