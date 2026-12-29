# SDForge

**A read-only SD/MMC hardware-protocol reader and inspection toolkit for Linux.**

SDForge reuses a Linux board's native MMC controller or emulates the reader-side
SD SPI protocol through GPIO bit-banging. It provides device discovery,
register decoding, block reads, protocol trace and diagnostic tools without
requiring a dedicated programmer. It operates on real cards; it is not a
virtual SD-card simulator.

> **Status: v0.5.0 engineering refactor.** The modular codebase passes host
> unit, integration and sanitizer tests. Hardware coverage is partial;
> GPIO SPI and pinmux writes are not hardware-validated for this release.
> See [docs/roadmap.md](docs/roadmap.md) for remaining work.

## Why another SD tool?

Useful SD/MMC knowledge is scattered across kernel sources, datasheets,
vendor databases and one-off experiments. SDForge puts the following in one
small C program:

- **Native first.** Use the Linux MMC subsystem (`sysfs`, `debugfs`,
  `MMC_IOC_CMD`) whenever possible.
- **GPIO rescue only when necessary.** Bit-bang SPI through GPIO pins when
  the native controller cannot finish the job, without pretending that this
  is a universal hardware interface.
- **Knowledge driven.** Ask for `cmd56`, `erase`, `csd` or `ext_csd`
  instead of memorising command numbers.
- **Evidence based.** Every identification is a match with provenance and
  confidence, not a claim of truth.
- **Hardware reuse.** No dedicated programmer is required.
- **Read-only by default.** There is **no write, erase, lock or vendor
  write path** in this codebase.

## Feature matrix

| Capability | Native sysfs | Native MMC ioctl | USB block reader | GPIO SPI rescue |
|---|---|---|---|---|
| Enumerate cards | yes | — | block devices | — |
| CID / CSD / SCR / SSR / OCR | yes | read commands | no | yes |
| eMMC EXT_CSD | if exposed | CMD8 read (code path) | no | not defined |
| Register decoding + CRC | yes | yes | no | yes |
| Raw command execution | no | yes (policy-checked) | no | yes (policy-checked) |
| Block reads | via block node | via block node or ioctl | yes | CMD17 |
| Capacity/stability/latency diag | yes | yes | limited | yes |
| Protocol trace (JSONL) | — | yes | — | yes |
| Writes | **never** | **never** | **never** | **never** |

“Native sysfs” needs no privileges for reading; native commands need a
whole-device node and `CAP_SYS_RAWIO`. USB readers expose no CID/CSD, and
SDForge says so instead of guessing.

## Build

Requirements: Linux, a C11 compiler, GNU make, kernel headers. There are no
external runtime libraries.

```sh
make                  # build/sdforge
make test             # 157 unit checks + CLI integration tests
make check            # rebuild with ASan/UBSan and run the same tests
make static           # clean static build (glibc static libs required)
make install          # PREFIX=/usr/local by default
```

Cross compilation:

```sh
make clean
make CROSS_COMPILE=arm-linux-gnueabihf-
# or:
make CC=aarch64-linux-gnu-gcc LDFLAGS=-static
```

Install layout: `bin/sdforge` and
`share/sdforge/database/*.tsv`. The binary also finds a `database/`
directory next to the executable or in the current directory;
`SDFORGE_DB` overrides everything.

## Quick start

```sh
# Enumerate native MMC cards (read-only)
./build/sdforge list

# Decode one card, including eMMC CID/CSD and database evidence
./build/sdforge identify /sys/bus/mmc/devices/mmc0:0001

# Machine-readable output (global option before the command)
./build/sdforge --json identify /sys/bus/mmc/devices/mmc0:0001 | jq .

# Read a register from sysfs without sending a command
./build/sdforge get /sys/bus/mmc/devices/mmc0:0001 cid

# Ask the card status through the native controller
sudo ./build/sdforge --ioctl status /dev/mmcblk0 0x0001

# Read-only diagnostics
./build/sdforge diag /dev/mmcblk0 registers
sudo ./build/sdforge diag /dev/mmcblk0 capacity --samples 16
sudo ./build/sdforge diag /dev/mmcblk0 all --json

# Knowledge base
./build/sdforge help cmd56
./build/sdforge search erase
./build/sdforge explain ext_csd

# Evidence database
./build/sdforge db verify
./build/sdforge db show manufacturers FE:3432

# Board profile / rescue pinmux plan
./build/sdforge platform info
```

A real eMMC on the development host produced:

```text
/sys/bus/mmc/devices/mmc0:0001 [MMC]  host=mmc0
  name: hA8aP>
  driver: sdhci-pci
  block: /dev/mmcblk0  size: 14.7 GiB
  CID: 90014a68413861503e011050fa8f2800
       MID=0x90 OID=0x014A PNM="hA8aP>" PRV=0.1 PSN=0x... MDT=2021-02 crc=not set
  CSD: structure=3 spec=4 capacity=1.00 GiB max_dtr=120000000 Hz crc=not set
       capacity is a legacy CSD view; use EXT_CSD/block size for eMMC
  OCR: 0x00000080 voltage=0x00 CCS=0 busy=0 S18A=0
```

The eMMC stores zero in its CID and CSD CRC fields. SDForge reports that
fact rather than silently “fixing” it.

## Diagnostics

