/* SPDX-License-Identifier: GPL-2.0-only */
#include "test.h"

#include "sdforge/crc.h"

void test_crc(void)
{
	static const uint8_t cmd0[5] = { 0x40, 0, 0, 0, 0 };
	static const uint8_t cmd8[5] = { 0x48, 0, 0, 1, 0xaa };
	static const uint8_t cmd17[5] = { 0x51, 0, 0, 0, 0 };

	TEST_EQ_U64(sf_crc7(cmd0, 5), 0x4a);
	TEST_EQ_U64((sf_crc7(cmd0, 5) << 1) | 1, 0x95);
	TEST_EQ_U64((sf_crc7(cmd8, 5) << 1) | 1, 0x87);
	TEST_EQ_U64((sf_crc7(cmd17, 5) << 1) | 1, 0x55);
	TEST_EQ_U64(sf_crc16((const uint8_t *)"123456789", 9), 0x31c3);
	TEST_EQ_U64(sf_crc32("123456789", 9), 0xcbf43926);
}
