# GPIO rescue and RV1103 notes

The rescue path exists for cards that the native controller cannot
enumerate. It is deliberately manual, opt-in and conservative. SDForge does
not replace a kernel driver: it only bit-bangs SPI when you ask it to.

> **Hardware status:** the v0.4 prototype was exercised on one Luckfox Pico
> Mini B (RV1103). The v0.5 refactor carries the same pin mapping and
> pinmux values forward, but **has not been re-validated on hardware**.
> Treat every RV1103 value below as a low-confidence experiment. The MMIO
> GPIO backend is disabled because its bank base and register layout are
> not verified.

## Safety rules

1. **Never unbind an MMC host that carries the root filesystem, swap, or
   any mounted filesystem.** Unmount everything on the target card first.
2. **Do not touch the SPI NAND controller** on boards that share pins with
   it.
3. Power the target card from a supply you control. SDForge does not
   implement card power switching.
4. Remove the card before changing pinmux unless the board documentation
   says otherwise.
5. Keep the previous pinmux values. SDForge restores on normal exit, but a
   crash or power loss cannot run `atexit`.
6. Do not run rescue while a `/dev/mmcblk*` device is mounted unless you are
   certain it is a different card and you pass `--yes`.
7. There is no write path in SDForge. Even so, a stalled or misbehaving card
   can hang the bus; power-cycle it if needed.

## Prerequisites

- A Linux board with accessible GPIO lines and a card slot wired to them.
- Root (sysfs GPIO export or `/dev/gpiochipN` access).
- A way to run SDForge from RAM or another filesystem, because the target
  card must not be mounted.
- For RV1103: a compatible cross toolchain or an on-board compiler.

```sh
make clean
make CROSS_COMPILE=arm-linux-gnueabihf- LDFLAGS=-static
```

Copy `build/sdforge` and `database/` to the board. Set `SDFORGE_DB` if the
database is not next to the binary.

## GPIO backends

### sysfs

```sh
sudo ./build/sdforge --spi \
  --pin-clk 100 --pin-mosi 101 --pin-miso 99 --pin-cs 102 \
  rescue
```

SDForge exports each pin under `/sys/class/gpio`, sets CLK/MOSI/CS as
outputs, MISO as input, drives CS high and CLK low, and unexports only the
pins it exported. Pins already exported by someone else are left alone.

### gpiochip

GPIO character-device line offsets are **relative to the selected chip**,
not Linux global GPIO numbers:

```sh
sudo ./build/sdforge --spi --chardev --chip gpiochip3 \
  --pin-clk 4 --pin-mosi 5 --pin-miso 3 --pin-cs 6 \
  rescue
```

The backend uses the v1 GPIO UAPI (`GPIO_GET_LINEHANDLE_IOCTL`). It is
faster than sysfs but still a software bit-bang.

### MMIO

`--spi` with the MMIO transport is intentionally unavailable:

```text
MMIO SPI backend unavailable: verified GPIO register layout missing ...
```

The architecture has a place for it (`src/transport/spi_mmio.c`), but
shipping guessed Rockchip register offsets would be worse than not having
the backend. A verified board profile must supply:

- GPIO bank base address;
- data output, direction and external-port register offsets;
- pin-to-bit mapping;
- readback and write-enable semantics.

Only then should the backend be enabled and tested.

## RV1103 empirical profile

`sdforge platform info` reports:

| Item | Value | Confidence |
|---|---|---|
| SoC | Rockchip RV1103 | platform name |
| Board | Luckfox Pico Mini B | observed |
| CLK | GPIO 100 | low, one board |
| MOSI | GPIO 101 | low, one board |
| MISO | GPIO 99 | low, one board |
| CS | GPIO 102 | low, one board |
| Pinmux reg 1 | `0xff558040` ← `0xff000000` | low, empirical |
| Pinmux reg 2 | `0xff558044` ← `0xffff0000` | low, empirical |
| Restore 1 | `0xff001100` | low, empirical |
| Restore 2 | `0xffff1111` | low, empirical |
| GPIO MMIO base | unknown | deliberately unset |

These values come from the earlier prototype and are not from a public
TRM. They may affect other pins on the same register. Verify readback on
your board.

