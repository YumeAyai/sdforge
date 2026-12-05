/*
 * CID decoding for SD and MMC. The two layouts differ:
 *   SD : MID, OID(16), PNM(5), PRV, PSN(32 @55:24), MDT(12 @19:8)
 *   MMC: MID, OID(16), PNM(6), PRV, PSN(32 @47:16), MDT(8 @15:8)
 * and the MMC manufacturing year depends on the EXT_CSD revision.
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

static uint16_t resolve_mmc_year(uint8_t raw_year, unsigned ext_csd_rev,
				 bool *resolved)
{
	unsigned year = 1997u + raw_year;

	*resolved = false;
	if (ext_csd_rev == 0)
		return (uint16_t)year;
	if (ext_csd_rev >= 5) {
		/*
		 * JEDEC JESD84-B451 moved the epoch; rev >= 9 (2025) uses a
		 * 16-year adjustment window. This mirrors the kernel logic.
		 */
		if (ext_csd_rev >= 9) {
			if (year < 2023)
				year += 16;
		} else if (year < 2010) {
			year += 16;
		}
	}
	*resolved = true;
	return (uint16_t)year;
}

int sf_decode_cid(enum sf_card_type type, const uint8_t raw[16],
		  unsigned ext_csd_rev, struct sf_cid *out, char *err,
		  size_t errlen)
{
	uint8_t crc;

	if (!raw || !out) {
		sf_set_error(err, errlen, "CID buffer missing");
		return SF_EINVAL;
	}
	memset(out, 0, sizeof(*out));
	out->mid = raw[0];
	out->mmc_layout = (type == SF_CARD_MMC);
	if (out->mmc_layout) {
		out->oid = (uint16_t)sf_bits(raw, 16, 119, 104);
		sf_copy_ascii(out->pnm, sizeof(out->pnm), raw + 3, 6);
		out->prv_major = (uint8_t)(raw[9] >> 4);
		out->prv_minor = (uint8_t)(raw[9] & 0x0f);
		out->psn = (uint32_t)sf_bits(raw, 16, 47, 16);
		out->mdt_raw = (uint16_t)sf_bits(raw, 16, 15, 8);
		out->mdt_month = (uint8_t)((out->mdt_raw >> 4) & 0x0f);
		out->mdt_year = resolve_mmc_year((uint8_t)(out->mdt_raw & 0x0f),
						 ext_csd_rev,
						 &out->year_resolved);
	} else {
		out->oid = (uint16_t)sf_bits(raw, 16, 119, 104);
		sf_copy_ascii(out->pnm, sizeof(out->pnm), raw + 3, 5);
		out->prv_major = (uint8_t)(raw[8] >> 4);
		out->prv_minor = (uint8_t)(raw[8] & 0x0f);
		out->psn = (uint32_t)sf_bits(raw, 16, 55, 24);
		out->mdt_raw = (uint16_t)sf_bits(raw, 16, 19, 8);
		out->mdt_year = (uint16_t)(2000 + (out->mdt_raw >> 4));
		out->mdt_month = (uint8_t)(out->mdt_raw & 0x0f);
		out->year_resolved = true;
	}
	crc = (uint8_t)((raw[15] >> 1) & 0x7f);
	out->crc = crc;
	out->crc_ok = (sf_crc7(raw, 15) == crc);
	return SF_OK;
}

void sf_cid_to_json(const struct sf_cid *cid, struct sf_json *json)
{
	sf_json_object_begin(json);
	sf_json_kv_uint(json, "mid", cid->mid);
	sf_json_kv_uint(json, "oid", cid->oid);
	sf_json_kv_string(json, "product_name", cid->pnm);
	sf_json_kv_uint(json, "prv_major", cid->prv_major);
	sf_json_kv_uint(json, "prv_minor", cid->prv_minor);
	sf_json_kv_uint(json, "serial", cid->psn);
	sf_json_kv_uint(json, "mdt_raw", cid->mdt_raw);
	sf_json_kv_uint(json, "mdt_year", cid->mdt_year);
	sf_json_kv_uint(json, "mdt_month", cid->mdt_month);
	sf_json_kv_bool(json, "mdt_year_resolved", cid->year_resolved);
	sf_json_kv_uint(json, "crc7", cid->crc);
	sf_json_kv_bool(json, "crc_ok", cid->crc_ok);
	sf_json_kv_string(json, "layout", cid->mmc_layout ? "mmc" : "sd");
	sf_json_object_end(json);
}
