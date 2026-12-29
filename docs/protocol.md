# Protocol notes

This document records what SDForge implements and why. It is a practical
subset, not a replacement for the SD Physical Layer Simplified
Specification or JEDEC JESD84-B51.

## Register layouts

All bit numbers are the standard MSB=127 (CID/CSD), MSB=511 (SSR) or
MSB=63 (SCR) numbering used by the specifications. `sf_bits()` in
`src/decoder/decoder_internal.h` extracts `[hi:lo]` from a big-endian
register image.

### CID

SD:

| Field | Bits | Notes |
|---|---|---|
| MID | 127:120 | manufacturer ID |
| OID | 119:104 | OEM/application ID |
| PNM | 103:64 | 5 ASCII characters |
| PRV | 63:56 | BCD product revision |
| PSN | 55:24 | 32-bit serial |
| MDT year | 19:12 | +2000 |
| MDT month | 11:8 | 1–12 |
| CRC7 | 7:1 | over the first 15 bytes |
| stop | 0 | always 1 |

MMC/eMMC uses the same MID/OID/PNM prefix but a different tail:

| Field | Bits | Notes |
|---|---|---|
| PNM | 103:64 | 6 ASCII characters |
| PRV | 63:56 | |
| PSN | 47:16 | 32-bit serial |
| month | 15:12 | |
| year | 11:8 | 4-bit, 1997 epoch |
| CRC7 | 7:1 | |

The eMMC 4-bit year is ambiguous. JEDEC revisions ≥5 adjust the effective
epoch; the Linux kernel adds 16 years when the raw year is before 2010
(and has further rules for EXT_CSD rev ≥9). SDForge applies the
rev ≥5 rule when `EXT_CSD_REV` is known and otherwise reports the raw
1997-based year with `mdt_year_resolved=false`. A run against a real eMMC
showed raw year 2005 resolving to 2021 with rev 8, matching sysfs date
`02/2021`.

Both of the real eMMC registers captured for the test fixture store zero in
the CRC7 field. Some vendors do not program it, and the Linux kernel does
not reject MMC cards for it. SDForge reports `crc_ok=false`; diagnostics
treat this as a notice for MMC, while an SD CRC mismatch is critical.

### CSD

| Field | Bits |
|---|---|
| CSD_STRUCTURE | 127:126 |
| SPEC_VERS (MMC) | 125:122 |
| TAAC | 119:112 |
| NSAC | 111:104 |
| TRAN_SPEED | 103:96 |
| CCC | 95:84 |
| READ_BL_LEN | 83:80 |
| READ_BL_PARTIAL | 79 |
| WRITE_BLK_MISALIGN | 78 |
| READ_BLK_MISALIGN | 77 |
| DSR_IMP | 76 |
| C_SIZE | 73:62 |
| C_SIZE_MULT | 49:47 |
| ERASE_BLK_EN | 46 |
| SECTOR_SIZE | 45:39 |
| WP_GRP_SIZE | 38:32 |
| R2W_FACTOR | 28:26 |
| WRITE_BL_LEN | 25:22 |
| WRITE_BL_PARTIAL | 21 |
| FILE_FORMAT_GRP | 15 |
| PERM/TMP write protect | 13/12 |
| CRC7 | 7:1 |

Capacity:

- SD v1.0 (`structure=0`): `(C_SIZE+1) * 2^(C_SIZE_MULT+2) * 2^READ_BL_LEN`.
- SD v2.0 (`structure=1`): `(C_SIZE+1) * 512 KiB`; C_SIZE is 22 bits.
- SD v3.0 (`structure=2`, SDUC): `(C_SIZE28+1) * 512 KiB`; C_SIZE is 28 bits
  at `[75:48]`.
- MMC/eMMC: the v1 formula over the 12-bit C_SIZE/[47:49] multiplier. This
  only describes a legacy view (at most 2 GiB). Real eMMC capacity comes
  from `EXT_CSD[212:215]` (`SEC_COUNT`, 512-byte units). SDForge marks
  MMC CSD capacity as non-authoritative.

### SCR

64-bit, read with ACMD51:

