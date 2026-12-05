# Porting and extending

SDForge is intentionally small. Porting it means adding a platform
profile, a transport backend, or a decoder — not rewriting the CLI.

## Adding a board profile

1. Create a `struct sf_platform_profile` entry in
   `src/platform/platform.c`. Fill:
   - `id`, `name`, `soc`, device-tree compatible substring;
   - GPIO numbers used by the rescue wiring;
   - pinmux registers and values **only if verified**;
   - `gpio_mmio_known/base` only with a verified GPIO bank layout;
   - `confidence`, `source`, `notes`.
2. Add a row to `database/platforms.tsv` with the same values and
   provenance.
3. Run `sdforge platform info` and `sdforge platform pinmux` (dry run).
4. If you enable pinmux writes, test readback and restore on the board,
   including a crash/kill recovery drill.
5. Add a hardware acceptance note under `docs/` (or `docs/hardware/` once
   it exists) with the board revision, kernel, commands and trace.

Do not copy a Rockchip register value from another SoC. Do not mark a value
`high` confidence because it worked once on one board.

## Adding a transport

Implement the four/five operations in `struct sf_transport_ops`:

```c
struct sf_transport_ops {
    const char *name;
    unsigned caps;
    int (*exec)(struct sf_transport *, const struct sf_cmd *,
                struct sf_response *);
    int (*read_blocks)(struct sf_transport *, uint64_t lba, void *buf,
                       size_t count, size_t block_size);
    int (*describe)(struct sf_transport *, struct sf_json *);
    void (*close)(struct sf_transport *);
};
```

Rules:

- Never write card data. Return `SF_EPERM` for `SF_DATA_WRITE`.
- Fill `struct sf_response` as completely as possible on error; traces and
  diagnostics rely on partial evidence.
- Bound every wait with `cmd->timeout_ms` (or a documented default).
- Report CRC failures as `SF_ECRC`, not as generic I/O.
- Put private state in `transport->priv`; do not expose it in a header.
- Add the constructor to `transport.h` and dispatch in
  `sf_transport_open()`.
- Add a fake backend in tests if the protocol layer needs to be exercised
  without hardware.

For a bit-banged bus, implement `struct sf_spi_io` and reuse
`src/protocol/spi_frame.c`. The framing layer already handles CRC7, R1/R2/
R3/R7, data tokens and CRC16.

## Adding a decoder

1. Add a struct in `include/sdforge/decoder.h` and a pure function in
   `src/decoder/`.
2. Validate length/arguments; never read past the buffer.
3. Compute CRC where the register defines one; do not “fix” the bytes.
4. Emit a `*_to_json()` function next to it, or add fields explicitly.
5. Add a fixture-based unit test with a known real capture and a synthetic
   edge case.
6. Update `docs/protocol.md` with the bit layout and a source.

The decoders must not allocate, log, or perform I/O. That makes them
fuzzable and reusable from the REPL and diagnostics.

## Adding a command to the knowledge base

Add a `struct sf_cmd_info` entry in `src/protocol/cmd_table.c`:

- index and `app` flag;
- name, summary, argument, response, data;
- versions, SPI note, state restriction, side effects;
- risk class.

If the command writes data or configuration, do **not** add a write path.
Mark it `write`/`destructive` and leave it unsupported; the tool must refuse
it. Add an extended note to `database/protocol.tsv` if useful.

`tests/unit/test_protocol.c` checks representative risk classes and
lookups; add a check when the new entry affects policy.

## Adding diagnostics

A diagnostic must be read-only and bounded. Implement it in
`src/diagnostics/diagnostics.c`:

- take `struct sf_diag_options`;
- append metrics/findings to `struct sf_diag_report`;
- set `incomplete` when a probe fails;
- never loop without a probe/time limit;
- add the check id to `sf_diag_id`, `sf_diag_id_name()` and `diag` CLI
  parsing;
- document the interpretation limits in `docs/diagnostics.md`.

## Cross compilation

```sh
make clean
make CROSS_COMPILE=aarch64-linux-gnu-
make CROSS_COMPILE=arm-linux-gnueabihf- LDFLAGS=-static
```

The code is C11 + POSIX/Linux. It uses `PATH_MAX`, `glob`, `termios`,
`getline`, `/proc/self/exe` and Linux UAPI headers. Porting to non-Linux
platforms would require replacing device discovery, the ioctl backend and
the GPIO backends; the protocol/decoder/database layers are portable.

## Style

- Tabs for indentation, 8 columns, Linux-ish.
- No external dependencies. Do not add libcurl, libgpiod, JSON-C, etc.
- `-Wall -Wextra -Wpedantic -Wshadow -Wformat=2 -Wstrict-prototypes
  -Wmissing-prototypes -Wvla` must stay clean.
- Keep functions small; if a file grows past ~1,000 lines, split it by
  responsibility, not by accident.
- Comments explain *why*, not *what*.
