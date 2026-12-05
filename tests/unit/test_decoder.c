/* SPDX-License-Identifier: GPL-2.0-only */
#include "test.h"

#include "sdforge/decoder.h"
#include "sdforge/util.h"

void test_decoder(void)
{
	uint8_t raw[512];
	size_t len = 0;
	struct sf_cid cid;
	struct sf_csd csd;
	struct sf_ocr ocr;
	struct sf_scr scr;
	struct sf_ext_csd ext;

	/* Real eMMC sample (Linux sysfs capture). */
	TEST_ASSERT(sf_parse_hex("90014a68413861503e011050fa8f2800", raw,
				 16, &len) == 0 && len == 16);
	TEST_ASSERT(sf_decode_cid(SF_CARD_MMC, raw, 8, &cid, NULL, 0) == 0);
	TEST_EQ_U64(cid.mid, 0x90);
	TEST_EQ_U64(cid.oid, 0x014a);
	TEST_EQ_STR(cid.pnm, "hA8aP>");
	TEST_EQ_U64(cid.psn, 0x1050fa8f);
	TEST_EQ_U64(cid.mdt_year, 2021);
	TEST_EQ_U64(cid.mdt_month, 2);
	TEST_ASSERT(!cid.crc_ok); /* vendor leaves the CRC field zero */

	/* Philips 64 GB SDXC sample. */
	TEST_ASSERT(sf_parse_hex("fe3432534400000020000000e20182a7", raw,
				 16, &len) == 0 && len == 16);
	TEST_ASSERT(sf_decode_cid(SF_CARD_SD, raw, 0, &cid, NULL, 0) == 0);
	TEST_EQ_U64(cid.mid, 0xfe);
	TEST_EQ_U64(cid.oid, 0x3432);
	TEST_EQ_STR(cid.pnm, "SD");
	TEST_EQ_U64(cid.psn, 0xe2);
	TEST_EQ_U64(cid.mdt_year, 2024);
	TEST_EQ_U64(cid.mdt_month, 2);
	TEST_ASSERT(cid.crc_ok);

	TEST_ASSERT(sf_parse_hex("400e00325b590001d1eb7f800a4000a1", raw,
				 16, &len) == 0);
	TEST_ASSERT(sf_decode_csd(SF_CARD_SD, raw, &csd, NULL, 0) == 0);
	TEST_EQ_U64(csd.structure, 1);
	TEST_EQ_U64(csd.capacity_bytes, 62534975488ull);
	TEST_ASSERT(csd.capacity_authoritative);
	TEST_ASSERT(csd.crc_ok);

	TEST_ASSERT(sf_parse_hex("d05e00328f5903ffffffffef8e400000", raw,
				 16, &len) == 0);
	TEST_ASSERT(sf_decode_csd(SF_CARD_MMC, raw, &csd, NULL, 0) == 0);
	TEST_EQ_U64(csd.structure, 3);
	TEST_EQ_U64(csd.capacity_bytes, 1073741824ull);
	TEST_ASSERT(!csd.capacity_authoritative);

	/* Real 128 MB SDSC sample: SCR CRC field is zero. */
	TEST_ASSERT(sf_parse_hex("002e00325f5980f0ffff7f818a400065", raw,
				 16, &len) == 0);
	TEST_ASSERT(sf_decode_csd(SF_CARD_SD, raw, &csd, NULL, 0) == 0);
	TEST_EQ_U64(csd.capacity_bytes, 126353408ull);
	TEST_ASSERT(csd.crc_ok);
	TEST_ASSERT(sf_parse_hex("0225000001000000", raw, 8, &len) == 0);
	TEST_ASSERT(sf_decode_scr(raw, &scr, NULL, 0) == 0);
	TEST_EQ_U64(scr.spec, 2);
	TEST_EQ_U64(scr.bus_widths, 5);
	TEST_ASSERT(!scr.crc_ok);
	TEST_EQ_U64(scr.crc, 0);

	TEST_ASSERT(sf_parse_hex("028584830000004f", raw, 8, &len) == 0);
	TEST_ASSERT(sf_decode_scr(raw, &scr, NULL, 0) == 0);
	TEST_EQ_U64(scr.spec, 2);
	TEST_ASSERT(scr.spec3 && scr.spec4);
	TEST_EQ_U64(scr.bus_widths, 5);
	TEST_ASSERT(scr.crc_ok);

	{
		uint8_t ocrb[4] = { 0x40, 0x30, 0x00, 0x00 };

		sf_decode_ocr(ocrb, &ocr);
		TEST_ASSERT(ocr.ccs);
		TEST_ASSERT(!ocr.busy);
		TEST_EQ_U64(ocr.voltage_mask, 0x60);
	}

	memset(raw, 0, sizeof(raw));
	raw[192] = 8;
	raw[194] = 1;
	raw[196] = 0x07;
	raw[212] = 0x00;
	raw[213] = 0x00;
	raw[214] = 0x10;
	raw[215] = 0x00;
	raw[183] = 2;
	raw[185] = 1;
	raw[267] = 1;
	raw[254] = 'A';
	raw[255] = 'B';
	TEST_ASSERT(sf_decode_ext_csd(raw, &ext, NULL, 0) == 0);
	TEST_EQ_U64(ext.revision, 8);
	TEST_EQ_U64(ext.sec_count, 0x1000);
	TEST_EQ_U64(ext.capacity_bytes, 0x1000ull * 512);
	TEST_EQ_STR(ext.firmware, "AB");
	TEST_EQ_U64(ext.hs_timing, 1);
}
