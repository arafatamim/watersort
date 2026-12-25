#!/bin/sh
# clang for 32-bit ARM handhelds, used by build.sh through R36S_SYSROOT_ARMHF.
exec clang --target=armv7-unknown-linux-gnueabihf \
	--sysroot="$R36S_SYSROOT_ARMHF" -fuse-ld=lld \
	-isystem "$R36S_SYSROOT_ARMHF/usr/include/arm-linux-gnueabihf" \
	-L"$R36S_SYSROOT_ARMHF/usr/lib/arm-linux-gnueabihf" \
	-L"$R36S_SYSROOT_ARMHF/lib/arm-linux-gnueabihf" \
	-Wno-unused-command-line-argument "$@"
