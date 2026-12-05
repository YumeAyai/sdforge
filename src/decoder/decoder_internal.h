/*
 * Bitfield helpers for big-endian register images.
 * SPDX-License-Identifier: GPL-2.0-only
 */
#ifndef SDFORGE_DECODER_INTERNAL_H
#define SDFORGE_DECODER_INTERNAL_H

#include <stddef.h>
#include <stdint.h>

/*
 * Extract bits [hi:lo] from a register image whose first byte holds the
 * most significant bits. `nbytes` may be 8 (SCR), 16 (CID/CSD) or 64 (SSR).
 */
static inline uint64_t sf_bits(const uint8_t *raw, size_t nbytes, unsigned hi,
			       unsigned lo)
{
	uint64_t value = 0;
	int i;

	if (!raw || nbytes == 0 || hi >= nbytes * 8 || lo > hi)
		return 0;
	for (i = (int)hi; i >= (int)lo; i--) {
		size_t byte = nbytes - 1 - (size_t)i / 8;
		value = (value << 1) | ((raw[byte] >> (i % 8)) & 1);
	}
	return value;
}

static inline void sf_copy_ascii(char *dst, size_t cap, const uint8_t *src,
				 size_t len)
{
	size_t i;
	size_t n = 0;

	for (i = 0; i < len && n + 1 < cap; i++) {
		unsigned char c = src[i];
		if (c == 0 || c == 0xff)
			break;
		dst[n++] = (c >= 0x20 && c < 0x7f) ? (char)c : '.';
	}
	dst[n] = '\0';
}

#endif /* SDFORGE_DECODER_INTERNAL_H */
