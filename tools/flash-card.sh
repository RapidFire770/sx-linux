#!/usr/bin/env bash
#
# Writes the SX-Linux image to a CF card on Linux and adds the FAT32 data
# partition (/data) on the rest of the card.
#
#   sudo tools/flash-card.sh sx-linux.img[.gz] /dev/sdX
#
# Everything on the card is replaced. Needs: dd, sfdisk, mkfs.fat,
# blockdev, partprobe (or a re-plugged card).
set -euo pipefail

IMG=${1:?usage: flash-card.sh IMAGE[.gz] /dev/sdX}
DEV=${2:?usage: flash-card.sh IMAGE[.gz] /dev/sdX}
DATA_START=524160	# first sector after the image (see tools/mkimage.sh)

[ -b "$DEV" ] || { echo "$DEV is not a disk." >&2; exit 1; }
case "$DEV" in *[0-9]) echo "Give the whole card (/dev/sdX), not a partition." >&2; exit 1 ;; esac
if grep -q "^$DEV" /proc/mounts; then
	echo "$DEV is mounted; unmount it first." >&2
	exit 1
fi
size=$(blockdev --getsz "$DEV")
[ "$size" -gt $((DATA_START + 65536)) ] || { echo "The card is too small (needs more than 288 MB)." >&2; exit 1; }

echo "Writing $IMG to $DEV ($((size / 2048)) MB). Everything on it will be lost."
printf 'Type yes to go on: '
read -r answer
[ "$answer" = yes ] || exit 1

case "$IMG" in
*.gz) gunzip -c "$IMG" | dd of="$DEV" bs=1M conv=fsync status=progress ;;
*) dd if="$IMG" of="$DEV" bs=1M conv=fsync status=progress ;;
esac

echo "Adding the data partition"
echo "start=$DATA_START, type=c" | sfdisk -q --append "$DEV"
partprobe "$DEV" 2>/dev/null || blockdev --rereadpt "$DEV" || true
sleep 2
part=${DEV}3
case "$DEV" in *mmcblk*|*nvme*|*loop*) part=${DEV}p3 ;; esac
mkfs.fat -F 32 -n SXDATA -I "$part" > /dev/null
sync
echo "Done. Put the card in the Book386 and switch it on."
