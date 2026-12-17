#!/bin/sh
# build-qemu.sh - build a qemu-system-i386 that has a CH375B USB chip
# (tests/ch375/ch375.c), for testing the USB disk driver without the laptop,
# and the M6117 chipset's watchdog (tests/m6117/m6117.c, -device m6117),
# for testing Restart.
#
# Usage:  tests/ch375/build-qemu.sh [DIR]     (default DIR: ~/qemu-ch375)
#
# Clones QEMU (the version of the system's qemu-system-i386 if there is
# one, else 8.2.2) into DIR, adds the devices next to isa-debugcon and builds
# only the i386 system emulator, no graphics or sound back ends besides the
# WAV file one. Takes about 10 minutes on 4 cores. The result is
# DIR/build/qemu-system-i386; use it with -L /usr/share/seabios (or the
# system QEMU's BIOS directory) and
#     -device ch375,iobase=0x260,file=stick.img
# Needs: git, ninja, python3 (with tomllib), libglib2.0-dev, libpixman-1-dev,
# libslirp-dev (for -netdev user), gcc. Copied from SX-ELKS; plugins are
# off because QEMU 8.2.2's configure fails with them in a fresh tree.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
dir=${1:-$HOME/qemu-ch375}
ver=$(qemu-system-i386 --version 2>/dev/null | sed -n 's/.*version \([0-9.]*\).*/\1/p' | head -1)
ver=${ver:-8.2.2}
if [ ! -d "$dir/.git" ]; then
    git clone -q --depth 1 -b "v$ver" https://github.com/qemu/qemu.git "$dir"
fi
for f in "$here/ch375.c" "$here/../m6117/m6117.c"; do
    b=$(basename "$f")
    cp "$f" "$dir/hw/misc/$b"
    grep -q "$b" "$dir/hw/misc/meson.build" ||
        echo "system_ss.add(when: 'CONFIG_ISA_DEBUG', if_true: files('$b'))" >> "$dir/hw/misc/meson.build"
done
mkdir -p "$dir/build"
cd "$dir/build"
[ -f build.ninja ] ||
    ../configure --target-list=i386-softmmu --disable-docs --disable-werror \
        --disable-gtk --disable-sdl --disable-vnc --disable-opengl --disable-plugins
ninja qemu-system-i386
echo "$dir/build/qemu-system-i386"
