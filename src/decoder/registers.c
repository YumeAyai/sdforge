/*
 * OCR, SCR, SSR and EXT_CSD decoders.
 * SPDX-License-Identifier: GPL-2.0-only
 */
#include "sdforge/decoder.h"

#include <stdio.h>
#include <string.h>

#include "decoder_internal.h"
#include "sdforge/crc.h"
#include "sdforge/json.h"
#include "sdforge/result.h"

void sf_decode_ocr(const uint8_t raw[4], struct sf_ocr *out)
{
	memset(out, 0, sizeof(*out));
	out->raw = ((uint32_t)raw[0] << 24) | ((uint32_t)raw[1] << 16) |
		   ((uint32_t)raw[2] << 8) | raw[3];
	out->busy = (out->raw >> 31) & 1;
	out->ccs = (out->raw >> 30) & 1;
	out->uhs2 = (out->raw >> 29) & 1;
	out->s18a = (out->raw >> 24) & 1;
	out->voltage_mask = (out->raw >> 15) & 0x1ff;
}

void sf_ocr_to_json(const struct sf_ocr *ocr, struct sf_json *json)
{
	sf_json_object_begin(json);
	sf_json_kv_uint(json, "raw", ocr->raw);
	sf_json_kv_bool(json, "busy", ocr->busy);
	sf_json_kv_bool(json, "ccs", ocr->ccs);
	sf_json_kv_bool(json, "s18a", ocr->s18a);
	sf_json_kv_bool(json, "uhs2", ocr->uhs2);
	sf_json_kv_uint(json, "voltage_mask", ocr->voltage_mask);
	sf_json_object_end(json);
}

int sf_decode_scr(const uint8_t raw[8], struct sf_scr *out, char *err,
		  size_t errlen)
{
	uint8_t crc;

	if (!raw || !out) {
		sf_set_error(err, errlen, "SCR buffer missing");
		return SF_EINVAL;
	}
	memset(out, 0, sizeof(*out));
	out->structure = (uint8_t)sf_bits(raw, 8, 63, 60);
	out->spec = (uint8_t)sf_bits(raw, 8, 59, 56);
	out->data_after_erase = sf_bits(raw, 8, 55, 55) != 0;
	out->security_supported = sf_bits(raw, 8, 54, 52) != 0;
	out->bus_widths = (uint16_t)sf_bits(raw, 8, 51, 48);
	out->spec3 = sf_bits(raw, 8, 47, 47) != 0;
	out->spec4 = sf_bits(raw, 8, 42, 42) != 0;
	out->specx = (uint8_t)sf_bits(raw, 8, 41, 38);
	crc = (uint8_t)((raw[7] >> 1) & 0x7f);
	out->crc = crc;
	out->crc_ok = (sf_crc7(raw, 7) == crc);
	return SF_OK;
}

void sf_scr_to_json(const struct sf_scr *scr, struct sf_json *json)
{
	sf_json_object_begin(json);
	sf_json_kv_uint(json, "structure", scr->structure);
	sf_json_kv_uint(json, "spec", scr->spec);
	sf_json_kv_bool(json, "spec3", scr->spec3);
	sf_json_kv_bool(json, "spec4", scr->spec4);
	sf_json_kv_uint(json, "specx", scr->specx);
	sf_json_kv_uint(json, "bus_widths", scr->bus_widths);
	sf_json_kv_bool(json, "data_after_erase", scr->data_after_erase);
	sf_json_kv_bool(json, "security_supported", scr->security_supported);
	sf_json_kv_bool(json, "crc_ok", scr->crc_ok);
	sf_json_object_end(json);
}

int sf_decode_ssr(const uint8_t raw[64], struct sf_ssr *out, char *err,
		  size_t errlen)
{
	if (!raw || !out) {
		sf_set_error(err, errlen, "SSR buffer missing");
		return SF_EINVAL;
	}
	memset(out, 0, sizeof(*out));
	out->bus_width = (uint8_t)sf_bits(raw, 64, 511, 510);
	out->speed_class = (uint8_t)sf_bits(raw, 64, 447, 440);
	out->uhs_speed_grade = (uint8_t)sf_bits(raw, 64, 399, 396);
	out->uhs_au_size = (uint8_t)sf_bits(raw, 64, 395, 392);
	out->video_speed_class = (uint8_t)sf_bits(raw, 64, 391, 384);
	out->app_perf_class = (uint8_t)sf_bits(raw, 64, 339, 336);
	out->au_size = (uint8_t)sf_bits(raw, 64, 431, 428);
	out->erase_size = (uint32_t)sf_bits(raw, 64, 423, 408);
	out->discard_support = sf_bits(raw, 64, 313, 313) != 0;
	return SF_OK;
}