| Field | Bits |
|---|---|
| SCR_STRUCTURE | 63:60 |
| SD_SPEC | 59:56 |
| DATA_STAT_AFTER_ERASE | 55 |
| SD_SECURITY | 54:52 |
| SD_BUS_WIDTHS | 51:48 |
| SD_SPEC3 | 47 |
| SD_SPEC4 | 42 |
| SD_SPECX | 41:38 |
| CMD_SUPPORT | 35:32 |
| CRC7 | 7:1 (over first 7 bytes) |

`SD_BUS_WIDTHS` bit 0 is 1-bit and bit 2 is 4-bit; both are mandatory for
SD memory cards. The synthetic Philips fixture in `tests/fixtures` uses
`0x5` and a valid CRC7 (`...4f`). The real 128 MB SDSC sample on the
Luckfox returned SCR `0225000001000000`: the fields are plausible, but the
card stores zero in the CRC7 byte. SDForge reports `crc=not set` and a
diagnostic notice instead of calling the card corrupt.

### R1 response: native vs SPI

The 32-bit native R1 and the 8-bit SPI R1 do **not** share a bit layout.
In the native word, bit 5 is `APP_CMD` and bit 22 is `ILLEGAL_COMMAND`; in
the SPI byte, bit 5 is an address error and bit 2 is illegal command.
Treating native `0x20` as an error makes every ACMD fail right after the
CMD55 prefix. SDForge now uses transport-aware masks:

- native error mask `0xfff9e008`, illegal bit 22;
- SPI error mask `0x7e`, illegal bit 2.

This was caught on the RV1103 board: ACMD51/ACMD13 returned native R1
`0x20` (APP_CMD) and were incorrectly rejected before the fix.

### OCR

32 bits, read with CMD58 in SPI or via ACMD41/OCR in native mode:

- voltage window bits 23:15 (9 bits);
- bit 24 S18A (1.8 V signaling);
- bit 29 UHS-II;
- bit 30 CCS (block addressing);
- bit 31 power-up busy.

The sysfs `ocr` value may represent only the selected voltage, not the full
card OCR. Do not infer block addressing from sysfs OCR alone.

### SSR (SD Status)

512 bits, ACMD13:

| Field | Bits |
|---|---|
| DAT_BUS_WIDTH | 511:510 |
| SECURED_MODE | 509 |
| SD_CARD_TYPE | 495:480 |
| SPEED_CLASS | 447:440 |
| AU_SIZE | 431:428 |
| ERASE_SIZE | 423:408 |
| ERASE_TIMEOUT | 407:402 |
| ERASE_OFFSET | 401:400 |
| UHS_SPEED_GRADE | 399:396 |
| UHS_AU_SIZE | 395:392 |
| VIDEO_SPEED_CLASS | 391:384 |
| APP_PERF_CLASS | 339:336 |

Speed class code 0/1/2/3/4 maps to class 0/2/4/6/10. The SSR is a snapshot
of proprietary card features; it is not an R1 response.

### EXT_CSD

512 bytes, CMD8 in MMC mode (different meaning from SD `SEND_IF_COND`):

| Offset | Field |
|---|---|
| 168 | RPMB_MULT (128 KiB units) |
| 175 | ERASE_GROUP_DEF |
| 177 | BOOT_BUS_CONDITIONS |
| 179 | PARTITION_CONFIG |
| 183 | BUS_WIDTH |
| 185 | HS_TIMING |
| 192 | EXT_CSD_REV |
| 194 | CSD_STRUCTURE |
| 196 | CARD_TYPE |
| 212:215 | SEC_COUNT (big-endian, 512-byte units) |
| 226 | BOOT_MULT (128 KiB units) |
| 249:252 | CACHE_SIZE (512-byte units) |
| 254:261 | FIRMWARE_VERSION |
| 267 | PRE_EOL_INFO |
| 268/269 | DEVICE_LIFE_TIME_EST_TYP_A/B |

SDForge decodes these fields and treats `SEC_COUNT` as authoritative.
The CMD8 read path is implemented for native ioctl transports but is not
exercised by CI because the test host has no `/dev/mmcblk*` node.

## Command knowledge base

`src/protocol/cmd_table.c` contains 50 entries. Each entry carries:

