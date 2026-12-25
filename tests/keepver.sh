#!/bin/bash
# Checks tools/keepver.sh, which decides what the Store offers as an update:
# tests/keepver.sh   (no arguments, a second)
set -euo pipefail
keep=$(cd "$(dirname "$0")/.." && pwd)/tools/keepver.sh
t=$(mktemp -d)
trap 'rm -rf "$t"' EXIT
OLD=261225.1626 NEW=261226.0900 bad=0

fresh() {
	rm -rf "$t/p"
	mkdir -p "$t/p/bin" "$t/p/lib"
	printf 'id=x\nname=X\nversion=0\nrun=x\n' > "$t/p/app.txt"
	echo program > "$t/p/bin/x"
	chmod 755 "$t/p/bin/x"
	echo song > "$t/p/lib/a b.mid"
}
is() {	# WHAT WANTED [VERSION]
	local got
	got=$("$keep" "$t/p" "$t/old.tar" "${3:-$NEW}")
	# shellcheck disable=SC2053
	if [[ $got == $2 ]]; then echo "ok    $1"; else echo "WRONG $1: $got, not $2"; bad=1; fi
}

fresh
is "no earlier build" $NEW
sed -i "s/^version=.*/version=$OLD/" "$t/p/app.txt"
tar -C "$t/p" -cf "$t/old.tar" app.txt bin lib
fresh; touch -d 2020-01-01 "$t/p/bin/x"
is "nothing changed" $OLD
chmod 4755 "$t/p/bin/x"; is "setuid, which sxpkg drops" $OLD
echo programs > "$t/p/bin/x"; is "a changed file" $NEW
is "a changed file, the same commit" "$(date -u +%y%m%d.)*" $OLD
fresh; chmod 644 "$t/p/bin/x"; is "a changed mode" $NEW
fresh; echo new > "$t/p/lib/b.mid"; is "a new file" $NEW
fresh; rm "$t/p/lib/a b.mid"; is "a file gone" $NEW
fresh; mv "$t/p/lib/a b.mid" "$t/p/lib/c.mid"; is "a renamed file" $NEW
fresh; sed -i s/name=X/name=Y/ "$t/p/app.txt"; is "another name in app.txt" $NEW
exit $bad
