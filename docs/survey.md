# Source-level survey

This document records the comparative survey that drove the v0.5 refactor.
It is intentionally opinionated: the question is not “which project is
best”, but “which mechanism should SDForge borrow, adapt or avoid, and under
what license?”.

Method: inspect the actual source where reachable, cite the file and
function, and mark anything that could not be verified. No third-party
code was copied into SDForge.

## Summary

| Project | Language / license | Size inspected | What matters for SDForge | Decision |
|---|---|---|---|---|
| mmc-utils | C, GPL-2.0 | `mmc_cmds.c` 3,844 lines, `lsmmc.c` 2,439, `mmc.c` 603 | `MMC_IOC_CMD` invocation, EXT_CSD offsets, register field names, write-protection commands | reference for ioctl and field constants; no code copied |
| Linux MMC core | C, GPL-2.0 | `mmc.c` 2,464, `sd.c` 1,915 | CID/CSD/SCR/SSR decode, init state machine, eMMC date quirks, EXT_CSD authority | reimplemented with tests; behavior pinned |
| flashrom | C, GPL-2.0 | public architecture (source fetch failed) | programmer/transport vtable, chip table with provenance, probe/read/verify flow | borrow architecture concepts only |
| OpenOCD | C, GPL-2.0-or-later | `src/jtag/core.c` 1,933 | adapter/transport separation, queued scan operations, event callbacks | borrow layering ideas only |
| linenoise | C, BSD-2-Clause | `linenoise.c` 2,380 | small line editor, history, completion callback | reimplemented a smaller editor; no vendoring |
| BertoldVdb/sdtool | C | README + public description | write-protection status/set flow | out of scope; not reused |
| ST7735_SDinfo_stm | C (STM32) | repository description | CID/CSD field presentation | conceptual only; no license verified |
| SD-Card-Cid-Reader | unknown | not located | CID vendor table idea | **not used**; no canonical repo/license found |
| sd_card_spi_tests | C (various) | not a single project | SPI init sequence experiments | not used as a dependency |

## mmc-utils

Repository: <https://git.kernel.org/pub/scm/utils/mmc/mmc-utils.git>.
License: GPL-2.0 (source header says “GNU General Public License v2”).

Verified details:

- `read_extcsd()` (`mmc_cmds.c:77`) opens the device, fills
  `struct mmc_ioc_cmd` with `opcode = MMC_SEND_EXT_CSD`, `blksz = 512`,
  `blocks = 1`, calls `mmc_ioc_cmd_set_data()`, and issues
  `ioctl(fd, MMC_IOC_CMD, &idata)`.
- Flags combine native and SPI response bits, e.g.
  `MMC_RSP_SPI_R1 | MMC_RSP_R1 | MMC_CMD_ADTC` (`mmc_cmds.c:86`).
- `send_status()` (`mmc_cmds.c:125`) uses `MMC_RSP_R1 | MMC_CMD_AC` and
  reads `idata.response[0]`.
- `fill_switch_cmd()` (`mmc_cmds.c:98`) is the switch-function helper.
- `do_read_extcsd()` (`mmc_cmds.c:1651`) is a large field-by-field printer,
  including revision gating (`ext_csd_rev < 3` skips).
- `lsmmc.c` parses sysfs `cid`/`csd` strings and prints fields; it also
  contains an MMC CID year function that accounts for `EXT_CSD_REV`
  (`mmc_cid_year()` around line 544).
- The tool also implements many write operations (EXT_CSD write, boot
  partitions, RPMB, write protection, sanitize). Those are intentionally
  absent from SDForge.

Lesson: the ioctl mechanics are small; the danger is in the command set.
SDForge copies the mechanics conceptually (fill `mmc_ioc_cmd`, set flags,
use `response[0]`, refuse data writes) and adds a risk-class policy the
utility does not have.

## Linux MMC core

Sources:
`drivers/mmc/core/mmc.c`, `drivers/mmc/core/sd.c`,
`drivers/mmc/core/mmc_ops.h`, `include/linux/mmc/mmc.h`.

Verified details that changed SDForge's decoders:

- `unstuff_bits(resp, start, size)` (`mmc_ops.h:60`) indexes a 128-bit
  response from the least-significant word. This explains why the CID/CSD
  bit numbering must be handled consistently.
- `mmc_decode_cid()` (MMC) uses:
  - manfid bits 120:127, oemid 104:119, product name 6 bytes from 96 down,
    PRV at 48, serial bits 16:47, month bits 12:15, year bits 8:11 + 1997.
- `mmc_decode_cid()` (SD) uses:
  - manfid 120:127, oemid 104:119, product name 5 bytes, serial bits 24:55,
    year bits 12:19 + 2000, month bits 8:11.
- **The two layouts differ.** An earlier draft used the SD layout for MMC
  and produced the wrong serial and date on a real eMMC. The fixture now
  pins the correct MMC layout.
- `mmc_decode_csd()` (MMC) uses `(1 + C_SIZE) << (C_SIZE_MULT + 2)` and
  `READ_BL_LEN`; for eMMC this is only a legacy ≤2 GiB view. Real capacity
  comes from EXT_CSD.
- `sd.c` capacity:
  - structure 0: `(C_SIZE+1) * 2^(C_SIZE_MULT+2) * 2^READ_BL_LEN`;
  - structure 1: `(1 + C_SIZE) << 10`;
  - structure 2 (SDUC): `C_SIZE` 28 bits at 48.
