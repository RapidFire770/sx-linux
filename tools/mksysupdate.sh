#!/bin/bash
# mksysupdate.sh - make the System Update package and the Store's bundle.
#
# Usage:  tools/mksysupdate.sh STAGE KERNEL VERSION OUTDIR [PACKAGE.tar...]
#
# STAGE is the root file system as tools/mkimage.sh staged it, KERNEL the
# kernel. Writes OUTDIR/sxsys.tar, a package for sxpkg (src/sxpkg) with
# system=yes, and OUTDIR/sx-linux-store.tar.gz holding it and the other
# Store packages given (from tools/mkpkg.sh), which CI puts in the
# nightly release for tools/store-server.py --github.
#
# The update holds the programs and system scripts of this build:
#   sys/<path>           every plain file of the root, except /etc
#   sys/etc/...          only the start-up scripts (rcS, rcK, inittab,
#                        profile): the rest of /etc is the user's settings
#                        (passwd, TZ, hostname, the desktop's files, ...)
#   sys/boot/LINUX.NEW   the kernel, which sxpkg puts in place last
#   sys/boot/SYSLINUX.CFG  the boot menu
# Links (BusyBox's programs) are not in it: sxpkg installs plain files.
#
# Needs: bash, tar, gzip, find.
set -euo pipefail
STAGE=$1
KERNEL=$2
VERSION=$3
OUT=$4
shift 4
TOP=$(cd "$(dirname "$0")/.." && pwd)

pkg=$(mktemp -d)
bundle=$(mktemp -d)
trap 'rm -rf "$pkg" "$bundle"' EXIT
mkdir -p "$pkg/sys/boot" "$pkg/sys/etc/init.d"
(cd "$STAGE" && find . -path ./etc -prune -o -type f -print) |
while read -r f; do
	mkdir -p "$pkg/sys/$(dirname "$f")"
	cp -p "$STAGE/$f" "$pkg/sys/$f"
done
for f in etc/init.d/rcS etc/init.d/rcK etc/inittab etc/profile; do
	cp -p "$STAGE/$f" "$pkg/sys/$f"
done
cp "$KERNEL" "$pkg/sys/boot/LINUX.NEW"
cp "$TOP/boot/syslinux.cfg" "$pkg/sys/boot/SYSLINUX.CFG"
printf 'id=system\nname=System Update\nversion=%s\nsystem=yes\nabout=%s\n' \
	"$VERSION" "Kernel, desktop and programs from GitHub; restart afterwards" \
	> "$pkg/app.txt"
mkdir -p "$OUT"
tar --format=ustar --owner=0 --group=0 -C "$pkg" -cf "$OUT/sxsys.tar" app.txt sys
cp "$OUT/sxsys.tar" "$@" "$bundle/"
tar --format=ustar --owner=0 --group=0 -C "$bundle" -czf "$OUT/sx-linux-store.tar.gz" \
	sxsys.tar $(for p in "$@"; do basename "$p"; done)
echo "System Update $VERSION: $(tar -tf "$OUT/sxsys.tar" | grep -c -v '/$') files," \
	"$(( $(stat -c %s "$OUT/sxsys.tar") / 1024 )) KB"
