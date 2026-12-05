#!/bin/sh
set -eu
exe=$(pwd)/sdforge
"$exe" --selftest
(cd /tmp; "$exe" help cmd56 | grep GEN_CMD)
"$exe" list
"$exe" hosts
if "$exe" status /dev/null 1; then exit 1; fi
p=$(mktemp -d)
trap 'rm -rf "$p"' EXIT
printf 'SD\n' > "$p/type"
printf 'fe3432534400000020000000e20182a7\n' > "$p/cid"
printf '400e00325b590001d1eb7f800a4000a1\n' > "$p/csd"
printf '0285848300000000\n' > "$p/scr"
printf '0x00300000\n' > "$p/ocr"
printf '%0128d\n' 0 > "$p/ssr"
"$exe" native "$p" > "$p/result"
grep 'Philips-labelled' "$p/result"
grep "59638.00 MiB" "$p/result"
grep 'SD_SPEC4=1' "$p/result"
printf 'MMC\n' > "$p/type"
if "$exe" native "$p"; then exit 1; fi
