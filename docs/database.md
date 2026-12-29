# Evidence database

SDForge ships a small, local database. It is deliberately not a
manufacturer oracle. A CID match is a *sample match*: it tells you that the
same ID tuple was observed before, plus whatever the source says. It does
not prove the NAND vendor, controller, firmware or authenticity.

## Format

Every table is a tab-separated file with:

1. optional `#` comment lines;
2. a header line with at least two column names;
3. rows with exactly as many fields as the header.

The first column is the key. The loader uppercases keys; lookups are
case-insensitive for the key but preserve values verbatim (leading and
trailing whitespace is trimmed).

Recommended columns:

| Column | Meaning |
|---|---|
| `key` (first column, any name) | lookup key |
| `source` | where the fact came from: capture date, URL, document |
| `confidence` | `high`, `medium`, `low` or `unknown` |
| `notes` | caveats, alternative explanations, what not to infer |

`source` and `confidence` are mandatory for new rows. `sdforge db verify`
warns when a table lacks them or a row has an empty source or unknown
confidence.

## Confidence

| Value | Meaning |
|---|---|
| `high` | read directly from a primary source (spec, register capture) and cross-checked |
| `medium` | supported by a primary source for the general rule, but the specific mapping is inferred |
| `low` | a single observation, a sample match, or an unresolved experiment |
| `unknown` | no assessment; must not be presented as fact |

“Philips” appears in the current manufacturers table as a brand label,
not as a manufacturer claim. The actual MID/OID assignment and the NAND
source are unknown.

## Key formats

| Table | Key format | Example |
|---|---|---|
| `manufacturers` | `MID:OID` uppercase hex | `FE:3432` |
| `cards` | full 16-byte CID, uppercase hex | `FE3432...82A7` |
| `controllers` | free-form token | `CBM3080` |
| `fingerprints` | free-form token | `CBM3080` |
| `platforms` | profile id | `rv1103` |
| `quirks` | free-form token | `emmc-csd-capacity` |
| `protocol` | `CMDn` / `ACMDn` / topic | `CMD8` |

Manufacturer lookup tries the exact `MID:OID` key, then `MID:*`.

## Current tables

| Table | Rows | Content |
|---|---|---|
| `manufacturers.tsv` | 4 | the four observed MID/OID pairs, all low confidence |
| `cards.tsv` | 4 | observed CID samples with source and confidence |
| `controllers.tsv` | 1 | CBM3080 signature, semantics unknown |
| `fingerprints.tsv` | 1 | `Chipsbank CBM3080` ASCII signature |
| `platforms.tsv` | 1 | RV1103 empirical pin/pinmux profile |
| `quirks.tsv` | 4 | eMMC date epoch, eMMC CSD capacity, SD CSD v3, CBM3080 anomaly |
| `protocol.tsv` | 7 | extended notes for CMD0/8/13/56, ACMD41/51 and SPI |

No third-party vendor table was copied. `mid`/`oid` values are from the
project's own captures. The protocol notes reference public specifications
and the Linux MMC source, not copied tables.

## Adding a row

1. Prefer a raw register capture over a transcription. Save the bytes in a
   fixture (`tests/fixtures/`) or a trace, not only in prose.
2. Write the source as a date plus what was measured, e.g.
   `local sysfs capture, YYYY-MM-DD`, or a stable URL.
3. Choose the lowest confidence that the evidence supports.
4. State the alternative explanation in `notes`. For a CID match, say
   “sample match, not proof of NAND/controller”.
5. Do not include personal data. Card serials are hardware identifiers;
   treat captures carefully before publishing.
6. Run `sdforge db verify` and `make test`.

## Importing third-party data

Do not paste a vendor database into this repository unless its license
permits redistribution and the license is recorded in
`docs/licensing.md`. Database *facts* may not be copyrightable in every
jurisdiction, but a curated compilation can be, and the selection and
arrangement can carry rights. When in doubt, ship an importer and let the
user supply the table. See `docs/licensing.md`.

## Lookup behavior

- `sf_db_lookup_manufacturer()` constructs `%02X:%04X`, then falls back to
  `%02X:*`.
- `sf_db_lookup_cid()` builds 32 uppercase hex characters.
- `sf_row_get()` matches column names case-insensitively.
- Duplicate keys are a load error, not “last one wins”.
- Missing tables are allowed; a malformed table is not.
- `SDFORGE_DB` overrides the database directory. Otherwise SDForge looks
  next to the executable, in `<prefix>/share/sdforge/database`, and in
  `./database`.

## Limitations

- The database does not contain a complete SD MID registry.
- It does not ship a controller/firmware fingerprint corpus.
- CBM3080 semantics are unknown; the signature is only a fingerprint.
- The eMMC fixture is one device from one host.
- No automatic trust score is computed from confidence; the CLI prints
  confidence and provenance for the user to judge.
