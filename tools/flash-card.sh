#!/usr/bin/env bash
# flash-card.sh - write SX-Linux to a CF card for the Book386, on Linux.
#
#   tools/flash-card.sh                  newest nightly image, pick the card
#   tools/flash-card.sh my.img           a local image (.img or .img.gz)
#
# Options:
#   --device /dev/sdX   use this card instead of asking
#   --no-data           don't add the /data partition afterwards
#   --yes               don't ask before writing (with --device only)
#
# It lists only removable or USB disks, never the disk your system runs
# from, shows the card's size and model, and asks you to type its name
# before anything is written. It unmounts the card, writes the image,
# reads the card back to check it, adds the /data partition (ext4) on the
# rest of the card and ejects it.
#
# The nightly comes from the GitHub release. While the repo is private,
# that needs the GitHub CLI (gh) signed in to your account.
#
# Needs: lsblk, dd, cmp, curl or gh (for downloads), sfdisk and mkfs.ext4
# (packages util-linux and e2fsprogs). It asks for sudo when it needs
# to write.
set -euo pipefail

REPO=RapidFire770/sx-linux
NAME=sx-linux.img.gz
DATA_START=524160	# first sector after the image (see tools/mkimage.sh)
DATA_MIN=131072		# don't bother with a /data smaller than 64 MB
# How /data is formatted: only features Linux 3.7 has (a new mkfs.ext4
# turns on others by itself, and an old one doesn't know their names to
# turn them off), a small journal, an inode for every 32 KB, and 1% kept
# for root. Without uninit_bg the inode tables are written here, not by
# the laptop in its first hours.
EXT4=(-q -F -L sxdata -m 1 -i 32768 -I 256 -J size=8
	-O none,has_journal,ext_attr,dir_index,filetype,extent,flex_bg,sparse_super,large_file,dir_nlink,extra_isize)

image=""
device=""
data=1
assume_yes=0

die() { echo "flash-card: $*" >&2; exit 1; }

while [ $# -gt 0 ]; do
	case $1 in
	--device) device=${2:-}; shift 2 ;;
	--device=*) device=${1#*=}; shift ;;
	--no-data|--no-expand) data=0; shift ;;
	--yes|-y) assume_yes=1; shift ;;
	-h|--help) sed -n '2,24p' "$0" | sed 's/^# \{0,1\}//'; exit 0 ;;
	-*) die "unknown option $1 (see --help)" ;;
	*) image=$1; shift ;;
	esac
done
[ $assume_yes = 1 ] && [ -z "$device" ] && die "--yes needs --device"

# run a command as root, through sudo when we aren't root already
as_root() {
	if [ "$(id -u)" = 0 ]; then "$@"; else sudo "$@"; fi
}

# ---------- the image ----------

work=$(mktemp -d "${TMPDIR:-/tmp}/sx-flash.XXXXXX")
trap 'rm -rf "$work"' EXIT

if [ -z "$image" ]; then
	echo "Downloading the newest $NAME ..."
	url=https://github.com/$REPO/releases/download/nightly/$NAME
	if ! curl -fsL --progress-bar -o "$work/$NAME" "$url" 2>/dev/null; then
		# a private repo's releases need a signed-in download
		command -v gh > /dev/null ||
			die "download failed. While the repo is private, install the GitHub CLI (gh) and run 'gh auth login', or give a downloaded image."
		gh release download nightly -R "$REPO" -p "$NAME" -O "$work/$NAME" --clobber ||
			die "download failed (gh release download nightly -R $REPO)"
	fi
	image=$work/$NAME
fi
[ -f "$image" ] || die "no such image: $image"
shown=$(basename "$image")
case $image in
*.gz)
	shown=${shown%.gz}
	echo "Unpacking $(basename "$image") ..."
	gunzip -c "$image" > "$work/card.img" || die "can't unpack $image"
	image=$work/card.img
	;;
esac
img_bytes=$(stat -c %s "$image")
[ "$img_bytes" -ge 1048576 ] || die "$image is too small to be an SX-Linux image"
# An SX-Linux image is an MBR (55 AA) with a FAT16 boot partition (type 06)
# and a Linux root partition (type 83).
byte() { dd if="$image" bs=1 skip="$1" count="$2" 2>/dev/null | od -An -tx1 | tr -d ' \n'; }
[ "$(byte 510 2)" = 55aa ] && [ "$(byte 450 1)" = 06 ] && [ "$(byte 466 1)" = 83 ] ||
	die "$image doesn't look like an SX-Linux card image"
echo "Image: $shown, $((img_bytes / 1048576)) MB"

# ---------- the card ----------

# disks that hold a mounted system path, which we never offer
system_disks() {
	lsblk -lnpo NAME,PKNAME,MOUNTPOINTS 2>/dev/null |
	awk '$3 ~ /^(\/|\/boot.*|\/home|\/usr|\/var|\[SWAP\])$/ { print ($2 != "" ? $2 : $1) }' |
	sort -u
}

disk_line() {	# "size  model  (transport)" for a disk
	lsblk -dnpo SIZE,MODEL,TRAN "$1" 2>/dev/null | sed 's/  */ /g; s/^ //'
}