`diag` is read-only. It currently provides:

| Check | What it does |
|---|---|
| `capacity` | compares CSD capacity, block-device size and the highest readable LBA found by bounded bisection |
| `registers` | CID/CSD/SCR CRC validation and cross-checks against sysfs, OCR and block size |
| `stability` | rereads the same blocks, detects content changes and repeated neighbours |
| `latency` | min/p50/p95/p99/max over repeated block reads |
| `fingerprint` | scans the first blocks for known signatures (currently CBM3080) and the local database |
| `all` | runs the above in one report |

Findings carry an id, severity (`info`, `notice`, `warning`, `critical`)
and an explanation. A finding is evidence, not proof: a card can be
counterfeit without a known fingerprint, and a genuine card can show
long-tail latency.

## Protocol access and safety

- `get`/`status`/`rawcmd` can use `MMC_IOC_CMD`. The command knowledge base
  classifies every known command as read-only, state-changing, write,
  vendor or destructive. Write/destructive commands are refused; unknown
  commands require `--unsafe`, and commands that change state can ask for
  confirmation with `--yes` to skip.
- `rawcmd` never implements a data-write path. A single guarded read mode
  exists for vendor CMD56 (`rawcmd PATH 56 1 --len 512 --unsafe`); the
  transport refuses `SF_DATA_WRITE` even if a future CLI asks for it.
- The GPIO path is opt-in (`--spi`) and refuses to start when a mounted
  `/dev/mmcblk*` device is present unless `--yes` is supplied. It never
  unbinds drivers automatically.
- Pinmux changes are board-specific, low-confidence experiments. They are
  dry-run by default and require `--apply --yes`. The rescue shell restores
  the saved values on exit; the standalone command provides an explicit
  `--restore`.
- No command in this repository mounts, formats, erases, locks or writes a
  card.

See [docs/protocol.md](docs/protocol.md) and
[docs/rescue.md](docs/rescue.md).

## Knowledge base

The built-in table covers SD/MMC commands 0–59 and the common ACMDs, with
argument, response, data, version, SPI note, state restriction, side
effects and risk class. `database/protocol.tsv` adds longer notes and
provenance. Topics explain `cid`, `csd`, `scr`, `ocr`, `ssr`, `ext_csd`,
`spi`, `capacity`, `safety`, `trace`, `database` and `rescue`.

The table is a curated subset, not a substitute for the SD Physical Layer
Simplified Specification or JEDEC JESD84. When behaviour is vendor-specific
or version-dependent, the entry says so.

## Evidence database

`database/*.tsv` uses a key-first schema with `source`, `confidence` and
`notes` columns. Current tables contain only observations made by this
project plus well-known protocol facts; no third-party vendor database was
copied. A CID match is reported as a sample match with low confidence, not
as proof of the NAND or controller vendor.

See [docs/database.md](docs/database.md) and
[database/README.md](database/README.md).

## Repository layout

```
include/sdforge/      public interfaces
src/core/             util, log, JSON, JSONL trace
src/device/           sysfs and block discovery
src/transport/        sysfs, block, MMC ioctl, GPIO SPI, MMIO stub
src/protocol/         CRC, SPI framing, SD/MMC state machine, command KB
src/decoder/          CID/CSD/SCR/OCR/SSR/EXT_CSD decoders
src/database/         TSV loader and verifier
src/diagnostics/      read-only checks and report format
src/platform/         board profiles and pinmux experiment
src/cli/              commands, transport plumbing, REPL
database/             evidence tables
tests/                unit tests, CLI tests, sysfs fixtures
docs/                 architecture, protocol, rescue, survey, roadmap
```

The old single-file v0.4 prototype is preserved in git history (commit
`092e0dbd9c`) for regression comparison.

## Documentation

- [Architecture](docs/architecture.md)
- [Protocol notes](docs/protocol.md)
- [Diagnostics](docs/diagnostics.md)
- [Rescue and RV1103](docs/rescue.md)
- [Database schema and evidence model](docs/database.md)
- [Testing](docs/testing.md)
- [Source-level survey](docs/survey.md)
- [Roadmap and honest status](docs/roadmap.md)
- [Porting](docs/porting.md)
- [Licensing](docs/licensing.md)

## Limitations

- GPIO SPI, pinmux apply/restore, and broader card diagnostics still require
  hardware validation. Never take over a mounted or active root card.
- The MMIO GPIO backend is deliberately disabled: no verified GPIO bank
  base/register layout is available for RV1103.
- Native ioctl support depends on the host driver. Some drivers may time
  out on CID/CSD data reads; sysfs decoding is the fallback.
- EXT_CSD is decoded from a 512-byte buffer; the CMD8 read path is not
  exercised by CI.
- The database is tiny and intentionally conservative. It is not a
  manufacturer oracle.
- Block-device reads have no userspace timeout; a wedged kernel block
  device can block the process. SPI commands are bounded by timeouts.
- Trace files can contain card serials and data. Review before sharing.

## Contributing

Bug reports, fixture captures and hardware validation reports are welcome.
Please read [CONTRIBUTING.md](CONTRIBUTING.md) and the evidence policy
before adding database rows. Security issues: see [SECURITY.md](SECURITY.md).

## License

GPL-2.0-only. See [LICENSE](LICENSE) and [NOTICE](NOTICE).
