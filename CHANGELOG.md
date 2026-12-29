# Changelog

## v0.5.0 — engineering refactor

This release replaces the single-file v0.4 prototype with a modular
codebase. It is still an experimental tool; see `docs/roadmap.md`.

### Added

- Layered architecture: device discovery, transports, protocol, decoders,
  database, diagnostics, platform, CLI.
- Native sysfs discovery and SD/MMC/eMMC decoding, including eMMC CID/CSD
  layout differences and the EXT_CSD revision date rule.
- `MMC_IOC_CMD` transport with response flags, RCA handling and a
  transport-level write refusal.
- Software SPI framing with CRC7/CRC16, R1/R2/R3/R7, data tokens and
  bounded timeouts; GPIO sysfs and gpiochip backends.
- Command knowledge base (50 entries), `help`, `search`, `explain`.
- Evidence database (TSV) with source/confidence/notes and a verifier.
- Read-only diagnostics: capacity, registers, stability, latency,
  fingerprint, all; text and JSON reports.
- JSON output schemas for devices, registers, diagnostics, search, DB and
  trace.
- JSONL protocol trace with partial-response evidence.
- Interactive rescue shell with history, completion and arrow keys.
- RV1103 empirical profile and dry-run pinmux apply/restore.
- Unit tests, CLI integration tests, sysfs fixtures, fake SPI card,
  ASan/UBSan target, CI configuration.
- English and Chinese README, architecture/protocol/rescue/database/testing/
  survey/porting/licensing/roadmap docs.
- GPL-2.0-only license and third-party notice.

### Changed

- Database schema is v1 (header row, key first, provenance columns). The
  v0.4 `database/*.tsv` files are not loadable.
- Text and JSON output are intentionally different from v0.4; scripts
  should use the schema field.
- `--json` is a global option and must precede the command.
- `native` is an alias of `info`; `list`/`identify` remain.
- The scrub rescue shell is replaced by `rescue` and the `--spi` path.

### Removed

- The single-file `sdforge.c` prototype from the working tree (preserved in
  git history at commit `092e0dbd9c`).
- The old `tests/smoke.sh` (superseded by `tests/cli.sh`).
- No write/erase/lock implementation existed before and none exists now.

### Fixed

- SD vs MMC CID layout (serial/date were decoded with the SD layout in an
  early draft).
- eMMC manufacturing date resolution with EXT_CSD revision.
- eMMC CSD capacity is no longer presented as authoritative.
- SCR/CSD/CID CRC validation is explicit; zero CRC fields on eMMC samples
  are reported as “not set” rather than silently accepted or repaired.
- SPI data-write response token handling and R1 error short-circuit.
- Native R1 error masking: bit 5 is APP_CMD in the native 32-bit response,
  not an error; the transport-aware mask is now used.
- Zero SCR CRC7 is reported as “not set” with a notice, not as corruption.
- CSV/JSON output escaping and schema validity.

### Known limitations

- Hardware coverage remains partial; GPIO SPI and pinmux writes are not hardware-validated.
- MMIO GPIO backend disabled (no verified bank layout).
- Native ioctl functionality is host-driver dependent; wider hardware coverage remains pending.
- No third-party vendor database.
- CI configuration added but not executed in this environment.

## v0.4 — native usability

- `hosts`, `status`, `help` without rescue, executable-adjacent database.
- Fixed CBM3080 prefix check, CMD8 response handling, SPI R2 display.
- Still a single file; no license selected.

## v0.1–v0.3 — prototype

- GPIO SPI shell for RV1103, SD init, register reads, CRC, trace,
  and read-only capacity checks.
