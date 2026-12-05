# Test fixtures

## sysfs/philips

A **synthetic** sysfs card directory based on the observed
Philips-labelled 64 GB sample. It is not a byte-for-byte dump of every
sysfs attribute; it contains the attributes SDForge reads.

- `cid`: `fe3432534400000020000000e20182a7` (observed)
- `csd`: `400e00325b590001d1eb7f800a4000a1` (observed)
- `scr`: `028584830000004f` (field values from the sample; the CRC byte
  was recomputed so the fixture is internally consistent)
- `ssr`: all zeros (synthetic; only used for presence)
- `ocr`: 0 (the native sample's OCR is not authoritative)

## sysfs/emmc

A real capture from an eMMC on the development host: type MMC, 14.7 GiB
block device, CID/CSD CRC fields zero, EXT_CSD revision 8. It exercises
the MMC CID layout, the 2021 date resolution and the non-authoritative
CSD capacity rule.

The CID serial is a device identifier from the development machine. It is
not a person’s data, but redact it if you republish the fixture.

## Rules

- Mark real captures vs synthetic data.
- Do not include personal data.
- Keep fixtures small and deterministic.
- A fixture that claims a valid CRC must actually validate.
