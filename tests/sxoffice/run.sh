#!/bin/bash
# run.sh - random changes, clicks and keys for the Office programs, on a PC.
#
#	tests/sxoffice/run.sh [ROUNDS] [SEED] [DOCUMENT...]
#
# Builds everything with gcc's address and undefined-behaviour checks in a
# temporary folder. Then edits.c makes random changes to a document without a
# window (what was laid out bit by bit must be what laying out all of it
# gives, and Undo must bring back each step), sheets.c does the same with a
# spreadsheet (what was worked out again must be what working out all of it
# gives) and slides.c with a presentation (Undo, and saving and reading it
# again), and ../sxui/monkey.c clicks and types in the windows (what was drawn
# bit by bit must be what drawing all of it gives). All start with an empty
# document and with each DOCUMENT (.odt, .docx, .ods, .xlsx, .csv, .odp or
# .pptx). 30 rounds (the default) take about four minutes. On a failure the pictures
# a.ppm (as it was) and b.ppm (drawn again) are left.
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
gccs="gcc $flags $dirs -DSXLINUX=1 -I. -I../sxwin -I../sxui -I../sxview -Wno-unused-function"
both="util.c zip.c xml.c rels.c font.c fit.c pics.c png.c pdfw.c ../sxpaint/deflate.c ../sxview/tjpgd.c -lm"
text="layout.c import.c odf.c pdftext.c place.c"
eval "$gccs -o '$tmp/edits' '$here/edits.c' $text show.c odt.c docx.c export.c $both" & pids=$!
eval "$gccs -o '$tmp/slides' '$here/slides.c' doc.c $text deck.c geo.c geopath.c preset.c \
	plot.c odfplot.c designs.c scene.c surf.c deckpdf.c odp.c odpw.c pptx.c pptxw.c \
	$both" & pids="$pids $!"
eval "$gccs -o '$tmp/sheets' '$here/sheets.c' cells.c formula.c func.c format.c \
	calc.c ods.c xlsx.c csv.c book.c $both"
for p in $pids; do wait $p; done
gcc $flags -I../sxwin -o "$tmp/monkey" "$repo/tests/sxui/monkey.c" ../sxwin/libnano-X.a
cd - > /dev/null

export SXWIN_HEADLESS=1 ASAN_OPTIONS=detect_leaks=0
bad=0
is_sheet() {			# DOCUMENT
	case $1 in *.ods|*.xlsx|*.csv) return 0;; esac
	return 1
}
is_deck() {			# DOCUMENT
	case $1 in *.odp|*.pptx|*.otp) return 0;; esac
	return 1
}
edit() {			# PROGRAM SEED STEPS DOCUMENT
	"$tmp/$1" "$2" "$3" ${4:+"$4"} > "$tmp/$1.$2" 2>&1 && return
	echo "$1 $2 $3 $4:"
	head -20 "$tmp/$1.$2"
	return 1
}
for doc in "" .ods .odp "$@"; do
	prog=edits steps=400
	if is_sheet "$doc"; then prog=sheets steps=150; fi
	if is_deck "$doc"; then prog=slides steps=300; fi
	case $doc in .od?) doc=;; esac
	pids=()
	for i in $(seq 24); do
		edit $prog $((seed * 100 + i)) $steps "$doc" & pids+=($!)
		[ $((i % 4)) = 0 ] || continue
		for p in "${pids[@]}"; do wait "$p" || bad=1; done
		pids=()
	done
	echo "$prog without a window, ${doc:-an empty document}: done"
done

one() {				# NUMBER DOCUMENT (.ods, .odp: an empty one)
	local d=$tmp/$1 server wrong=0 file= prog=sxwrite kind=write
	if is_sheet "$2"; then prog=sxsheet kind=sheet; fi
	if is_deck "$2"; then prog=sxshow kind=slides; fi
	mkdir "$d"
	export SXWIN_SOCKET=$d/socket HOME=$d
	case $2 in
	""|.od?) ;;
	*)	file=$d/$(basename "$2")
		cp "$2" "$file";;
	esac
	# every other window has the crisp letters
	echo "smooth=$(($1 % 2))" > "$d/.$prog.conf"
	"$tmp/src/sxwin/sxwin" -p "$tmp/src/sxoffice/$prog" ${file:+"$file"} > "$d/log" 2>&1 &
	server=$!
	sleep 2
	"$tmp/monkey" $((seed * 31 + $1)) "$rounds" 40 "$d" $kind > "$d/result" 2>&1 || wrong=1
	kill $server 2>/dev/null || true
	if grep -q "ERROR: \|runtime error" "$d/log"; then wrong=1; fi
	echo "$prog, ${2:-an empty document}: $(cat "$d/result")"
	grep -A12 "ERROR: \|runtime error" "$d/log" || true
	return $wrong
}
pids=() n=0
for doc in "" "" .ods .ods .odp .odp "$@"; do
	n=$((n + 1))
	one $n "$doc" & pids+=($!)
	[ $((n % 4)) = 0 ] || continue
	for p in "${pids[@]}"; do wait "$p" || bad=1; done
	pids=()
done
for p in "${pids[@]}"; do wait "$p" || bad=1; done
if [ $bad = 0 ]; then rm -rf "$tmp"; else echo "The pictures are in $tmp"; fi
exit $bad
