/*
 * SD/MMC protocol engine and built-in command knowledge base.
 * SPDX-License-Identifier: GPL-2.0-only
 */
#ifndef SDFORGE_PROTOCOL_H
#define SDFORGE_PROTOCOL_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "sdforge/device.h"
#include "sdforge/transport.h"

struct sf_sd_state {
	bool initialized;
	bool spi;
	bool mmc;
	bool block_addressed;
	bool sdxc;
	bool sduc;
	bool has_ext_csd;
	uint8_t sd_spec;
	uint8_t ext_csd_rev;
	uint16_t rca;
	uint32_t ocr;
	uint64_t capacity_bytes;
	uint32_t block_count;
	unsigned block_size;
	unsigned bus_width;
	uint32_t clock_hz;
};

struct sf_init_options {
	bool mmc;
	bool force_block;
	bool force_byte;
	unsigned probe_timeout_ms;
	unsigned init_timeout_ms;
	bool read_cid_csd;
};

/* Initialise a card over SPI. Safe: no data writes, only state changes. */
int sf_sd_spi_init(struct sf_transport *t, const struct sf_init_options *opts,
		   struct sf_sd_state *state, char *err, size_t errlen);
int sf_mmc_spi_init(struct sf_transport *t, const struct sf_init_options *opts,
		    struct sf_sd_state *state, char *err, size_t errlen);

/* Derive protocol state for a live native card without resetting it. */
int sf_native_probe(struct sf_transport *t, const struct sf_device *dev,
		    struct sf_sd_state *state, char *err, size_t errlen);

/*
 * Send a register-read command and collect its data payload.
 * `app` selects ACMD (CMD55 prefix). The command is rejected when the
 * built-in knowledge base marks it as writing/destructive.
 */
int sf_sd_read_register(struct sf_transport *t, const struct sf_sd_state *state,
			bool app, uint8_t index, uint32_t arg, void *buf,
			size_t len, char *err, size_t errlen);

int sf_sd_send_status(struct sf_transport *t,
		      const struct sf_sd_state *state, uint32_t *r1, char *err,
		      size_t errlen);

int sf_mmc_read_ext_csd(struct sf_transport *t,
			const struct sf_sd_state *state, uint8_t *out,
			size_t *outlen, char *err, size_t errlen);

/* Block reads go through the transport (SPI commands or pread). */
int sf_card_read_blocks(struct sf_transport *t,
			const struct sf_sd_state *state, uint64_t lba, void *buf,
			size_t count, char *err, size_t errlen);

/* Decode the R1 card status word into state/ready/error bits. */
struct sf_r1_status {
	unsigned state;
	bool ready_for_data;
	bool error;
	bool crc_error;
	bool illegal_command;
	bool erase_reset;
	uint32_t raw;
};
void sf_r1_decode(uint32_t r1, struct sf_r1_status *out);
const char *sf_r1_state_name(unsigned state);

enum sf_cmd_risk {
	SF_CMD_RISK_SAFE = 0,  /* read-only, no persistent effect */
	SF_CMD_RISK_STATE,     /* changes transient protocol state */
	SF_CMD_RISK_WRITE,     /* writes card data or configuration */
	SF_CMD_RISK_VENDOR,    /* vendor-specific / unknown semantics */
	SF_CMD_RISK_DESTRUCTIVE,
};

struct sf_cmd_info {
	uint8_t index;
	bool app;
	const char *name;
	const char *summary;
	const char *argument;
	const char *response;
	const char *data;
	const char *versions;
	const char *spi_note;
	const char *state_note;
	const char *side_effects;
	enum sf_cmd_risk risk;
};

const struct sf_cmd_info *sf_cmd_lookup(uint8_t index, bool app);
const struct sf_cmd_info *sf_cmd_lookup_name(const char *name);
const struct sf_cmd_info *sf_cmd_table(size_t *count);
const char *sf_cmd_name(uint8_t index, bool app);
const char *sf_cmd_risk_name(enum sf_cmd_risk risk);
bool sf_cmd_is_read_only(const struct sf_cmd_info *info);
/* Case-insensitive substring search over name/summary/argument/notes. */
int sf_cmd_search_kb(const char *query,
		  void (*cb)(const struct sf_cmd_info *info, void *user),
		  void *user);

#endif /* SDFORGE_PROTOCOL_H */
