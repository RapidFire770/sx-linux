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
# OUTDIR/sxsys.txt (also in the bundle) holds the notes the Store shows
# before an update, newest first, one "VERSION|title" line per change:
# the titles of the commits that each merge into main brought (or of a
# commit made on main itself), with the merge's time as the version, in
# the same yymmdd.HHMM form as /etc/sxsys.ver, so the Store lists the
# ones newer than the card's. Docs:, CI:, Build: and Tests: commits are
# left out. Without git history there are no notes. sxpkg would refuse a
# package with anything beside app.txt and sys/, so the notes stay out
# of sxsys.tar.
#
# Needs: bash, tar, gzip, find, git (for the notes).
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
notes() {
	git -C "$TOP" rev-parse --git-dir >/dev/null 2>&1 || return 0
	TZ=UTC git -C "$TOP" log --first-parent -n 60 \
		--date=format-local:%y%m%d.%H%M --format='%H %cd %P|%s' |
	while IFS= read -r line; do
		subj=${line#*|}
		set -- ${line%%|*}
		if [ $# -gt 3 ]; then	# a merge: the commits it brought
			git -C "$TOP" log --no-merges --format=%s "$3..$1" |
			while IFS= read -r t; do
				printf '%s|%s\n' "$2" "$t"
			done
		else
			printf '%s|%s\n' "$2" "$subj"
		fi
	done | grep -v -E '^[^|]*\|(Docs|CI|Build|Tests?):' || true
}
notes > "$OUT/sxsys.txt"
tar --format=ustar --owner=0 --group=0 -C "$pkg" -cf "$OUT/sxsys.tar" app.txt sys
cp "$OUT/sxsys.tar" "$OUT/sxsys.txt" "$@" "$bundle/"
tar --format=ustar --owner=0 --group=0 -C "$bundle" -czf "$OUT/sx-linux-store.tar.gz" \
	sxsys.tar sxsys.txt $(for p in "$@"; do basename "$p"; done)
echo "System Update $VERSION: $(tar -tf "$OUT/sxsys.tar" | grep -c -v '/$') files," \
	"$(( $(stat -c %s "$OUT/sxsys.tar") / 1024 )) KB, $(wc -l < "$OUT/sxsys.txt") notes"
