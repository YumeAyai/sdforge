# Roadmap and honest status

The 26 tasks below are the original plan from the project brief. Status is
reported against the v0.5.0 tree, not against intentions.

Legend:

- **done** — implemented, tested on the host, documented;
- **code** — implemented and compiled, but hardware validation is pending;
- **partial** — a meaningful subset exists with a documented gap;
- **pending** — not started or not validated.

## Stage 1: engineering refactor

| # | Task | Status | Evidence / gap |
|---|---|---|---|
| 1 | Audit all v0.4 source | done | v0.4 was read in full; baseline commit `092e0dbd9c`; behavior captured in tests |
| 2 | Source-level survey of peer projects | done | `docs/survey.md`; some repositories could not be fetched and are marked unverified |
| 3 | License and third-party rules | done | GPL-2.0-only, `LICENSE`, `NOTICE`, `docs/licensing.md` |
| 4 | Module boundaries and public interfaces | done | `include/sdforge/*.h`, layering in `docs/architecture.md` |
| 5 | Preserve v0.4 features and regressions | done | list/identify/native/hosts/status/help/rescue semantics covered by `tests/`; v0.4 single file in git history |
| 6 | Build system and ARM cross compilation | partial | Makefile supports `CROSS_COMPILE`, static and sanitizer builds; CI config added; no ARM toolchain on this host, CI has not run yet |

## Stage 2: native backend

| # | Task | Status | Evidence / gap |
|---|---|---|---|
| 7 | Device and host auto-discovery | done | `src/device/device.c`; native SD/eMMC paths have partial hardware coverage |
| 8 | Generic MMC ioctl backend | partial | `src/transport/mmc_ioctl.c`; read-only command paths have partial validation; host-dependent read timeouts use sysfs fallback |
| 9 | SD/MMC/eMMC register decoding | done | CID/CSD/SCR/OCR/SSR/EXT_CSD decoders, 157 unit checks; real-capture and synthetic fixtures |
| 10 | Standard command wrapper and safety checks | done | command knowledge base, risk classes, `--unsafe`, transport-level write refusal |
| 11 | JSON output and error explanation | done | schema-versioned JSON for devices, registers, diagnostics, search, DB, trace; `jq` tests |

## Stage 3: rescue backend

| # | Task | Status | Evidence / gap |
|---|---|---|---|
| 12 | RV1103 platform adaptation | partial | board-specific empirical profile and dry-run; no TRM verification, no GPIO hardware validation |
| 13 | Automatic pinmux and driver-occupancy checks | partial | mounted-MMC check; dry-run pinmux; never unbinds drivers automatically; no pinctrl occupancy scan |
| 14 | Safe takeover and restore flow | partial | explicit `--spi`, mounted-MMC refusal, pinmux readback, `atexit` restore; no power control, crash recovery is best-effort |
| 15 | SPI state machine and timeouts | code | CMD0/8/ACMD41/CMD58/CMD16, R1/R2/R3/R7, tokens/CRC16, bounded waits; fake-card tests; not re-validated on hardware |
| 16 | Protocol trace and anomalous responses | done | JSONL trace, partial responses preserved, `illegal_command`/timeout/CRC flags |

## Stage 4: knowledge base and diagnostics

| # | Task | Status | Evidence / gap |
|---|---|---|---|
| 17 | Integrate legally usable vendor databases | partial | local evidence table only; no third-party DB imported; importer not implemented |
| 18 | Protocol knowledge base | done | 50 command entries, extended notes, `help`/`search`/`explain`, 12 topics |
| 19 | Hardware fingerprints and anomaly samples | partial | small local evidence database; no broad vendor corpus |
| 20 | Automated diagnostic flow | done | capacity/registers/stability/latency/fingerprint/all, structured findings; hardware validation pending |
| 21 | REPL, history and tab completion | done | `src/cli/repl.c`, history file, arrows, completion; not tested interactively on a TTY in CI |

## Stage 5: release

| # | Task | Status | Evidence / gap |
|---|---|---|---|
| 22 | Real hardware acceptance | partial | native read-only paths partly validated; GPIO SPI, pinmux writes and broader diagnostics pending |
| 23 | Validate other Linux platforms | partial | broader Linux host-driver and USB-reader testing pending |
| 24 | Unit/integration tests and CI | done | `make test` (157 checks), `make check`, `tests/`, `.github/workflows/ci.yml`; CI run itself pending |
| 25 | English README and developer documentation | done | README, README.zh-CN, architecture, protocol, diagnostics, rescue, database, testing, survey, porting, licensing |
| 26 | Official GitHub release | pending | repository/tag/release not created by this work |

## What “v0.5.0” means

It means the refactor is real: modular source, no warning build, tests,
docs, license, evidence policy, and a working sysfs path on a real eMMC.
It does **not** mean the rescue path is accepted. The project brief is
explicit that v0.4 was not audited before this work and that the previous
completion estimates were not acceptance results. The same standard
applies here.

## Definition of done for a public 1.0

1. Hardware acceptance checklist in `docs/testing.md` completed, with
   redacted traces preserved separately; required regression fixtures retained.
2. Native ioctl tested on at least two host drivers and one eMMC.
3. GPIO SPI tested on RV1103 with apply/restore and a power-cycle recovery.
4. MMIO backend either implemented with a verified profile or removed from
   the architecture diagram.
5. Cross-builds actually run in CI, not only configured.
6. Database policy reviewed by a second person; no unlicensed data.
7. A release tag, changelog and signed tarball.

## Non-goals

- becoming a general card reader or formatter;
- implementing writes safely (a separate project with a different threat
  model);
- supporting every proprietary vendor command;
- replacing the kernel MMC subsystem;
- guessing controller/NAND vendors from a CID.
