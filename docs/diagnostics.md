# Diagnostics

All diagnostics are read-only. There is no write, erase, lock or vendor
command in this layer. A failing card can still hang a read; every command
has a timeout, but a timeout is not proof that the card is safe.

## Usage

```sh
sdforge diag PATH [CHECK] [--lba N] [--samples N] [--delay MS] [--quick]
```

`CHECK` is `capacity`, `registers`, `stability`, `latency`,
`fingerprint`, or `all` (default).

Global options must precede the command:

```sh
sudo sdforge --json diag /dev/mmcblk0 all --samples 32 > diag.json
```

The device can be a sysfs card directory, a native block device, a USB
reader block device, or (with `--spi`) a prepared rescue setup. `registers`
can run offline from sysfs; the other checks need a readable transport.

## Checks

### capacity

Compares:

- CSD capacity (marked non-authoritative for eMMC);
- block-device size when available;
- the highest readable LBA, found by reading the advertised last LBA and
  then bisecting downward with at most 18 probes.

Findings:

| id | Severity | Meaning |
|---|---|---|
| `capacity-mismatch` | warning | CSD and block-device sizes differ by more than 1% |
| `last-block-readable` | info | the advertised end is readable |
| `last-block-failed` | warning | quick mode could not read the end |
| `capacity-boundary` | critical | readable capacity ends before the advertised end |

Bisection only reads. It does not write, format or resurrect the card. A
card can still return data beyond its real capacity (aliasing); the
`stability` check looks for that separately.

### registers

Decodes CID/CSD/SCR/OCR/SSR from the device, validates CRC7 where
applicable and cross-checks:

- CID PNM against the sysfs name;
- CSD capacity against the block size (SD only);
- OCR CCS against the addressing decision (SD only);
- SCR bus-width bits and spec version; a zero SCR CRC7 field is a
  notice, not a corruption claim (observed on the real 128 MB sample);
- eMMC CRC fields: a zero CRC is reported as a notice, because some
  vendors do not program it and the kernel does not reject the card.

For an SD card, a CID/CSD CRC mismatch is critical. For MMC/eMMC it is a
notice.

### stability

Reads `--samples` consecutive blocks starting at `--lba` (default 0) twice
each and compares CRC32:

- `unstable-read`: the same block changed between reads;
- `repeated-content`: every probed non-blank block is identical (aliasing
  or freshly erased media);
- `dynamic-content`: with `--delay`, the same block changes over time.

A stable result does not prove the card is genuine. An unstable result can
also come from a marginal bus, power supply or card, not only from
malicious firmware.

### latency

Performs `--samples` reads of one block and reports min, p50, p95, p99,
max and mean. Findings:

- `latency-tail`: max > 20× p50;
- `latency-high`: a read took more than 2 seconds.

Flash garbage collection can create legitimate long tails. Repeated
outliers on sequential reads deserve investigation.

### fingerprint

Scans the first 2 (`--quick`) or 8 blocks for signatures from:

- the built-in table (`Chipsbank CBM3080`);
- `database/fingerprints.tsv` (ASCII signature column).

Findings are notices, not proof. Absence of a known fingerprint does not
mean the card is genuine; the corpus is tiny.

### all

Runs `registers`, `capacity`, `fingerprint`, `stability` and `latency` into
one report. If a read fails, the report is marked `incomplete` and later
checks may still run.

## Report model

Each check produces:

- metrics: key, label, human-readable value;
- findings: id, severity (`info`, `notice`, `warning`, `critical`),
  summary, detail;
- `incomplete` when a probe failed.

Text output:

```text
capacity
----------------------------------------
  CSD capacity                 58.24 GiB
  Block device size            58.24 GiB
  Last readable LBA            ...
  !! Readable capacity ends before the advertised end
     Highest readable LBA ...
```

JSON is wrapped as:

```json
{"schema":"sdforge.diag.v1","device":"...","transport":"block",
 "report":{"id":"all","title":"all","metrics":[...],"findings":[...],
           "incomplete":false,"elapsed_us":1234}}
```

## Interpretation rules

1. A fingerprint is not an identification.
2. A capacity boundary is evidence of a capacity problem, not proof of
   intent.
3. A CRC mismatch on SD is serious; on eMMC, check whether the vendor
   programmed the CRC at all.
4. A stable, full-capacity card can still be counterfeit.
5. Record a trace before interpreting an unstable card. `--trace FILE`
   captures the commands and data.

## Limitations

- No write/erase/read-disturb tests (by design).
- No bad-block or file-system analysis.
- No power-cycle control, so recovery behavior cannot be tested.
- Bisection is bounded; on a very slow bus it can take a while.
- The fingerprint corpus is one signature plus whatever the user adds.
- The current host CI has no block device; capacity/stability/latency are
  unit-tested only through the transport contract, not on real hardware.
- Block-device reads go through the kernel block layer and have no
  userspace timeout. A wedged device can block the process; SPI commands
  are bounded by explicit timeouts, block I/O is not.
