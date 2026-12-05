# SPDX-License-Identifier: GPL-2.0-only
#!/bin/sh
# CLI integration tests. Require no hardware and no root.
set -eu

BIN=${SDFORGE_BIN:-$(pwd)/build/sdforge}
ROOT=$(pwd)
TMP=$(mktemp -d)
trap 'rm -rf "$TMP"' EXIT
PHILIPS="$ROOT/tests/fixtures/sysfs/philips"
EMMC="$ROOT/tests/fixtures/sysfs/emmc"
SD128="$ROOT/tests/fixtures/sysfs/sd128"

fail() { echo "FAIL: $*" >&2; exit 1; }
json() { "$BIN" --json "$@"; }

[ -x "$BIN" ] || fail "missing $BIN"

"$BIN" --selftest >/dev/null || fail "selftest"
json selftest > "$TMP/selftest.json" || fail "selftest --json"
jq -e '.schema == "sdforge.selftest.v1" and .passed == true' \
	"$TMP/selftest.json" >/dev/null || fail "selftest schema"
json version > "$TMP/version.json" || fail "version --json"
jq -e '.version == "0.5.0"' "$TMP/version.json" >/dev/null || fail "version"

json list > "$TMP/list.json" || fail "list --json"
jq -e '.schema == "sdforge.devices.v1" and (.devices | type == "array")' \
	"$TMP/list.json" >/dev/null || fail "list schema"

json identify "$PHILIPS" > "$TMP/philips.json" || fail "identify philips"
jq -e '.device.name == "Philips SD" and
       .device.cid.decoded.mid == 254 and
       .device.cid.decoded.oid == 13362 and
       .device.cid.decoded.product_name == "SD" and
       .device.cid.decoded.mdt_year == 2024 and
       .device.csd.decoded.capacity_bytes == 62534975488 and
       .device.csd.decoded.crc_ok == true and
       .device.scr.decoded.spec == 2 and
       .device.scr.decoded.bus_widths == 5' \
	"$TMP/philips.json" >/dev/null || fail "philips decode"

json identify "$EMMC" > "$TMP/emmc.json" || fail "identify emmc"
jq -e '.device.type == "MMC" and
       .device.cid.decoded.product_name == "hA8aP>" and
       .device.cid.decoded.serial == 273742479 and
       .device.cid.decoded.mdt_year == 2021 and
       .device.csd.decoded.structure == 3 and
       .device.csd.decoded.capacity_authoritative == false' \
	"$TMP/emmc.json" >/dev/null || fail "emmc decode"

"$BIN" identify "$PHILIPS" | grep -q "Philips-labelled" ||
	fail "database label in text output"

json identify "$SD128" > "$TMP/sd128.json" || fail "identify sd128"
jq -e '.device.cid.decoded.product_name == "SD128" and
       .device.cid.decoded.mdt_year == 2008 and
       .device.cid.decoded.crc_ok == true and
       .device.csd.decoded.capacity_bytes == 126353408 and
       .device.scr.decoded.crc_ok == false and
       .device.ssr.decoded.speed_class == 2' \
	"$TMP/sd128.json" >/dev/null || fail "sd128 decode"

json diag "$SD128" registers > "$TMP/sd128-diag.json" ||
	fail "sd128 diag"
jq -e '.report.findings[] | select(.id == "scr-crc-zero" and
       .severity == "notice")' "$TMP/sd128-diag.json" >/dev/null ||
	fail "zero SCR CRC should be a notice"

json get "$PHILIPS" cid > "$TMP/getcid.json" || fail "get cid"
jq -e '.register.decoded.mid == 254' "$TMP/getcid.json" >/dev/null ||
	fail "get cid schema"

json diag "$PHILIPS" registers > "$TMP/diag.json" || fail "diag registers"
jq -e '.report.metrics | length > 0' "$TMP/diag.json" >/dev/null ||
	fail "diag metrics"

json help cmd56 > "$TMP/cmd56.json" || fail "help cmd56"
jq -e '.name == "GEN_CMD" and .risk == "vendor"' "$TMP/cmd56.json" >/dev/null ||
	fail "help cmd56 content"

json search erase > "$TMP/search.json" || fail "search erase"
jq -e '.schema == "sdforge.search.v1" and (.commands | length) >= 4' \
	"$TMP/search.json" >/dev/null || fail "search content"

json explain csd > "$TMP/explain.json" || fail "explain csd"
jq -e '.topic == "csd" and (.text | length) > 100' "$TMP/explain.json" >/dev/null ||
	fail "explain content"

"$BIN" db verify >/dev/null || fail "db verify"
json db show manufacturers FE:3432 > "$TMP/db.json" || fail "db show"
jq -e '.key == "FE:3432" and .confidence == "low"' "$TMP/db.json" >/dev/null ||
	fail "db show content"

json platform info > "$TMP/platform.json" || fail "platform info"
jq -e '.profiles[0].id == "rv1103"' "$TMP/platform.json" >/dev/null ||
	fail "platform content"

"$BIN" --trace "$TMP/trace.jsonl" list >/dev/null || fail "trace run"
jq -s -e 'length == 2 and .[0].event == "session_start" and
          .[1].event == "session_end"' "$TMP/trace.jsonl" >/dev/null ||
	fail "trace records"

if "$BIN" nonsense >/dev/null 2>&1; then
	fail "unknown command should fail"
fi
if "$BIN" read "$PHILIPS" 0 >/dev/null 2>&1; then
	fail "read without a block device should fail"
fi
if "$BIN" rawcmd "$PHILIPS" 17 0 >/dev/null 2>&1; then
	fail "rawcmd must refuse a command with an unsupported data path"
fi

echo "cli integration tests passed"