if [ -z "$device" ]; then
	mapfile -t sys < <(system_disks)
	cands=()
	while read -r dname rm tran type size; do
		[ "$type" = disk ] || continue
		[ "$rm" = 1 ] || [ "$tran" = usb ] || [[ $dname == /dev/mmcblk* ]] || continue
		[ "$size" -gt 0 ] || continue					# empty reader slot
		[ "$size" -le $((512 * 1024 * 1024 * 1024)) ] || continue	# > 512 GB: not a CF card
		skip=0
		for s in "${sys[@]}"; do [ "$s" = "$dname" ] && skip=1; done
		[ $skip = 0 ] && cands+=("$dname")
	done < <(lsblk -dnbpo NAME,RM,TRAN,TYPE,SIZE | awk '{ if (NF == 4) print $1, $2, "-", $3, $4; else print }')

	[ ${#cands[@]} -gt 0 ] ||
		die "no card found. Put the CF card in the reader, wait a moment, and try again."
	echo
	echo "Cards found:"
	i=1
	for d in "${cands[@]}"; do
		printf '  %d) %-14s %s\n' $i "$d" "$(disk_line "$d")"
		i=$((i + 1))
	done
	if [ ${#cands[@]} = 1 ]; then
		device=${cands[0]}
	else
		read -rp "Which card? (1-${#cands[@]}) " n
		[[ $n =~ ^[0-9]+$ ]] && [ "$n" -ge 1 ] && [ "$n" -le ${#cands[@]} ] ||
			die "no card picked, nothing written"
		device=${cands[$((n - 1))]}
	fi
fi

testing=0
if [ -b "$device" ]; then
	for s in $(system_disks); do
		[ "$s" = "$device" ] && die "$device holds your running system, refusing"
	done
	case $device in
	*[0-9]) [[ $device == /dev/mmcblk* || $device == /dev/loop* ]] ||
		die "give the whole card (like /dev/sdb), not a partition" ;;
	esac
	card_bytes=$(lsblk -dnbo SIZE "$device")
elif [ -f "$device" ]; then
	testing=1		# a plain file stands in for a card (tests)
	card_bytes=$(stat -c %s "$device")
else
	die "$device is not a disk"
fi
[ "$card_bytes" -ge "$img_bytes" ] ||
	die "$device is smaller ($((card_bytes / 1048576)) MB) than the image"

echo
echo "About to write $shown to:"
echo "    $device  $( [ $testing = 1 ] && echo "(file)" || disk_line "$device")"
echo "Everything on it will be erased."
if [ $assume_yes = 0 ]; then
	read -rp "Type the card's name ($(basename "$device")) to go on: " ans
	[ "$ans" = "$(basename "$device")" ] || [ "$ans" = "$device" ] ||
		die "not confirmed, nothing written"
fi

unmount_card() {
	[ $testing = 0 ] || return 0
	for p in $(lsblk -lnpo NAME,MOUNTPOINTS "$device" | awk 'NF > 1 { print $1 }'); do
		echo "Unmounting $p"
		as_root umount "$p" || die "can't unmount $p; close any window showing it"
	done
}

# ---------- write ----------

unmount_card
echo "Writing ..."
if [ $testing = 1 ]; then
	dd if="$image" of="$device" bs=1M conv=notrunc,fsync status=progress
else
	as_root dd if="$image" of="$device" bs=1M conv=fsync oflag=direct status=progress
fi
sync

echo "Checking what was written ..."
if [ $testing = 0 ]; then
	as_root blockdev --flushbufs "$device" 2>/dev/null || true
	as_root cmp -n "$img_bytes" "$image" "$device" ||
		die "the card doesn't read back the same as the image; try another card or reader"
else
	cmp -n "$img_bytes" "$image" "$device" || die "read-back check failed"
fi
echo "Card verified."

# ---------- data partition ----------

if [ $data = 1 ]; then
	data_sectors=$((card_bytes / 512 - DATA_START))
	if ! command -v sfdisk > /dev/null || ! command -v mkfs.ext4 > /dev/null; then
		echo "Skipping /data: install util-linux and e2fsprogs for it."
	elif [ $data_sectors -lt $DATA_MIN ]; then
		echo "The card is too small for a /data partition, skipping it."
	else
		echo "Adding the /data partition (ext4) on the rest of the card ($((data_sectors / 2048)) MB) ..."
		if [ $testing = 1 ]; then
			echo "start=$DATA_START, type=83" | sfdisk -q --append "$device"
			mkfs.ext4 "${EXT4[@]}" -E offset=$((DATA_START * 512)) "$device" $((data_sectors / 2))k
		else
			as_root blockdev --rereadpt "$device" 2>/dev/null || true
			sleep 1
			unmount_card	# the desktop may have mounted the new partitions
			echo "start=$DATA_START, type=83" | as_root sfdisk -q --append "$device"
			as_root partprobe "$device" 2>/dev/null || as_root blockdev --rereadpt "$device" 2>/dev/null || true
			sleep 2
			part=${device}3
			[[ $device == /dev/mmcblk* || $device == /dev/loop* ]] && part=${device}p3
			unmount_card
			if [ -b "$part" ]; then
				as_root mkfs.ext4 "${EXT4[@]}" "$part"
			else
				# no partition device yet (no udev): format it in place
				as_root mkfs.ext4 "${EXT4[@]}" -E offset=$((DATA_START * 512)) "$device" $((data_sectors / 2))k
			fi
		fi
	fi
fi

# ---------- done ----------

sync
if [ $testing = 0 ]; then
	if command -v udisksctl > /dev/null; then
		udisksctl power-off -b "$device" > /dev/null 2>&1 || as_root eject "$device" 2>/dev/null || true
	else
		as_root eject "$device" 2>/dev/null || true
	fi
	echo "Done. You can take the card out and put it in the Book386."
else
	echo "Done."
fi
