/*
 * CRC7 (SD command), CRC16-CCITT/XMODEM (SD data), CRC32 (diagnostics).
 * SPDX-License-Identifier: GPL-2.0-only
 */
#include "sdforge/crc.h"

uint8_t sf_crc7(const uint8_t *data, size_t len)
{
	uint8_t crc = 0;
	size_t i;
	int bit;

	if (!data)
		return 0;
	for (i = 0; i < len; i++) {
		uint8_t byte = data[i];

		for (bit = 7; bit >= 0; bit--) {
			uint8_t in = (uint8_t)((byte >> bit) & 1);
			uint8_t msb = (uint8_t)((crc >> 6) & 1);

			crc = (uint8_t)((crc << 1) & 0x7f);
			if (msb ^ in)
				crc ^= 0x09;
		}
	}
	return crc;
}

uint16_t sf_crc16(const uint8_t *data, size_t len)
{
	uint16_t crc = 0;
	size_t i;
	int bit;

	if (!data)
		return 0;
	for (i = 0; i < len; i++) {
		crc ^= (uint16_t)((uint16_t)data[i] << 8);
		for (bit = 0; bit < 8; bit++)
			crc = (uint16_t)((crc & 0x8000)
						 ? (crc << 1) ^ 0x1021
						 : (crc << 1));
	}
	return crc;
}

uint32_t sf_crc32(const void *data, size_t len)
{
	const uint8_t *p = data;
	uint32_t crc = 0xffffffffu;
	size_t i;
	int bit;

	if (!p)
		return 0;
	for (i = 0; i < len; i++) {
		crc ^= p[i];
		for (bit = 0; bit < 8; bit++)
			crc = (crc & 1) ? (crc >> 1) ^ 0xedb88320u : crc >> 1;
	}
	return crc ^ 0xffffffffu;
}