void sf_ssr_to_json(const struct sf_ssr *ssr, struct sf_json *json)
{
	sf_json_object_begin(json);
	sf_json_kv_uint(json, "dat_bus_width", ssr->bus_width);
	sf_json_kv_uint(json, "speed_class", ssr->speed_class);
	sf_json_kv_string(json, "speed_class_name",
			  sf_speed_class_name(ssr->speed_class));
	sf_json_kv_uint(json, "uhs_speed_grade", ssr->uhs_speed_grade);
	sf_json_kv_uint(json, "uhs_au_size", ssr->uhs_au_size);
	sf_json_kv_uint(json, "video_speed_class", ssr->video_speed_class);
	sf_json_kv_uint(json, "app_perf_class", ssr->app_perf_class);
	sf_json_kv_uint(json, "au_size", ssr->au_size);
	sf_json_kv_uint(json, "erase_size", ssr->erase_size);
	sf_json_kv_bool(json, "discard_support", ssr->discard_support);
	sf_json_object_end(json);
}

int sf_decode_ext_csd(const uint8_t raw[512], struct sf_ext_csd *out, char *err,
		      size_t errlen)
{
	uint32_t cache_raw;

	if (!raw || !out) {
		sf_set_error(err, errlen, "EXT_CSD buffer missing");
		return SF_EINVAL;
	}
	memset(out, 0, sizeof(*out));
	out->revision = raw[192];
	out->csd_structure = raw[194];
	out->card_type = raw[196];
	out->sec_count = ((uint32_t)raw[212] << 24) |
			 ((uint32_t)raw[213] << 16) |
			 ((uint32_t)raw[214] << 8) | raw[215];
	out->capacity_bytes = (uint64_t)out->sec_count * 512u;
	out->bus_width = raw[183];
	out->hs_timing = raw[185];
	out->partition_config = raw[179];
	out->boot_bus_config = raw[177];
	out->boot_size_bytes = (uint32_t)raw[226] * 128u * 1024u;
	out->rpmb_size_bytes = (uint32_t)raw[168] * 128u * 1024u;
	out->pre_eol_info = raw[267];
	out->life_time_est_a = raw[268];
	out->life_time_est_b = raw[269];
	cache_raw = (uint32_t)raw[249] | ((uint32_t)raw[250] << 8) |
		    ((uint32_t)raw[251] << 16) | ((uint32_t)raw[252] << 24);
	out->cache_size_bytes = cache_raw * 512u;
	memcpy(out->firmware, &raw[254], 8);
	out->firmware[8] = '\0';
	for (int i = 0; i < 8; i++)
		if (out->firmware[i] < 0x20 || out->firmware[i] > 0x7e)
			out->firmware[i] = '\0';
	out->write_protected = false;
	return SF_OK;
}

void sf_ext_csd_to_json(const struct sf_ext_csd *ext, struct sf_json *json)
{
	sf_json_object_begin(json);
	sf_json_kv_uint(json, "revision", ext->revision);
	sf_json_kv_uint(json, "csd_structure", ext->csd_structure);
	sf_json_kv_uint(json, "card_type", ext->card_type);
	sf_json_kv_uint(json, "sec_count", ext->sec_count);
	sf_json_kv_size(json, "capacity_bytes", ext->capacity_bytes);
	sf_json_kv_uint(json, "bus_width", ext->bus_width);
	sf_json_kv_uint(json, "hs_timing", ext->hs_timing);
	sf_json_kv_uint(json, "partition_config", ext->partition_config);
	sf_json_kv_uint(json, "boot_bus_config", ext->boot_bus_config);
	sf_json_kv_size(json, "boot_size_bytes", ext->boot_size_bytes);
	sf_json_kv_size(json, "rpmb_size_bytes", ext->rpmb_size_bytes);
	sf_json_kv_uint(json, "pre_eol_info", ext->pre_eol_info);
	sf_json_kv_uint(json, "life_time_est_a", ext->life_time_est_a);
	sf_json_kv_uint(json, "life_time_est_b", ext->life_time_est_b);
	sf_json_kv_size(json, "cache_size_bytes", ext->cache_size_bytes);
	sf_json_kv_string(json, "firmware", ext->firmware);
	sf_json_kv_bool(json, "write_protected", ext->write_protected);
	sf_json_object_end(json);
}

const char *sf_speed_class_name(uint8_t code)
{
	switch (code & 0x0f) {
	case 0:
		return "class 0";
	case 1:
		return "class 2";
	case 2:
		return "class 4";
	case 3:
		return "class 6";
	case 4:
		return "class 10";
	default:
		return "unknown";
	}
}

const char *sf_sd_spec_name(uint8_t spec)
{
	switch (spec) {
	case 0:
		return "1.0/1.01";
	case 1:
		return "1.10";
	case 2:
		return "2.00";
	case 3:
		return "3.00";
	case 4:
		return "4.00";
	case 5:
		return "5.00";
	case 6:
		return "6.00";
	case 7:
		return "7.00";
	case 8:
		return "8.00";
	case 9:
		return "9.00";
	default:
		return "unknown";
	}
}

const char *sf_bus_width_name(uint8_t bits)
{
	switch (bits) {
	case 0:
		return "1-bit";
	case 2:
		return "4-bit";
	case 3:
		return "8-bit";
	default:
		return "unknown";
	}
}
