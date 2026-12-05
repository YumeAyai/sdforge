# Architecture

SDForge is a small C11 program with strict layering. The purpose of the
layering is not architectural purity: it keeps protocol logic testable
without hardware and keeps privileged hardware access in one place.

## Layers

```
+-------------------------------------------------------------+
| CLI: commands, JSON rendering, REPL                         |
|   src/cli/                                                  |
+-------------------------------------------------------------+
| Diagnostics | Knowledge base | Evidence database | Platform |
| src/diagnostics, src/protocol/cmd_table.c, src/database,    |
| src/platform                                                |
+-------------------------------------------------------------+
| Protocol engine: SD/MMC init, register reads, SPI framing   |
| src/protocol/                                               |
+-------------------------------------------------------------+
| Transport: sysfs | block | MMC ioctl | GPIO SPI | MMIO      |
| src/transport/                                              |
+-------------------------------------------------------------+
| Linux: sysfs, debugfs, block layer, /dev/mmcblk, GPIO, /dev/mem |
+-------------------------------------------------------------+
```

Decoders (`src/decoder/`) are pure functions over byte arrays. They depend
on neither transport nor device discovery and are exercised directly by
unit tests. The database loader is also pure apart from file I/O.

## Public headers

`include/sdforge/` is the contract between modules:

| Header | Purpose |
|---|---|
| `sdforge.h` | version, common attributes, `PATH_MAX` fallback |
| `result.h` | negative `SF_*` error codes and message helper |
| `log.h` | stderr logging (stdout is reserved for data) |
| `util.h` | parsing, files, time, hex |
| `json.h` | minimal streaming JSON writer |
| `trace.h` | JSONL session/command records |
| `device.h` | card/host facts observed through Linux |
| `transport.h` | command/response, vtable, backend constructors |
| `spi.h` | byte-level SPI framing interface |
| `protocol.h` | SD state, init, register access, command KB |
| `decoder.h` | CID/CSD/SCR/OCR/SSR/EXT_CSD structs and decoders |
| `database.h` | TSV tables, rows, confidence, lookup |
| `diagnostics.h` | read-only checks and report model |
| `platform.h` | board profiles and pinmux experiment |
| `cli.h` | CLI context and shared helpers |

A public header never exposes backend-private structs. Transport backends
store their state in `transport->priv`.

## Data flow

### Native discovery and decoding

1. `sf_device_discover()` globs `/sys/bus/mmc/devices/mmc*:*`.
2. `sf_device_load_sysfs()` reads `type`, `name`, `cid`, `csd`, `scr`,
   `ssr`, `ocr`, `rca`, `rev`, dates and the block-node link. Raw bytes are
   kept verbatim.
3. The decoder layer converts those bytes to typed structs. CRC validation
   is reported, never “repaired”.
4. The database layer is queried by MID/OID and raw CID. Matches carry
   source, confidence and notes.
5. The CLI renders text or JSON from the same structs.

### Native command access

`sf_transport_open(MMC_IOCTL, ...)` opens the whole-device block node and
keeps the RCA. `exec` converts `struct sf_cmd` into `struct mmc_ioc_cmd`,
sets response flags, and calls `MMC_IOC_CMD`. R2 is copied into a 16-byte
buffer; R3/R7 use the first response word. Data writes are refused at this
layer.

The protocol layer builds commands and checks the knowledge base before
issuing register reads. `sf_native_probe()` derives addressing and capacity
from sysfs without resetting the card; it only sends CMD13 as a health
probe.

### GPIO SPI rescue

`sf_transport_open(SPI_GPIO, ...)` exports or requests four GPIO lines and
provides a full-duplex byte callback. `protocol/spi_frame.c` implements:

- CRC7 command frames;
- R1/R1b/R2/R3/R7;
- 0xFE/0xFC data tokens and CRC16;
- bounded waits for response, token and busy;
- CS deassert plus idle clocks.

`sf_sd_spi_init()` performs 74+ clocks, CMD0, CMD8, ACMD41, CMD58 and
CMD16. It then reads CSD/CID and sets the transport addressing. The SPI
transport's `read_blocks` issues CMD17 one block at a time; this is slower
than CMD18 but easier to bound and to trace.

### Diagnostics

Diagnostics never write. They use the same transport read path as `read`:

- capacity: CSD/block size plus a bounded binary search over readable LBAs;
- registers: pure decode/cross-check;
- stability: repeated reads and CRC32 comparison;
- latency: repeated timed reads, sorted percentiles;
- fingerprint: scan of the first blocks against the local table.

A `struct sf_diag_report` accumulates metrics and findings. The CLI can
render it as text or JSON without re-running the checks.

## Error model

Functions return `SF_OK` (0) or a negative `SF_*` code. Human-readable
detail goes to a caller-provided `char err[SF_ERRLEN]` when available.
`sf_transport_exec()` copies the first transport error into
`struct sf_response.error` and always populates as much of the response as
possible, so traces and diagnostics can show partial evidence.

CRC mismatch is a distinct error (`SF_ECRC`) rather than a generic I/O
failure. Illegal-command and timeout states are explicit response flags.

## Safety boundaries

| Boundary | Enforcement |
|---|---|
| No card writes | no write implementation; transports reject `SF_DATA_WRITE` |
| No destructive native commands | KB risk class + CLI policy + `--unsafe` |
| No surprising GPIO takeover | `--spi` plus mounted-MMC check plus `--yes` |
| No surprising pinmux writes | dry-run default, `--apply --yes`, restore on exit |
| No root-disk unbind | SDForge never unbinds drivers automatically |
| No implicit mount/format | no mount/format code exists |

The repository contains no card-data write, erase, mount or format path.

## JSON and trace

Every JSON command emits a schema string, for example:

```json
{"schema":"sdforge.devices.v1","count":1,"devices":[...]}
{"schema":"sdforge.device.v1","device":{...}}
{"schema":"sdforge.register.v1","device":"...","register":{"name":"cid","raw":"...","decoded":{...}}}
{"schema":"sdforge.diag.v1","device":"...","report":{...}}
{"schema":"sdforge.search.v1","query":"erase","commands":[...],"notes":[...],"topics":[...]}
```

Schemas are versioned by name (`v1`) and will change name when a breaking
field change is made. The JSON writer escapes control characters and
rejects unbalanced structures; tests cover the exact compact encoding.

The trace is JSONL: a `session_start`, zero or more `command`/custom event
records, and a `session_end`. Command records include command name, index,
argument, R1, raw response, CRC/timeout flags, elapsed microseconds and the
read data in hex. Trace files can contain serials and user data.

## Memory and portability

- No external runtime dependencies.
- The decoders allocate nothing; the database uses heap rows and is freed
  as a unit.
- JSON has a fixed maximum depth and no heap use.
- The CLI uses bounded allocations; `read` caps at 4096 blocks per command.
- The code is C11 + POSIX/Linux. It assumes Linux sysfs and, for MMC ioctl,
  Linux UAPI headers.
- `PATH_MAX` is used generously; path construction is checked where it
  matters, and long sysfs paths are treated as errors rather than silently
  truncated.

## Deliberate non-abstractions

SDForge does not abstract:

- every SD command behind a class hierarchy;
- every SoC GPIO controller behind a generic pin API;
- a full flashrom-style chip database engine;
- a generic plugin system.

The interfaces above are the ones that pay for themselves: testable
protocol, swappable transport, pure decoders, evidence-carrying database.
Anything else would add code without making the tool more correct.