- opcode and whether it is an ACMD;
- name and one-line summary;
- argument, response and data description;
- applicable versions;
- SPI-mode difference;
- allowed card state;
- side effects;
- risk class: `read-only`, `state-changing`, `write`, `vendor`,
  `destructive`.

Examples:

- `CMD13 SEND_STATUS` is read-only and is the normal health probe.
- `CMD6 SWITCH_FUNC` is state-changing: mode 1 can alter timing/bus width;
  the read-only mode is not a separate opcode. SDForge therefore refuses
  arbitrary CMD6 through the generic path unless the caller has a specific
  safe use, and it does not implement a switch write.
- `CMD56 GEN_CMD` is vendor-risk. The argument's bit 0 selects direction;
  the semantics are vendor-defined. SDForge only reads, never writes.
- `ACMD41` is the SD initialization command and requires CMD55.
- `CMD8` has different meanings in SD and MMC; the table entry says so.

The CLI refuses write/destructive known commands in `rawcmd` without
`--unsafe`, and refuses data writes at the transport layer unconditionally.
Unknown commands require `--unsafe` and a confirmation unless `--yes`.
`rawcmd PATH 56 1 --len 512 --unsafe` reads one vendor CMD56 block (the
direction bit must select read); this is the only raw data-read path and is
guarded separately from `read`.

## SPI mode

Entry sequence:

1. CS high, at least 74 clocks (SDForge sends 80).
2. CMD0 (`0x40`, arg 0, CRC byte `0x95`) with CS low → R1 `0x01` (idle).
3. CMD8 (`0x48`, arg `0x1AA`, CRC byte `0x87`) → R7. A legacy card
   rejects it with illegal-command (`R1 & 0x04`).
4. CMD55 + ACMD41 (`HCS` bit 30 for SD v2) until R1 idle bit clears.
5. CMD58 → OCR; CCS bit 30 selects block addressing.
6. For SDSC, CMD16 sets a 512-byte block length.

Data framing:

- host sends a command frame of six bytes: start/opcode, four argument
  bytes, CRC7 with stop bit;
- card responds with R1 (and extra bytes for R2/R3/R7);
- a read data block starts with token `0xFE` (some controllers also emit
  `0xFC`; SDForge accepts both), followed by the data and a CRC16;
- SDForge never sends a data-write token.

Every wait (R1, data token, busy, data bytes) is bounded by
`cmd.timeout_ms`, default 1000 ms. A slow GPIO bit-bang can exceed a
card's tolerance only in the sense that the card waits for clocks; the
host-side timeout prevents an infinite hang.

The GPIO backend toggles MOSI, pulses CLK high (card samples on the rising
edge), reads MISO, then drives CLK low. sysfs writes are slow and have no
real-time guarantee; the gpiochip backend is faster but still not a
hard-real-time SPI controller.

## Native mode

Native mode does not reset a live card. `sf_native_probe()` reads the RCA
and OCR from sysfs, derives block addressing, and sends CMD13 as a health
check. Register reads use `MMC_IOC_CMD` with the RCA in bits 31:16 where
the command requires it. ACMD requests send CMD55 explicitly so the trace
shows both frames.

The `MMC_IOC_CMD` ABI requires the whole-device node and
`CAP_SYS_RAWIO`. The kernel may reject or filter commands depending on
configuration. SDForge reports the errno instead of guessing.

## Capacity diagnostics

The `capacity` diagnostic checks whether the advertised capacity matches
the readable logical block range. It is a read-only, reproducible check:

1. compare CSD capacity and block-device size;
2. read the advertised last LBA;
3. if it fails, bisect to the highest readable LBA with at most 18 probes;
4. report the boundary and any repeated/dynamic content separately.

This is evidence, not a conclusion about the controller or firmware.

## References

- SD Physical Layer Simplified Specification (SD Association).
- JEDEC JESD84-B51, Embedded MultiMediaCard (eMMC) standard.
- Linux `drivers/mmc/core/mmc.c`, `sd.c`, `sd_ops.c`, `mmc_ops.c`.
- Linux `include/uapi/linux/mmc/ioctl.h`.
- mmc-utils `mmc_cmds.c` (ioctl usage and EXT_CSD field names).
