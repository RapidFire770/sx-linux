#!/bin/bash
# mksdk.sh - makes the kit for writing desktop programs on a Linux PC.
#
#	tools/mksdk.sh SYSROOT ROOTFS VERSION OUT.tar.gz
#
# SYSROOT has musl and our libraries, ROOTFS the programs of the card (both
# from build.sh). The kit has the compiler wrapper (bin/sxcc), the preview
# (bin/sxpreview, with the display server and the desktop in preview/), the
# headers and libraries, the guide and the examples. build.sh runs it.
set -euo pipefail
sysroot=$1 rootfs=$2 version=$3 out=$4
top=$(cd "$(dirname "$0")/.." && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
kit=$tmp/sx-linux-sdk
mkdir -p "$kit"/{bin,include,lib,preview,examples}

install -m 755 "$top"/tools/sdk/{sxcc,sxpreview,sxicon} "$kit/bin/"
install -m 755 "$top/tools/mkpkg.sh" "$kit/bin/mkpkg"
install -m 755 "$rootfs"/usr/bin/{sxwin,sxwtest,sxdesk,sxmsg} "$kit/preview/"
install -m 644 "$top/docs/Programming.md" "$kit/"
install -m 644 "$top"/src/sxui/examples/*.{c,txt} "$kit/examples/"
echo "$version" > "$kit/VERSION"

cp -r "$sysroot/include/." "$kit/include/"
for f in crt1.o crti.o crtn.o libc.a libm.a libpthread.a librt.a libdl.a \
	libutil.a libcrypt.a libresolv.a libxnet.a libnano-X.a libsxui.a; do
	install -m 644 "$sysroot/lib/$f" "$kit/lib/"
done
# gcc's helpers for 32-bit code, so the PC needs no gcc-multilib
install -m 644 "$("$sysroot/bin/musl-gcc" -print-libgcc-file-name)" "$kit/lib/libgcc.a"

tar -C "$tmp" --owner=0 --group=0 --sort=name --mtime='2026-01-01 00:00 UTC' \
	-cf - sx-linux-sdk | gzip -9n > "$out"
echo "$out: $(($(stat -c %s "$out") / 1024)) KB"
