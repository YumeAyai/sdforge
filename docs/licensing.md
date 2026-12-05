# Licensing and third-party rules

## Project license

SDForge is licensed under **GPL-2.0-only**. The full text is in
`LICENSE`; every source file carries an SPDX identifier.

Why GPL-2.0-only:

- mmc-utils and the Linux kernel, the two closest references, are
  GPL-2.0. If SDForge ever adapts code from them, the license is
  compatible.
- SDForge is a Linux system tool; GPL-2.0 is the conventional choice for
  this domain and avoids a mixed-license tree.
- The project does not need to be linked into proprietary software. If
  that changes, a separate license discussion is required before any
  non-GPL contribution is accepted.

## What was used

- **Linux UAPI headers** (`linux/mmc/ioctl.h`, `linux/gpio.h`): normal
  userspace use of kernel interfaces. The MMC ioctl response-type flags are
  numeric interface constants and are reproduced in
  `src/transport/mmc_ioctl.c` because the installed UAPI header does not
  expose them.
- **Public specifications** (SD Association, JEDEC): used to author the
  command table and decoder layouts. No specification text is reproduced.
- **Linux MMC source** and **mmc-utils**: studied for behavior and field
  constants. No source code was copied verbatim. The surveyed functions are
  listed in `docs/survey.md`.
- **flashrom / OpenOCD / linenoise**: architecture and UX inspiration, no
  code copied.
- **Database**: observations made by the project authors. No third-party
  vendor table was imported.

`NOTICE` records the reference projects and their licenses.

## Contributions

By submitting a contribution you agree that it is your original work, or
that you have the right to submit it under GPL-2.0-only, and that it does
not include code or data under an incompatible license. If you adapt code
from a GPL-2.0 project, say so in the commit message and add the original
copyright notice to the file.

Do not paste:

- vendor SDK code without a compatible license;
- a third-party manufacturer database without a redistribution license;
- data from a proprietary datasheet in a way that exceeds fair use;
- personal data or card serials from other people.

## Database data

Database facts may or may not be copyrightable depending on jurisdiction;
a curated compilation can be protected even when individual facts are not.
The conservative policy is:

1. Prefer your own captures.
2. If importing a table, record its URL, license, retrieval date and
   whether redistribution is allowed in `docs/database.md` / the table
   header.
3. If the license is unclear, ship a format/importer instead of the data.
4. Never present an imported table as verified by SDForge.

## Third-party code policy

The build has no third-party source. If a future contribution needs a
library:

- it must be GPL-2.0-compatible;
- it must be optional or vendored with a clear license file;
- static and cross builds must still work;
- the dependency must be justified against the “low memory, few
  dependencies” project goal.

## No warranty

SDForge talks to hardware and can hang a bus or confuse a card. It is
provided under GPL-2.0’s warranty disclaimer. The read-only design reduces
risk but does not eliminate it. See `SECURITY.md`.
