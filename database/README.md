# SDForge database

Tab-separated, key-first tables. Every file starts with `#` comments and a
header row. The first column is the lookup key. New rows must have
`source` and `confidence` columns.

| File | Key | Purpose |
|---|---|---|
| `manufacturers.tsv` | `MID:OID` | observed ID pairs / brand labels |
| `cards.tsv` | 32-hex CID | observed card samples |
| `controllers.tsv` | token | controller/firmware observations |
| `fingerprints.tsv` | token | signature strings to scan for |
| `platforms.tsv` | profile id | board pin/pinmux data |
| `quirks.tsv` | token | known interpretation traps |
| `protocol.tsv` | `CMDn`/`ACMDn`/topic | extended protocol notes |

Confidence is `high`, `medium`, `low` or `unknown`. A match is evidence,
not proof. See `docs/database.md` for the full policy.

Validate with:

```sh
sdforge db verify
```
