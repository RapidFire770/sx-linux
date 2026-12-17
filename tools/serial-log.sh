#!/usr/bin/env bash
#
# Shows and saves what the Book386 sends to its serial port (COM1), with
# the PC's time in front of each line. SX-Linux sends its kernel messages
# there at 115200 baud, including the state of the interrupt controllers,
# the keyboard controller and the CF card just before each restart (see
# patches/linux/0002-restart-steps.patch). If the BIOS then hangs, the
# last lines are what it was given.
#
#   tools/serial-log.sh [DEVICE] [FILE]
#
# DEVICE is the USB serial adapter (default /dev/ttyUSB0); FILE defaults
# to book386-serial-DATE.log. Needs a null-modem cable. Ctrl+C stops.
# Needs: stty, date (coreutils). Run with sudo, or be in the dialout group.
set -euo pipefail

dev=${1:-/dev/ttyUSB0}
file=${2:-book386-serial-$(date +%Y%m%d-%H%M%S).log}
[ -c "$dev" ] || { echo "No serial port $dev. Is the adapter plugged in? (ls /dev/ttyUSB*)" >&2; exit 1; }
stty -F "$dev" 115200 cs8 -cstopb -parenb -crtscts -ixon raw -echo
echo "Listening on $dev at 115200 baud, saving to $file. Ctrl+C stops."
while IFS= read -r line; do
	printf '%s %s\n' "$(date +%H:%M:%S)" "${line%$'\r'}"
done < "$dev" | tee -a "$file"
