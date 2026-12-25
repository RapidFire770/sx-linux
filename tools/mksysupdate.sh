#!/bin/bash
# mksysupdate.sh - make the System Update package and the Store's bundle.
#
# Usage:  tools/mksysupdate.sh files STAGE KERNEL DIR
#         tools/mksysupdate.sh pack DIR OUTDIR [PACKAGE.tar...]
#
# "files" puts the update's files in DIR: STAGE is the root file system as
# build.sh staged it, KERNEL the kernel. build.sh then compares them with
# the last nightly's (tools/keepver.sh) and writes the version into
# DIR/app.txt, before it makes the card image, which holds the version too.
#
# "pack" writes OUTDIR/sxsys.tar, a package for sxpkg (src/sxpkg) with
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
# ones newer than the card's. Left out are Docs:, CI:, Build: and Tests:
# commits, and those that changed nothing of the system, only a Store
# package for example (notes_paths). Without git history there are no
# notes. sxpkg would refuse a package with anything beside app.txt and
# sys/, so the notes stay out of sxsys.tar.
#
# Needs: bash, tar, gzip, find, git (for the notes).
set -euo pipefail
TOP=$(cd "$(dirname "$0")/.." && pwd)

files() {
	local stage=$1 kernel=$2 pkg=$3 f
	rm -rf "$pkg"
	mkdir -p "$pkg/sys/boot" "$pkg/sys/etc/init.d"
	(cd "$stage" && find . -path ./etc -prune -o -type f -print) |
	while read -r f; do
		mkdir -p "$pkg/sys/$(dirname "$f")"
		cp -p "$stage/$f" "$pkg/sys/$f"
	done
	for f in etc/init.d/rcS etc/init.d/rcK etc/inittab etc/profile; do
		cp -p "$stage/$f" "$pkg/sys/$f"
	done
	cp "$kernel" "$pkg/sys/boot/LINUX.NEW"
	cp "$TOP/boot/syslinux.cfg" "$pkg/sys/boot/SYSLINUX.CFG"
	printf 'id=system\nname=System Update\nversion=0\nsystem=yes\nabout=%s\n' \
		"Kernel, desktop and programs from GitHub; restart afterwards" \
		> "$pkg/app.txt"
}

# what the system is made of: a new Store package's folder must be left
# out here too
notes_paths=(boot config patches rootfs src versions.env
	':!src/sxoffice' ':!src/sxmusic' ':!src/sxui/examples' ':!*.md')

notes() {
	git -C "$TOP" rev-parse --git-dir >/dev/null 2>&1 || return 0
	TZ=UTC git -C "$TOP" log --first-parent -n 60 \
		--date=format-local:%y%m%d.%H%M --format='%H %cd %P' |
	while read -r line; do
		set -- $line
		# a merge: the commits it brought; else the commit itself
		git -C "$TOP" log --no-merges --full-history --format=%s \
			"${3:+$3..}$1" -- "${notes_paths[@]}" |
		while IFS= read -r t; do
			printf '%s|%s\n' "$2" "$t"
		done
	done | grep -v -E '^[^|]*\|(Docs|CI|Build|Tests?):' || true
}

pack() {
	local pkg=$1 out=$2 bundle p
	shift 2
	mkdir -p "$out"
	notes > "$out/sxsys.txt"
	tar --format=ustar --owner=0 --group=0 -C "$pkg" -cf "$out/sxsys.tar" app.txt sys
	bundle=$(mktemp -d)
	cp "$out/sxsys.tar" "$out/sxsys.txt" "$@" "$bundle/"
	tar --format=ustar --owner=0 --group=0 -C "$bundle" -czf "$out/sx-linux-store.tar.gz" \
		sxsys.tar sxsys.txt $(for p in "$@"; do basename "$p"; done)
	rm -rf "$bundle"
	echo "System Update $(sed -n 's/^version=//p' "$pkg/app.txt"):" \
		"$(tar -tf "$out/sxsys.tar" | grep -c -v '/$') files," \
		"$(( $(stat -c %s "$out/sxsys.tar") / 1024 )) KB, $(wc -l < "$out/sxsys.txt") notes"
}

case "${1:-}" in
files) shift; files "$@" ;;
pack) shift; pack "$@" ;;
*) sed -n '4,5p' "$0" >&2; exit 1 ;;
esac
