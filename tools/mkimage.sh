#!/usr/bin/env bash
#
# Makes the SX-Linux card image from the staged root file system and the
# kernel:  tools/mkimage.sh STAGE_DIR KERNEL OUTPUT.img
#
# Layout (16 heads, 63 sectors a track, like the Book386 BIOS with LBA off):
#   sector 0          MBR with SYSLINUX's boot code
#   63 .. 65519       partition 1, FAT16 "SXBOOT": the kernel and SYSLINUX
#   65520 .. 524159   partition 2, ext4 "sxroot": the root file system
# The image is 256 MB. tools/flash-card.sh adds partition 3 (ext4, /data)
# on the rest of the card. The BIOS only reaches the first 504 MB with LBA
# off, which is why the boot partition comes first.
#
# Needs: sfdisk, mkfs.fat, mtools, syslinux, mke2fs with -d, and root or
# fakeroot (the files must belong to root on the card).
set -euo pipefail

STAGE=$1
KERNEL=$2
IMG=$3
TOP=$(cd "$(dirname "$0")/.." && pwd)

BOOT_START=63
BOOT_SIZE=$((65520 - 63))
ROOT_START=65520
ROOT_SIZE=$((524160 - 65520))
TOTAL=524160

tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT

# Root file system: what build.sh staged, plus our files.
cp -a "$TOP/rootfs/." "$STAGE/"
mkdir -p "$STAGE"/{dev,proc,sys,tmp,run,boot,data,mnt,root,var/log,etc/dropbear}
ln -sfn /run "$STAGE/var/run"
ln -sfn /proc/mounts "$STAGE/etc/mtab"
chmod 1777 "$STAGE/tmp"
chmod 700 "$STAGE/root"
chmod 600 "$STAGE/etc/shadow"
echo "${SX_VERSION:-unknown}" > "$STAGE/etc/sx-version"
echo "${SX_SYSVER:-0}" > "$STAGE/etc/sxsys.ver"	# the Store's System Update

# ext4 features Linux 3.7 can mount (newer mke2fs turns on more).
FEATURES=^metadata_csum,^metadata_csum_seed,^orphan_file,^64bit,^huge_file
mkroot="mke2fs -q -F -t ext4 -O $FEATURES -L sxroot -I 256 -d $STAGE $tmp/root.img $((ROOT_SIZE / 2))"
if [ "$(id -u)" = 0 ]; then
	chown -R 0:0 "$STAGE"
	$mkroot
else
	fakeroot sh -c "chown -R 0:0 '$STAGE' && $mkroot"
fi

# Boot partition: FAT16 with SYSLINUX, the kernel and the boot menu.
dd if=/dev/zero of="$tmp/boot.img" bs=512 count=0 seek=$BOOT_SIZE status=none
mkfs.fat -F 16 -n SXBOOT -h $BOOT_START -g 16/63 "$tmp/boot.img" > /dev/null
mcopy -i "$tmp/boot.img" "$KERNEL" ::/LINUX
mcopy -i "$tmp/boot.img" "$TOP/boot/syslinux.cfg" ::/SYSLINUX.CFG
syslinux --install "$tmp/boot.img"

# The whole image.
rm -f "$IMG"
dd if=/dev/zero of="$IMG" bs=512 count=0 seek=$TOTAL status=none
printf 'label: dos\nunit: sectors\nstart=%d, size=%d, type=6, bootable\nstart=%d, size=%d, type=83\n' \
	$BOOT_START $BOOT_SIZE $ROOT_START $ROOT_SIZE | sfdisk -q "$IMG"
for mbr in /usr/lib/syslinux/mbr/mbr.bin /usr/share/syslinux/mbr.bin /usr/lib/SYSLINUX/mbr.bin; do
	[ -f "$mbr" ] && break
done
dd if="$mbr" of="$IMG" bs=440 count=1 conv=notrunc status=none
dd if="$tmp/boot.img" of="$IMG" bs=512 seek=$BOOT_START conv=notrunc status=none
dd if="$tmp/root.img" of="$IMG" bs=512 seek=$ROOT_START conv=notrunc status=none

ls -l "$IMG"