- `mmc_decode_scr()` (`sd.c`) confirms SCR fields at 63:60, 59:56, 55,
  54:52, 51:48, 47, 42, 41:38, 35:32.
- `mmc_read_ssr()` (`sd.c`) uses AU/erase fields at 431:428, 423:408,
  407:402, 401:400. The speed-class layout was confirmed against the SD
  specification: `SPEED_CLASS` is 447:440, `UHS_SPEED_GRADE` 399:396,
  `VIDEO_SPEED_CLASS` 391:384, `APP_PERF_CLASS` 339:336.
- eMMC date adjustment: in `mmc.c`, for `ext_csd.rev >= 5`, a CID year
  below 2010 is increased by 16; rev >= 9 has a later rule. This is why the
  sample's raw 2005 becomes 2021 with rev 8.
- The kernel does not validate the CID/CSD CRC for MMC cards; the real
  eMMC sample leaves both CRC fields zero. SDForge reports this instead of
  treating it as corruption.

Lesson: register decoding is a place where “roughly right” is wrong. The
refactor moved every layout into pure, fixture-tested functions and added
the SD/MMC branch explicitly.

## flashrom

Project: <https://www.flashrom.org/>. License: GPL-2.0.

The public architecture is a useful model:

- a `programmer_entry` table selects a hardware backend at runtime;
- `programmer_init()` binds a backend before any chip operation;
- a `flashctx` carries the selected programmer and chip;
- `flashchips[]` is a data table of known chips, and probing reads IDs
  before choosing a chip entry;
- read/verify/write are separate operations over a common bus interface.

The exact source was not fetched in this session (the GitHub raw path
returned 404), so this section is architectural, not a line-level audit.

Lesson adopted: a transport vtable plus an evidence-bearing data table is
the right shape for this domain. SDForge does **not** copy flashrom's
programmer code, and it deliberately has no write operation.

## OpenOCD

Project: <https://openocd.org/>. License: GPL-2.0-or-later.

`src/jtag/core.c` (1,933 lines) shows the separation SDForge imitates:

- `jtag_add_*` functions enqueue scan operations;
- `jtag_execute_queue()` flushes them;
- `jtag_call_event_callbacks()` dispatches state events;
- the adapter/interface layer is separate from the target layer.

Lesson adopted: hardware access is a backend; protocol operations are
built above it; tracing is an observer, not a side effect scattered through
the code. SDForge does not need a queued JTAG engine, so it uses a simpler
synchronous command interface.

## linenoise

Project: <https://github.com/antirez/linenoise>. License: BSD-2-Clause.

Verified API: `linenoise()`, `linenoiseHistoryAdd()`,
`linenoiseSetCompletionCallback()`, `linenoiseFree()`, with a raw-terminal
editor in `linenoise.c`. It is small (~2.4k lines) and dependency-free.

Lesson: the interaction model (history, arrows, tab completion) is worth
having. SDForge implements a smaller editor in `src/cli/repl.c`
(~350 lines) because the project wants one GPL-2.0-only codebase, no
vendored third-party file, and only a handful of commands. The editor falls
back to `fgets` without a TTY.

## SD-Card-Cid-Reader, sdtool, ST7735_SDinfo_stm, sd_card_spi_tests

- **SD-Card-Cid-Reader**: no canonical repository or license could be
  located under that name; only blog posts describing CID collection were
  found. It is therefore not used, and no vendor table is imported.
- **tslabs/sdtool**: likely refers to BertoldVdb/sdtool
  (<https://github.com/BertoldVdb/sdtool>), a C tool for SD write-protection
  status/set/reset via `MMC_IOC_CMD`. It is a focused utility, not an
  interactive protocol explorer. The name/author mapping is inferred, not
  confirmed.
- **ST7735_SDinfo_stm**: `cbm80amiga/ST7735_SDinfo_stm`, an STM32 + LCD
  card tester/CID analyzer. The license was not verified in this session,
  so no code is reused; only the idea of presenting decoded CID fields.
- **sd_card_spi_tests**: not a single canonical project. The closest
  well-known material is RIOT-OS's `tests/driver_sdcard_spi` and various
  hobby SPI init experiments. They are useful for understanding init
  sequences, but none is a dependency.

## License decision

SDForge is **GPL-2.0-only**:

- mmc-utils and the Linux kernel are GPL-2.0; if SDForge ever adapts code
  from them, GPL-2.0 is compatible.
- The MMC ioctl response constants are ABI interface values, reproduced as
  constants because the installed UAPI header does not expose them.
- No third-party source is vendored. Using Linux UAPI headers is normal
  userspace use, not a derivative work.
- The built-in command table and protocol notes were authored from public
  specifications and the kernel behavior described above.
- The database contains local observations only; no third-party vendor
  compilation was copied.

See `docs/licensing.md` and `NOTICE`.

## What SDForge deliberately did not adopt

- flashrom's write/probe framework size and programmer model: SD/MMC has a
  small command set and a kernel MMC subsystem, so a full programmer
  registry would be over-engineering.
- OpenOCD's queued JTAG engine: SD/MMC commands are synchronous and
  timeout-bounded; a queue adds states without value.
- mmc-utils' unrestricted command surface: SDForge keeps a risk-checked
  knowledge base and refuses writes.
- linenoise as a vendored dependency: a small in-tree editor keeps the
  license and build simple.
