# Samples

Raw experiment artifacts belong here when they are small, legally
shareable and useful as regression assets. Prefer the curated fixtures in
`tests/fixtures/` for tests.

Suggested layout:

```
samples/
  <card-label>/
    README.md          what was measured, board, kernel, date
    cid.hex
    csd.hex
    scr.hex
    ssr.hex
    trace.jsonl
    notes.md
```

Rules:

- State whether the capture is raw or reconstructed.
- Redact serial numbers if the card is not yours.
- Do not commit card images or user data.
- Keep uncertainty in the notes; do not turn a fingerprint into a
  controller claim.
