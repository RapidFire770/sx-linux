#!/usr/bin/env bash
#
# Builds SX-Linux: fetches gray386linux at the pinned commit, builds the
# C library, BusyBox, Dropbear, our programs and the kernel, then makes
# the 256 MB card image out/sx-linux.img.
#
#   ./build.sh            everything
#   ./build.sh fetch      fetch the upstream trees only
#   ./build.sh kernel     rebuild the kernel (after fetch)
#   ./build.sh userland   rebuild musl, BusyBox, Dropbear and src/
#   ./build.sh image      rebuild only the card image, the Store packages and
#                         the kit for writing programs
#
# Needs: gcc with 32-bit support (gcc-multilib), make, git, flex, bison,
# bc, autoconf, mtools, dosfstools, e2fsprogs (mke2fs -d), syslinux,
# fdisk (sfdisk), fakeroot unless run as root. The kernel needs GCC 4.9:
# set KERNEL_CC to one, or have nix, which builds it from the pinned
# nixpkgs (see versions.env).
#
# SX_PREV_STORE is the last nightly's sx-linux-store.tar.gz (by default the
# one in out/, from the build before): what didn't change since then keeps
# its version, so the Store doesn't offer it as an update.
set -euo pipefail

TOP=$(cd "$(dirname "$0")" && pwd)
. "$TOP/versions.env"
W=$TOP/work
OUT=$TOP/out
GRAY=$W/gray386linux/src
SYSROOT=$W/sysroot		# musl, kernel headers and the cross wrappers
STAGE=$W/rootfs			# the root file system before it becomes ext4
KDIR=$GRAY/linux-3.7.10
JOBS=$(nproc)

# Flags for everything that runs on the Book386 (from gray386linux).
I386_CFLAGS="-m32 -march=i386 -mtune=i386 -fcf-protection=none -fno-stack-protector -fomit-frame-pointer -fno-pic -mno-mmx -mno-sse -Os"

log() { printf '\n=== %s\n' "$*"; }

