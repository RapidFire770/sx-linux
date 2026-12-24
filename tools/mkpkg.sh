#!/bin/sh
# mkpkg.sh - make an SX-Linux program package for sxpkg (src/sxpkg/sxpkg.c).
#
# Usage:  tools/mkpkg.sh DIR OUT.tar
#
# DIR holds app.txt and the files to install:
#   app.txt     id=pong  name=Pong  run=pong  term=yes  version=1.0  about=...
#               category=games (accessories, development, games, graphics,
#               internet, office, sound, system; else Other): its Start
#               menu entry and its place in the Store's list
#               entry=NAME|PROGRAM|ICON, for a package with several programs:
#               one line, and one Start menu entry, for each; its icons are
#               lib/ICON32.txt and lib/ICON16.txt
#   bin/FILE    programs, installed in /data/bin (on PATH)
#   lib/...     other files, installed in /data/lib/<id>/
#   lib/icon32.txt, lib/icon16.txt   optional desktop / menu icons: 32 (or
#               16) lines of 32 (16) colour letters, see src/sxdesk/gen_icons.py
#               and tools/pkg-icons/. Without icon16.txt the small icon is
#               made from the big one.
# Names must be 8.3 (kept from SX-ELKS, whose FAT made short names only), lower case.
set -e
dir=$1
out=$2
if [ -z "$dir" ] || [ -z "$out" ] || [ ! -f "$dir/app.txt" ]; then
    echo "usage: $0 DIR OUT.tar   (DIR has app.txt, bin/ and maybe lib/)" >&2
    exit 1
fi
grep -q '^id=[a-z0-9_-]\{1,8\}$' "$dir/app.txt" ||
    { echo "app.txt needs id= with up to 8 lower-case letters or digits" >&2; exit 1; }
grep -q '^run=' "$dir/app.txt" || { echo "app.txt needs run=" >&2; exit 1; }
bad=$(cd "$dir" && find bin lib -mindepth 1 2>/dev/null |
      tr '/' '\n' | grep -v -x -E '[a-z0-9_-]{1,8}(\.[a-z0-9_-]{1,3})?' | grep -v -x -E 'bin|lib' || true)
if [ -n "$bad" ]; then
    echo "these names are not 8.3 lower case:" $bad >&2
    exit 1
fi
parts=app.txt
[ -d "$dir/bin" ] && parts="$parts bin"
[ -d "$dir/lib" ] && parts="$parts lib"
tar --format=ustar --owner=0 --group=0 -C "$dir" -cf "$out" $parts
echo "$out: $(tar -tf "$out" | grep -c -v /\$) files"
