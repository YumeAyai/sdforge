/*
 * CSD decoding for SD and MMC.
 *
 * Capacity rules:
 *   SD v1.0 : (C_SIZE+1) * 2^(C_SIZE_MULT+2) * 2^READ_BL_LEN
 *   SD v2.0 : (C_SIZE+1) * 512 KiB
 *   SD v3.0 : (C_SIZE28+1) * 512 KiB        (SDUC)
 *   MMC     : same v1 formula, but the CSD only describes the legacy
 *             <=2 GiB view; eMMC capacity comes from EXT_CSD SEC_COUNT.
 *
 * SPDX-License-Identifier: GPL-2.0-only
 */
#include "sdforge/decoder.h"

#include <stdio.h>
#include <string.h>

#include "decoder_internal.h"
#include "sdforge/crc.h"
#include "sdforge/json.h"
#include "sdforge/result.h"

static const uint32_t taac_exp[] = { 1,	10,   100,    1000,
				     10000, 100000, 1000000, 10000000 };
static const uint32_t taac_mant[] = { 0,  10, 12, 13, 15, 20, 25, 30,
				      35, 40, 45, 50, 55, 60, 70, 80 };
static const uint32_t tran_exp[] = { 10000, 100000, 1000000, 10000000,
				     0,	    0,	    0,	      0 };
static const uint8_t tran_mant[] = { 0,  10, 12, 13, 15, 20, 25, 30,
				     35, 40, 45, 50, 55, 60, 70, 80 };

int sf_decode_csd(enum sf_card_type type, const uint8_t raw[16],
		  struct sf_csd *out, char *err, size_t errlen)
{
	unsigned e, m;
	uint8_t crc;

	if (!raw || !out) {
		sf_set_error(err, errlen, "CSD buffer missing");
		return SF_EINVAL;
	}
	memset(out, 0, sizeof(*out));
	out->structure = (uint8_t)sf_bits(raw, 16, 127, 126);
	out->spec_vers = (uint8_t)sf_bits(raw, 16, 125, 122);

	m = (unsigned)sf_bits(raw, 16, 115, 112);
	e = (unsigned)sf_bits(raw, 16, 118, 116);
	out->taac_ns = (taac_exp[e & 7] * taac_mant[m & 15] + 9) / 10;
	out->nsac_clks = (uint32_t)sf_bits(raw, 16, 111, 104) * 100;

	m = (unsigned)sf_bits(raw, 16, 99, 96);
	e = (unsigned)sf_bits(raw, 16, 102, 100);
	out->max_dtr_hz = tran_exp[e & 7] * tran_mant[m & 15];
	out->ccc = (uint16_t)sf_bits(raw, 16, 95, 84);
	out->read_bl_len = (uint8_t)sf_bits(raw, 16, 83, 80);
	out->c_size_mult = (uint8_t)sf_bits(raw, 16, 49, 47);
	out->r2w_factor = (uint8_t)sf_bits(raw, 16, 28, 26);
	out->write_bl_len = (uint8_t)sf_bits(raw, 16, 25, 22);
	out->erase_size = (uint32_t)sf_bits(raw, 16, 45, 39) + 1;
	if (sf_bits(raw, 16, 46, 46))
		out->erase_size = 1;
	out->write_protected = sf_bits(raw, 16, 13, 13) ||
			       sf_bits(raw, 16, 12, 12);

	if (type == SF_CARD_MMC) {
		out->c_size = (uint32_t)sf_bits(raw, 16, 73, 62);
		out->capacity_bytes =
			(uint64_t)(out->c_size + 1)
			<< (out->c_size_mult + 2 + out->read_bl_len);
		/* CSD is only a legacy view; EXT_CSD SEC_COUNT is authoritative. */
		out->capacity_authoritative = false;
	} else {
		switch (out->structure) {
		case 0:
			out->c_size = (uint32_t)sf_bits(raw, 16, 73, 62);
			out->capacity_bytes =
				(uint64_t)(out->c_size + 1)
				<< (out->c_size_mult + 2 +
				    out->read_bl_len);
			out->capacity_authoritative = true;
			break;
		case 1:
			out->c_size = (uint32_t)sf_bits(raw, 16, 69, 48);
			out->capacity_bytes =
				(uint64_t)(out->c_size + 1) * 512u * 1024u;
			out->capacity_authoritative = true;
			break;
		case 2:
			out->c_size = (uint32_t)sf_bits(raw, 16, 75, 48);
			out->capacity_bytes =
				(uint64_t)(out->c_size + 1) * 512u * 1024u;
			out->capacity_authoritative = true;
			break;
		default:
			sf_set_error(err, errlen,
				     "unsupported SD CSD structure %u",
				     out->structure);
			out->capacity_authoritative = false;
			break;
		}
	}

	crc = (uint8_t)((raw[15] >> 1) & 0x7f);
	out->crc = crc;
	out->crc_ok = (sf_crc7(raw, 15) == crc);
	return SF_OK;
}

void sf_csd_to_json(const struct sf_csd *csd, struct sf_json *json)
{
	sf_json_object_begin(json);
	sf_json_kv_uint(json, "structure", csd->structure);
	sf_json_kv_uint(json, "spec_vers", csd->spec_vers);
	sf_json_kv_uint(json, "taac_ns", csd->taac_ns);
	sf_json_kv_uint(json, "nsac_clocks", csd->nsac_clks);
	sf_json_kv_uint(json, "max_dtr_hz", csd->max_dtr_hz);
	sf_json_kv_uint(json, "ccc", csd->ccc);
	sf_json_kv_uint(json, "read_bl_len", csd->read_bl_len);
	sf_json_kv_uint(json, "write_bl_len", csd->write_bl_len);
	sf_json_kv_uint(json, "c_size", csd->c_size);
	sf_json_kv_uint(json, "c_size_mult", csd->c_size_mult);
	sf_json_kv_size(json, "capacity_bytes", csd->capacity_bytes);
	sf_json_kv_bool(json, "capacity_authoritative",
			csd->capacity_authoritative);
	sf_json_kv_uint(json, "erase_size", csd->erase_size);
	sf_json_kv_uint(json, "r2w_factor", csd->r2w_factor);
	sf_json_kv_bool(json, "write_protected", csd->write_protected);
	sf_json_kv_bool(json, "crc_ok", csd->crc_ok);
	sf_json_object_end(json);
}
