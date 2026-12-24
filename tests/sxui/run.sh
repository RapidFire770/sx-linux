#!/bin/bash
# run.sh - random clicks and keys for the library sxui, on a Linux PC.
#
#	tests/sxui/run.sh [ROUNDS] [SEED]
#
# Builds sxwin and sxui with gcc's address and undefined-behaviour checks in a
# temporary folder, and lets monkey.c loose on kit.c (one of everything) and
# three times on churn.c (which changes itself all the time), side by side.
# 40 rounds (the default) take about a minute. On a failure the pictures a.ppm
# (as it was) and b.ppm (drawn again) are left there; run it with the same
# numbers to see it again.
set -euo pipefail
rounds=${1:-40} seed=${2:-1}
here=$(cd "$(dirname "$0")" && pwd)
tmp=$(mktemp -d /tmp/sxui-test.XXXXXX)
mkdir "$tmp/src"
cp -r "$here"/../../src/{sxwin,sxui,sxdesk} "$tmp/src/"
flags="-O1 -g -fsanitize=address,undefined"
for d in sxwin sxui; do
	make -s -C "$tmp/src/$d" clean
	make -s -C "$tmp/src/$d" CC=gcc CFLAGS="$flags" LDSTATIC= EXAMPLES=
done
libs="$tmp/src/sxui/libsxui.a $tmp/src/sxwin/libnano-X.a"
inc="-I$tmp/src/sxui -I$tmp/src/sxwin"
for p in kit churn monkey; do
	gcc $flags -Wall $inc -o "$tmp/$p" "$here/$p.c" $libs
done

export SXWIN_HEADLESS=1 KIT_STILL=1 ASAN_OPTIONS=detect_leaks=0
one() {				# NUMBER PROGRAM
	local d=$tmp/$1 server bad=0
	mkdir "$d"
	export SXWIN_SOCKET=$d/socket HOME=$d SEED=$((seed + $1))
	"$tmp/src/sxwin/sxwin" -p "$tmp/$2" > "$d/log" 2>&1 &
	server=$!
	sleep 1
	"$tmp/monkey" $((seed * 31 + $1)) "$rounds" 30 "$d" > "$d/result" 2>&1 || bad=1
	kill $server 2>/dev/null || true
	if grep -q "ERROR: \|runtime error" "$d/log"; then bad=1; fi
	echo "$2 $1: $(cat "$d/result")"
	grep -A12 "ERROR: \|runtime error" "$d/log" || true
	return $bad
}
pids=()
one 1 kit & pids+=($!)
for i in 2 3 4; do one $i churn & pids+=($!); done
bad=0
for p in "${pids[@]}"; do wait "$p" || bad=1; done
if [ $bad = 0 ]; then rm -rf "$tmp"; else echo "The pictures are in $tmp"; fi
exit $bad