# merge_config BASE FRAGMENT...: BASE with every symbol the fragments set
# replaced by the fragments' value. (BusyBox's kconfig ignores a symbol
# set twice instead of taking the later value, so we can't just append.)
merge_config() {
	local base=$1
	shift
	awk '
		FNR == NR || FILENAME != ARGV[ARGC - 1] { }
		{
			sym = ""
			if (match($0, /^CONFIG_[A-Za-z0-9_]+=/)) sym = substr($0, 1, RLENGTH - 1)
			else if (match($0, /^# CONFIG_[A-Za-z0-9_]+ is not set/)) { sym = $2 }
		}
		FILENAME == ARGV[1] { if (sym != "") { line[++n] = $0; key[n] = sym } else { line[++n] = $0; key[n] = "" } next }
		sym != "" { new[sym] = $0; order[++m] = sym }
		END {
			for (i = 1; i <= n; i++) if (key[i] == "" || !(key[i] in new)) print line[i]
			for (i = 1; i <= m; i++) if (!(order[i] in done)) { print new[order[i]]; done[order[i]] = 1 }
		}' "$base" "$@"
}

# The time of the last commit that changed these files (seconds since
# 1970), or 0 outside git. Builds stamp it instead of the time they run,
# so the same sources give the same files, which the System Update then
# leaves alone on the card.
input_time() {
	local t
	t=$(cd "$TOP" && git log -1 --format=%ct -- "$@" 2>/dev/null || true)
	echo "${t:-0}"
}

fetch() {
	log "Fetching gray386linux $GRAY386_COMMIT"
	if [ ! -d "$W/gray386linux/.git" ]; then
		mkdir -p "$W/gray386linux"
		git -C "$W/gray386linux" init -q
		git -C "$W/gray386linux" remote add origin "$GRAY386_REPO"
	fi
	if ! git -C "$W/gray386linux" cat-file -e "$GRAY386_COMMIT^{commit}" 2>/dev/null; then
		git -C "$W/gray386linux" fetch -q --depth 1 origin "$GRAY386_COMMIT"
	fi
	git -C "$W/gray386linux" checkout -q --force "$GRAY386_COMMIT"
	git -C "$W/gray386linux" clean -q -fdx
	rm -f "$W/busybox.orig" "$W/kernel.orig"
	log "Applying patches"
	for p in "$TOP"/patches/linux/*.patch; do
		[ -e "$p" ] || continue
		echo "  $(basename "$p")"
		(cd "$KDIR" && patch -p1 -s --forward < "$p")
	done
}

# GCC 4.9 for the kernel (newer GCCs can't build Linux 3.7).
kernel_cc() {
	if [ -n "${KERNEL_CC:-}" ]; then
		echo "$KERNEL_CC"
		return
	fi
	if [ ! -x "$W/gcc49/bin/gcc" ]; then
		command -v nix-build > /dev/null || {
			echo "Need GCC 4.9: set KERNEL_CC or install nix." >&2
			exit 1
		}
		if [ ! -d "$W/nixpkgs/.git" ]; then
			git init -q "$W/nixpkgs"
			git -C "$W/nixpkgs" remote add origin "$NIXPKGS_REPO"
		fi
		if ! git -C "$W/nixpkgs" cat-file -e "$NIXPKGS_COMMIT^{commit}" 2>/dev/null; then
			git -C "$W/nixpkgs" fetch -q --depth 1 origin "$NIXPKGS_COMMIT"
		fi
		git -C "$W/nixpkgs" checkout -q --force "$NIXPKGS_COMMIT"
		nix-build "$W/nixpkgs" -A gcc49 -o "$W/gcc49" >&2
	fi
	echo "$W/gcc49/bin/gcc"
}

# Wrappers so musl-gcc and BusyBox's "musl-" cross prefix make 32-bit code
# with the host's 64-bit binutils. Written as new files: never write through
# a symlink here, it would overwrite the host's tools.
wrappers() {
	mkdir -p "$SYSROOT/bin"
	rm -f "$SYSROOT"/bin/musl-*
	printf '#!/bin/sh\nexec as --32 "$@"\n' > "$SYSROOT/bin/musl-as"
	printf '#!/bin/sh\nexec ld -m elf_i386 "$@"\n' > "$SYSROOT/bin/musl-ld"
	for t in ar nm objcopy objdump ranlib readelf size strip; do
		printf '#!/bin/sh\nexec %s "$@"\n' "$t" > "$SYSROOT/bin/musl-$t"
	done
	chmod 755 "$SYSROOT"/bin/musl-*
}

userland() {
	local kcc
	kcc=$(kernel_cc)
	log "Kernel headers"
	make -C "$KDIR" -s ARCH=i386 CC="$kcc" HOSTCC="$kcc" headers_install INSTALL_HDR_PATH="$SYSROOT" > /dev/null

	log "musl"
	wrappers
	(cd "$GRAY/musl-1.2.6" &&
		{ make -s distclean > /dev/null 2>&1 || true; } &&
		CC=gcc CFLAGS="$I386_CFLAGS" LDFLAGS=-m32 ./configure --target=i386 --prefix="$SYSROOT" --syslibdir="$SYSROOT/lib" > /dev/null &&
		make -s -j"$JOBS" AR=ar RANLIB=ranlib &&
		make -s install > /dev/null)
	# musl-gcc must ask gcc for 32-bit code and ld for 32-bit output.
	sed -i 's|exec "${REALGCC:-gcc}" "$@"|exec "${REALGCC:-gcc}" -m32 "$@"|' "$SYSROOT/bin/musl-gcc"
	sed -i '/^\*link:/{n;s|^\(-m elf_i386 \)\{0,1\}|-m elf_i386 |}' "$SYSROOT/lib/musl-gcc.specs"

	log "BusyBox"
	rm -rf "$STAGE"
	mkdir -p "$STAGE"
	local bb=$GRAY/busybox-1.36.1
	{
		echo "CONFIG_CROSS_COMPILER_PREFIX=\"$SYSROOT/bin/musl-\""
		echo "CONFIG_SYSROOT=\"$SYSROOT\""
		echo "CONFIG_PREFIX=\"$STAGE\""
		echo "CONFIG_EXTRA_CFLAGS=\"$I386_CFLAGS -Wa,-mtune=generic32 -I$SYSROOT/include\""
	} > "$W/busybox.paths"
	[ -f "$W/busybox.orig" ] || cp "$bb/.config" "$W/busybox.orig"
	merge_config "$W/busybox.orig" "$TOP/config/busybox.fragment" "$W/busybox.paths" > "$bb/.config"
	# BusyBox puts its build time in its banner (see input_time)
	export SOURCE_DATE_EPOCH
	SOURCE_DATE_EPOCH=$(input_time versions.env config/busybox.fragment)
	{ yes '' || true; } | make -C "$bb" -s oldconfig > /dev/null
	make -C "$bb" -s -j"$JOBS" > "$W/busybox.log" 2>&1 || { tail -30 "$W/busybox.log"; exit 1; }
	make -C "$bb" -s install > /dev/null

	log "Dropbear"
	(cd "$GRAY/dropbear-2026.94" &&
		autoconf && autoheader &&
		CC="$SYSROOT/bin/musl-gcc" CFLAGS="$I386_CFLAGS" LDFLAGS="-static" \
		./configure --enable-static --enable-bundled-libtom \
			--disable-syslog --disable-harden --disable-zlib --disable-shadow \
			--disable-utmp --disable-utmpx --disable-wtmp --disable-wtmpx \
			--disable-loginfunc --disable-lastlog --prefix=/usr > /dev/null &&
		cp "$TOP/config/dropbear-localoptions.h" localoptions.h &&
		make -s -j"$JOBS" PROGRAMS="dropbear dbclient dropbearkey scp" MULTI=1 > "$W/dropbear.log" 2>&1 ||
			{ tail -30 "$W/dropbear.log"; exit 1; })
	mkdir -p "$STAGE/usr/bin" "$STAGE/usr/sbin"
	install -m 755 "$GRAY/dropbear-2026.94/dropbearmulti" "$STAGE/usr/bin/dropbearmulti"
	"$SYSROOT/bin/musl-strip" "$STAGE/usr/bin/dropbearmulti"
	ln -sf ../bin/dropbearmulti "$STAGE/usr/sbin/dropbear"
	for p in dbclient ssh dropbearkey scp; do ln -sf dropbearmulti "$STAGE/usr/bin/$p"; done

	log "Our programs"
	# Store packages (src/sxmusic, src/sxoffice, src/sxui/examples) go to $W/pkg, not on
	# the card; image packs them
	rm -rf "$W/pkg"
	# the display server and the library for programs first: the others
	# link with their libraries
	local done_already=" "
	for p in sxwin sxui $(ls "$TOP/src"); do
		case "$done_already" in *" $p "*) continue ;; esac
		done_already="$done_already$p "
		[ -f "$TOP/src/$p/Makefile" ] || continue
		echo "  $p"
		# clean first: objects left by a host test build are 64-bit
		make -C "$TOP/src/$p" -s clean
		make -C "$TOP/src/$p" -s CC="$SYSROOT/bin/musl-gcc" CFLAGS="$I386_CFLAGS" \
			SYSROOT="$SYSROOT" DESTDIR="$STAGE" PKGDIR="$W/pkg" install
	done
}

kernel() {
	local kcc
	kcc=$(kernel_cc)
	log "Kernel"
	# The same kernel sources give the same LINUX, byte for byte (see
	# input_time): no build time, count, user or host name in it.
	export KBUILD_BUILD_TIMESTAMP KBUILD_BUILD_VERSION=1 \
		KBUILD_BUILD_USER=sx KBUILD_BUILD_HOST=sx-linux
	KBUILD_BUILD_TIMESTAMP=$(TZ=UTC date -d "@$(input_time versions.env \
		patches/linux config/kernel.fragment)" '+%Y-%m-%d %H:%M UTC')
	[ -f "$W/kernel.orig" ] || cp "$KDIR/.config" "$W/kernel.orig"
	merge_config "$W/kernel.orig" "$TOP/config/kernel.fragment" > "$KDIR/.config"
	make -C "$KDIR" -s ARCH=i386 CC="$kcc" HOSTCC="$kcc" olddefconfig > /dev/null 2>&1
	make -C "$KDIR" -j"$JOBS" ARCH=i386 CC="$kcc" HOSTCC="$kcc" bzImage > "$W/kernel.log" 2>&1 ||
		{ tail -30 "$W/kernel.log"; exit 1; }
	mkdir -p "$OUT"
	cp "$KDIR/arch/x86/boot/bzImage" "$OUT/LINUX"
	ls -l "$OUT/LINUX"
}

image() {
	local prev=${SX_PREV_STORE:-$OUT/sx-linux-store.tar.gz} ver sysver d id
	log "Versions"
	# The Store offers an update when a version isn't the one on the card.
	# What changed gets the commit time (UTC), what is the same as in the
	# last nightly keeps its version (tools/keepver.sh).
	rm -rf "$W/prev" "$W/sxsys"
	mkdir -p "$W/prev"
	if [ -f "$prev" ]; then
		tar -xzf "$prev" -C "$W/prev"
	else
		echo "  no earlier build to compare with ($prev)"
	fi
	ver=$(TZ=UTC git -C "$TOP" log -1 --format=%cd --date=format-local:%y%m%d.%H%M 2>/dev/null ||
		date -u +%y%m%d.%H%M)
	for d in "$W"/pkg/*/; do
		[ -f "$d/app.txt" ] || continue
		id=$(basename "$d")
		sed -i "s/^version=.*/version=$("$TOP/tools/keepver.sh" "$d" "$W/prev/$id.tar" "$ver")/" "$d/app.txt"
		echo "  $id $(sed -n 's/^version=//p' "$d/app.txt")"
	done
	# our files for the root, over what userland put there
	cp -a "$TOP/rootfs/." "$STAGE/"
	# The System Update brings plain files only, so a card it updates
	# would miss commands (BusyBox links) added since it was written: rcS
	# makes the links in this list that are missing.
	mkdir -p "$STAGE/usr/share/sxsys"
	(cd "$STAGE" && find . \( -path ./etc -o -path ./var/run \) -prune -o -type l -printf '%P %l\n' |
		LC_ALL=C sort) > "$STAGE/usr/share/sxsys/links.txt"
	"$TOP/tools/mksysupdate.sh" files "$STAGE" "$OUT/LINUX" "$W/sxsys"
	# the card keeps this one in /etc/sxsys.ver
	sysver=$("$TOP/tools/keepver.sh" "$W/sxsys" "$W/prev/sxsys.tar" "$ver")
	sed -i "s/^version=.*/version=$sysver/" "$W/sxsys/app.txt"
	echo "  system $sysver"
	log "Card image"
	SX_SYSVER=$sysver \
	SX_VERSION=$(git -C "$TOP" describe --always --dirty 2>/dev/null || echo unknown) \
		"$TOP/tools/mkimage.sh" "$STAGE" "$OUT/LINUX" "$OUT/sx-linux.img"
	log "Store packages"
	local pkgs=()
	for d in "$W"/pkg/*/; do
		[ -f "$d/app.txt" ] || continue
		"$TOP/tools/mkpkg.sh" "$d" "$OUT/$(basename "$d").tar"
		pkgs+=("$OUT/$(basename "$d").tar")
	done
	log "System Update"
	"$TOP/tools/mksysupdate.sh" pack "$W/sxsys" "$OUT" "${pkgs[@]}"
	log "Kit for writing programs"
	"$TOP/tools/mksdk.sh" "$SYSROOT" "$STAGE" "$ver" "$OUT/sx-linux-sdk.tar.gz"
}

case "${1:-all}" in
fetch) fetch ;;
kernel) kernel ;;
userland) userland ;;
image) image ;;
all) fetch; userland; kernel; image ;;
*) sed -n '2,15p' "$0"; exit 1 ;;
esac
