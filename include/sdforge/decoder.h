/*
 * Pure register decoders. No I/O, no globals: unit-testable with fixtures.
 * SPDX-License-Identifier: GPL-2.0-only
 */
#ifndef SDFORGE_DECODER_H
#define SDFORGE_DECODER_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "sdforge/device.h"

struct sf_json;

struct sf_cid {
	uint8_t mid;
	uint16_t oid;
	char pnm[9];
	uint8_t prv_major;
	uint8_t prv_minor;
	uint32_t psn;
	uint16_t mdt_year; /* resolved year, 0 if unresolved */
	uint8_t mdt_month;
	uint16_t mdt_raw;
	uint8_t crc;
	bool crc_ok;
	bool mmc_layout;
	bool year_resolved;
};

struct sf_csd {
	uint8_t structure;
	uint8_t spec_vers;
	uint32_t taac_ns;
	uint32_t nsac_clks;
	uint32_t max_dtr_hz;
	uint16_t ccc;
	uint8_t read_bl_len;
	uint8_t write_bl_len;
	uint8_t c_size_mult;
	uint32_t c_size;
	uint64_t capacity_bytes;
	bool capacity_authoritative;
	uint32_t erase_size;
	uint8_t r2w_factor;
	bool write_protected;
	uint8_t crc;
	bool crc_ok;
};

struct sf_ocr {
	uint32_t raw;
	bool busy;
	bool ccs;
	bool s18a;
	bool uhs2;
	uint32_t voltage_mask; /* bits 23:15 */
};

struct sf_scr {
	uint8_t structure;
	uint8_t spec;
	bool spec3;
	bool spec4;
	uint8_t specx;
	uint16_t bus_widths; /* bit0 1-bit, bit2 4-bit, bit3 8-bit (MMC) */
	bool data_after_erase;
	bool security_supported;
	uint8_t crc;
	bool crc_ok;
};

struct sf_ssr {
	uint8_t speed_class;
	uint8_t uhs_speed_grade;
	uint8_t video_speed_class;
	uint8_t app_perf_class;
	uint8_t bus_width;
	uint8_t uhs_au_size;
	uint8_t au_size;
	uint32_t erase_size;
	bool discard_support;
};

struct sf_ext_csd {
	uint8_t revision;
	uint8_t csd_structure;
	uint8_t card_type;
	uint32_t sec_count;
	uint64_t capacity_bytes;
	uint8_t bus_width;
	uint8_t hs_timing;
	uint8_t partition_config;
	uint8_t boot_bus_config;
	uint32_t boot_size_bytes;
	uint32_t rpmb_size_bytes;
	uint8_t pre_eol_info;
	uint8_t life_time_est_a;
	uint8_t life_time_est_b;
	uint32_t cache_size_bytes;
	char firmware[10];
	bool write_protected;
};

/* `type` selects SD or MMC CID bit layout. ext_csd_rev resolves MMC year. */
int sf_decode_cid(enum sf_card_type type, const uint8_t raw[16],
		  unsigned ext_csd_rev, struct sf_cid *out, char *err,
		  size_t errlen);
int sf_decode_csd(enum sf_card_type type, const uint8_t raw[16],
		  struct sf_csd *out, char *err, size_t errlen);
void sf_decode_ocr(const uint8_t raw[4], struct sf_ocr *out);
int sf_decode_scr(const uint8_t raw[8], struct sf_scr *out, char *err,
		  size_t errlen);
int sf_decode_ssr(const uint8_t raw[64], struct sf_ssr *out, char *err,
		  size_t errlen);
int sf_decode_ext_csd(const uint8_t raw[512], struct sf_ext_csd *out, char *err,
		      size_t errlen);

void sf_cid_to_json(const struct sf_cid *cid, struct sf_json *json);
void sf_csd_to_json(const struct sf_csd *csd, struct sf_json *json);
void sf_ocr_to_json(const struct sf_ocr *ocr, struct sf_json *json);
void sf_scr_to_json(const struct sf_scr *scr, struct sf_json *json);
void sf_ssr_to_json(const struct sf_ssr *ssr, struct sf_json *json);
void sf_ext_csd_to_json(const struct sf_ext_csd *ext, struct sf_json *json);

const char *sf_speed_class_name(uint8_t code);
const char *sf_sd_spec_name(uint8_t spec);
const char *sf_bus_width_name(uint8_t bits);

#endif /* SDFORGE_DECODER_H */
