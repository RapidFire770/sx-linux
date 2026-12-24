#!/bin/bash
# run.sh - random changes, clicks and keys for the Word Processor, on a PC.
#
#	tests/sxoffice/run.sh [ROUNDS] [SEED] [DOCUMENT...]
#
# Builds everything with gcc's address and undefined-behaviour checks in a
# temporary folder. Then edits.c makes random changes to a document without a
# window (what was laid out bit by bit must be what laying out all of it
# gives, and Undo must bring back each step), and ../sxui/monkey.c clicks and
# types in the window (what was drawn bit by bit must be what drawing all of
# it gives). Both start with an empty document and with each DOCUMENT (.odt
# or .docx). 30 rounds (the default) take about a minute and a half. On a
# failure the pictures a.ppm (as it was) and b.ppm (drawn again) are left.
set -euo pipefail
rounds=${1:-30} seed=${2:-1}
if [ $# -gt 2 ]; then shift 2; else shift $#; fi
here=$(cd "$(dirname "$0")" && pwd)
repo=$(cd "$here/../.." && pwd)
tmp=$(mktemp -d /tmp/sxoffice-test.XXXXXX)
mkdir "$tmp/src"
cp -r "$repo"/src/{sxwin,sxui,sxdesk,sxview,sxpaint,sxoffice} "$tmp/src/"
flags="-O1 -g -fsanitize=address,undefined"
dirs="-DREAD_DIR=\\\"$repo/src/sxread/fonts/\\\" -DOFFICE_DIR=\\\"$repo/src/sxoffice/fonts/\\\""
for d in sxwin sxui sxoffice; do
	make -s -C "$tmp/src/$d" clean
	make -s -j4 -C "$tmp/src/$d" CC=gcc LDSTATIC= EXAMPLES= \
		CFLAGS="$flags -DMONKEY $dirs"
done
cd "$tmp/src/sxoffice"
eval "gcc $flags $dirs -DSXLINUX=1 -I. -I../sxwin -I../sxui -I../sxview \
	-Wno-unused-function -o '$tmp/edits' '$here/edits.c' layout.c show.c \
	import.c odt.c docx.c export.c util.c zip.c xml.c rels.c font.c pics.c pdfw.c \
	../sxpaint/deflate.c ../sxview/tjpgd.c -lm"
gcc $flags -I../sxwin -o "$tmp/monkey" "$repo/tests/sxui/monkey.c" ../sxwin/libnano-X.a
cd - > /dev/null

export SXWIN_HEADLESS=1 ASAN_OPTIONS=detect_leaks=0
bad=0
edit() {			# SEED DOCUMENT
	"$tmp/edits" "$1" 400 ${2:+"$2"} > "$tmp/edits.$1" 2>&1 && return
	echo "edits $1 400 $2:"
	head -20 "$tmp/edits.$1"
	return 1
}
for doc in "" "$@"; do
	pids=()
	for i in $(seq 24); do
		edit $((seed * 100 + i)) "$doc" & pids+=($!)
		[ $((i % 4)) = 0 ] || continue
		for p in "${pids[@]}"; do wait "$p" || bad=1; done
		pids=()
	done
	echo "changes without a window, ${doc:-an empty document}: done"
done

one() {				# NUMBER DOCUMENT
	local d=$tmp/$1 server wrong=0 file=
	mkdir "$d"
	export SXWIN_SOCKET=$d/socket HOME=$d
	if [ -n "$2" ]; then
		file=$d/$(basename "$2")
		cp "$2" "$file"
	fi
	"$tmp/src/sxwin/sxwin" -p "$tmp/src/sxoffice/sxwrite" ${file:+"$file"} > "$d/log" 2>&1 &
	server=$!
	sleep 2
	"$tmp/monkey" $((seed * 31 + $1)) "$rounds" 40 "$d" write > "$d/result" 2>&1 || wrong=1
	kill $server 2>/dev/null || true
	if grep -q "ERROR: \|runtime error" "$d/log"; then wrong=1; fi
	echo "window $1, ${2:-an empty document}: $(cat "$d/result")"
	grep -A12 "ERROR: \|runtime error" "$d/log" || true
	return $wrong
}
pids=() n=0
for doc in "" "" "$@"; do
	n=$((n + 1))
	one $n "$doc" & pids+=($!)
	[ $((n % 4)) = 0 ] || continue
	for p in "${pids[@]}"; do wait "$p" || bad=1; done
	pids=()
done
for p in "${pids[@]}"; do wait "$p" || bad=1; done
if [ $bad = 0 ]; then rm -rf "$tmp"; else echo "The pictures are in $tmp"; fi
exit $bad
