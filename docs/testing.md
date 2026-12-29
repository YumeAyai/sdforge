# Testing

## Commands

```sh
make test      # unit tests + CLI integration tests + selftest
make check     # same, built with ASan and UBSan
make static    # clean static build (no test run)
```

The unit binary is `build/tests/unit_tests`; the CLI tests are
`tests/cli.sh`. `make test` runs both and then `sdforge --selftest`.

## What is covered

| Area | Tests |
|---|---|
| CRC7/CRC16/CRC32 vectors | `test_crc.c` |
| number/size/hex/time parsing | `test_util.c` |
| JSON writer, escaping, unbalanced output | `test_json.c` |
| SD CID/CSD/SCR/OCR | `test_decoder.c` |
| MMC CID date quirk, eMMC CSD, EXT_CSD offsets | `test_decoder.c` |
| database schema/verify/lookup | `test_database.c` |
| SPI command frames, R1/R3/R7, data token, CRC16 failure | `test_protocol.c` (fake card) |
| R1 state decode | `test_protocol.c` |
| command knowledge base lookup/risk | `test_protocol.c` |
| R2 response framing | `test_protocol.c` |
| block transport read/describe | `test_transport.c` |
| JSONL trace records | `test_trace.c` |
| diagnostics report text/JSON model | `test_diagnostics.c` |
| CLI JSON schemas and text output | `tests/cli.sh` + `jq` |
| sysfs fixtures for SD and eMMC | `tests/fixtures/` |
| selftest/version JSON | `tests/cli.sh` |
| trace session records | `tests/cli.sh` |
| database verify | `tests/cli.sh` |
| error paths (unknown command, read without block node) | `tests/cli.sh` |

The fake SPI card is a byte-level simulator: it parses command frames,
validates CRC7, returns R1/R3/R7/R2, and serves a 512-byte block with a
correct (or deliberately corrupted) CRC16. This tests the framing layer
without GPIO.

## Fixtures

`tests/fixtures/sysfs/philips/` is a **synthetic** sysfs directory based on
the observed Philips-labelled sample. The SCR fixture's CRC was recomputed
so the fixture is internally consistent. It contains:

- `cid`: `fe3432534400000020000000e20182a7`;
- `csd`: `400e00325b590001d1eb7f800a4000a1` (decodes to 62,534,975,488
  bytes);
- `scr`: `028584830000004f` (spec 2, 4-bit, valid CRC7).

`tests/fixtures/sysfs/emmc/` is a real sysfs capture from an eMMC on the
development host (type MMC, 14.7 GiB block device). Its CID/CSD CRC fields
are zero; this is part of the fixture, not a test bug. `rev` is 8, which
drives the 2021 date resolution.

No serial numbers of end users are included. The eMMC serial is a device
identifier from the development machine; it is documented here and can be
redacted if the fixture is published elsewhere.

## What CI covers

The GitHub Actions workflow builds with GCC and Clang, runs `make test`
and `make check`, and cross-compiles for aarch64 and armhf. It does not
have MMC hardware; native ioctl, GPIO SPI, pinmux and real card diagnostics
are not exercised.

## Hardware acceptance checklist

Before claiming a release is hardware-validated:

- [x] `identify` on a real SDSC card via sysfs, with CID/CSD/SCR/SSR
      decoded and CRC checked.
- [x] `identify` on a real eMMC via sysfs.
- [ ] `identify` on a real eMMC with EXT_CSD read through CMD8 (native
      ioctl), not only sysfs.
- [x] `status` via `MMC_IOC_CMD` on a whole-device node with
      `CAP_SYS_RAWIO`.
- [x] `diag registers` on a real card.
- [ ] `diag capacity` on a known-good non-mounted card.
- [ ] `diag stability` on disposable or non-mounted sample cards.
- [ ] GPIO SPI init/read with a known card; capture trace.
- [ ] Pinmux apply/restore with readback and a power-cycle recovery.
- [ ] Mounted-MMC refusal and `--yes` override behave as documented.
- [x] No unintended write commands in the executed read-only traces.

Keep hardware measurements and lab notes separately from the source tree.
Retain any necessary, redacted regression fixtures under `tests/fixtures/`.

## Adding tests

- Pure logic goes in `tests/unit/test_*.c`, declared in `tests/test.h` and
  called from `test_main.c`.
- CLI behavior goes in `tests/cli.sh`; use `jq -e` for schemas.
- New fixtures must state whether they are real captures or synthetic, and
  must not contain personal data.
- Do not require root, real hardware, network, or a writable card.
- Prefer a small deterministic test over a large end-to-end script.

## Fuzzing (future)

The decoders are pure and allocation-free; they are good fuzz targets
(`sf_decode_cid/csd/scr/ssr/ext_csd`). The JSON writer and TSV loader are
also candidates. No fuzz harness ships in v0.5.
