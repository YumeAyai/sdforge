# Contributing

Thanks for helping. SDForge is a small, safety-focused C project; a good
contribution is usually a fixture, a corrected register layout, a test, or
a hardware validation report rather than a large feature.

## Before you start

- Read `docs/architecture.md`, `docs/protocol.md` and `docs/roadmap.md`.
- For a new command or diagnostic, open an issue describing the evidence
  and the safety class.
- Do not add a write/erase/lock/vendor-write path. That is a different
  project with a different threat model.

## Build and test

```sh
make test
make check
```

Both must pass without warnings. If you touch the SPI framing or decoders,
add a unit test. If you touch CLI output, add a check to `tests/cli.sh`
using `jq -e`.

## Style

- C11, tabs, 8-column indentation, Linux-ish style.
- No external libraries. Use the existing util/JSON/log layers.
- Keep public headers in `include/sdforge/`; keep backend state private.
- Prefer pure functions for decoders and protocol helpers.
- Bound every hardware wait.
- Don’t silently “fix” a register value; report the evidence.

## Evidence policy

- A CID match is a sample match, not proof of a vendor.
- Every database row needs `source` and `confidence`.
- Prefer raw captures over prose.
- Mark synthetic fixtures as synthetic.
- Remove personal data and third-party serials.

## Commit messages

Use a short imperative subject, then what changed and why. Mention the
hardware/board and kernel if relevant, and include the command line and
trace path for hardware findings.

Example:

```
spi: bound R1 wait by command timeout

The R1 poll loop could spin forever on a card that holds MISO high.
Use the monotonic deadline already used for data tokens and add a
fake-card test that never answers.
```

## Developer Certificate of Origin

By contributing you certify that you wrote the contribution or have the
right to submit it under GPL-2.0-only, and that you did not include
incompatible third-party code or data. Add a `Signed-off-by:` line to
commits if your workflow uses DCO.

## Hardware reports

Include:

- board and revision, SoC, kernel version, host driver;
- card model/label and whether it is known-good;
- exact command line;
- `--trace` JSONL (redact serials if needed);
- expected vs observed;
- whether the native path or the GPIO path was used.

## Security

Do not open a public issue for a vulnerability that could damage hardware
or expose data. See `SECURITY.md`.
