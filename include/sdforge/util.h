/*
 * Small, dependency-free helpers: parsing, files, time, hex.
 * SPDX-License-Identifier: GPL-2.0-only
 */
#ifndef SDFORGE_UTIL_H
#define SDFORGE_UTIL_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#include "sdforge/sdforge.h"

/* Strict unsigned integer parse. Accepts 0x/0b/0 prefixes like strtoull
 * with base 0, rejects signs, empty strings, trailing garbage, overflow. */
int sf_parse_u64(const char *s, uint64_t *out);
int sf_parse_u32(const char *s, uint32_t *out);
/* Accepts K/M/G/T (binary, case-insensitive) suffix, optional "B"/"iB". */
int sf_parse_size(const char *s, uint64_t *out);
int sf_parse_bool(const char *s, bool *out);

uint64_t sf_now_us(void);
void sf_sleep_ms(unsigned ms);

/* Read a whole sysfs-style text file, trim trailing CR/LF. Returns SF_* . */
int sf_read_text(const char *path, char *buf, size_t cap);
/* Read a sysfs hex register: optional 0x, whitespace/newline tolerated. */
int sf_read_hex(const char *path, uint8_t *out, size_t cap, size_t *len);
/* Parse a contiguous hex string (e.g. "90014a68..." or "0x9001..."). */
int sf_parse_hex(const char *s, uint8_t *out, size_t cap, size_t *len);
int sf_read_u64(const char *path, uint64_t *out);

void sf_hex_encode(const uint8_t *data, size_t len, char *out, size_t outcap);
void sf_hex_dump(FILE *fp, const void *data, size_t len, uint64_t base);
void sf_hex_dump_stream(FILE *fp, const void *data, size_t len, uint64_t base,
			bool ascii);

const char *sf_basename(const char *path);
int sf_path_join(char *dst, size_t cap, const char *a, const char *b);
/* Escape a path for display only. */
const char *sf_path_or_dash(const char *path);

bool sf_contains_ci(const char *haystack, const char *needle);
bool sf_starts_ci(const char *s, const char *prefix);
bool sf_equals_ci(const char *a, const char *b);
void sf_trim(char *s);
void sf_strlcpy(char *dst, const char *src, size_t cap);

const char *sf_yes_no(bool value);
const char *sf_or_unknown(const char *s);

/* Format a byte count using binary units into buf. */
const char *sf_size_human(uint64_t bytes, char *buf, size_t cap);

/* Monotonic ISO-8601-ish wall clock for trace records. */
void sf_wallclock_iso(char *buf, size_t cap);

#endif /* SDFORGE_UTIL_H */
