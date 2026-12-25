#!/bin/bash
# keepver.sh - the version for a Store package or the System Update: the
# old one as long as nothing in it changed.
#
# Usage:  tools/keepver.sh DIR OLD.tar VERSION
#
# DIR holds the package's files (app.txt and the rest), OLD.tar is the same
# package from the last nightly, VERSION what a changed one gets (the time of
# the commit, yymmdd.HHMM). Prints OLD.tar's version when DIR has the same
# files with the same bytes and modes, whatever version app.txt says.
# Otherwise prints VERSION, or the time now if VERSION isn't newer than
# OLD.tar's (a build with changes that aren't committed). Without OLD.tar:
# VERSION.
#
# The Store offers an update when a package's version isn't the installed
# one. So this decides what the laptop has to update. It can go by the bytes
# because the same sources always give the same files (AGENTS.md, Building).
#
# Needs: bash, tar, find, sha1sum.
set -euo pipefail
dir=$1 old=$2 version=$3

# all that is in a package, but for the version line; of the modes what sxpkg
# keeps (0777): a build as root loses sudo's setuid bit on the way
contents() {
	(
		cd "$1"
		grep -v '^version=' app.txt
		find . -type f ! -path ./app.txt -printf '%m %P\n' |
			sed -E 's/^[0-7]([0-7]{3}) /\1 /' | LC_ALL=C sort
		find . -type f ! -path ./app.txt -print0 | LC_ALL=C sort -z | xargs -0r sha1sum
	)
}

[ -f "$old" ] || { echo "$version"; exit; }
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
tar -xpf "$old" -C "$tmp"
oldver=$(sed -n 's/^version=//p' "$tmp/app.txt")
if [ -n "$oldver" ] && [ "$(contents "$dir")" = "$(contents "$tmp")" ]; then
	echo "$oldver"
elif [[ "$version" > "$oldver" ]]; then
	echo "$version"
else
	date -u +%y%m%d.%H%M
fi