Dry-run the plan:

```sh
./build/sdforge platform pinmux
```

Apply (requires root, `/dev/mem`, and `--yes`):

```sh
sudo ./build/sdforge --yes platform pinmux --apply
```

Restore:

```sh
sudo ./build/sdforge --yes platform pinmux --restore
```

`sf_platform_pinmux_apply()` reads the current values first, writes the
profile values and reads them back. Inside the rescue shell an `atexit`
restore is registered, so quitting the shell restores the snapshot. The
standalone `platform pinmux --apply` command does **not** restore on exit;
run `platform pinmux --restore` before rebinding the host. If the process
crashes, use the documented restore values manually or reboot.

## Recommended workflow

This is the recommended GPIO SPI reader-side workflow. It is a
procedure, not an automation promise.

1. Prepare a RAM chroot or another way to run without the target card.
2. Identify the target card's block device and verify it is not mounted and
   not swap. `findmnt`, `/proc/mounts`, `/proc/swaps`.
3. If the native MMC host must be unbound, do it manually only after
   confirming it is not carrying root. SDForge does not do this.
4. Remove the card. Configure and verify the pinmux. Check pin readback.
5. Insert the target card. Power it if your board has switched power.
6. Start the rescue shell:

   ```sh
   sudo ./build/sdforge --spi rescue
   ```

   Without explicit `--pin-*` options, the detected RV1103 profile is used.
7. `init` (or automatic init) runs CMD0/CMD8/ACMD41/CMD58/CMD16. `identify`
   reads CID/CSD/SCR/SSR. `get`, `read`, `diag` operate read-only.
8. `trace /tmp/card.jsonl` before the interesting commands if you want a
   protocol record.
9. Quit. Power down the card before restoring pinmux. Then restore pinmux,
   re-export/unexport as needed, and rebind the native host only after GPIO
   outputs are inactive.

## Rescue shell commands

| Command | Meaning |
|---|---|
| `help` | help |
| `init [sd\|mmc]` | reinitialize |
| `identify`, `info` | show cached registers |
| `get cid\|csd\|scr\|ocr\|status\|sd-status\|ssr` | read a register |
| `read LBA [COUNT]` | read and hex-dump blocks |
| `diag [capacity\|registers\|stability\|latency\|fingerprint]` | read-only checks |
| `trace FILE`, `trace off` | JSONL protocol trace |
| `pinmux show\|apply\|restore` | board profile pinmux plan/action |
| `raw CMD ARG [LEN]` | send a command after a YES confirmation; `raw 56 1 512` reads one CMD56 block |
| `history` | command history |
| `quit`, `exit` | leave |

History is stored in `~/.sdforge_history`. Tab completion covers command
names and register names; the editor supports arrow keys, Ctrl-A/E/U and
backspace. It falls back to plain `fgets` when stdin is not a TTY.

## Troubleshooting

| Symptom | Likely cause / action |
|---|---|
| `CMD0 did not enter SPI idle state` | card not in SPI mode, wrong wiring, CS/MISO swapped, no power |
| `CMD8 timed out` | card does not answer; MISO not connected or card not powered |
| ACMD41 never leaves idle | voltage/OCR mismatch, bad card, or card needs a different supply |
| data CRC mismatch | signal integrity, too-fast bit-bang or long wires; retry with `--clk-delay 1` (microseconds) or more, and shorten wires |
| readable range is smaller than advertised CSD capacity | run `diag capacity` and keep the trace |
| DAT0 stays low | bus not idle; power-cycle the card and verify wiring before retrying |
| `mounted MMC block device ... present` | unmount it, or use `--yes` only if the rescue target is definitely a different card |
| `cannot export GPIO` | pin already owned by a driver or another process; unbind the owner manually or choose other pins |

## What is not implemented

- automatic driver unbind/rebind;
- automatic pinmux switching on entry (only the explicit `platform pinmux`
  command);
- card power control;
- MMIO GPIO bit-banging;
- write/erase/lock commands;
- guaranteed recovery after a crash (the restore is best-effort).

These are deliberate omissions. A rescue tool that silently reconfigures a
running board is more dangerous than a manual procedure with a trace.
