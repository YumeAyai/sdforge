/*
 * SD/MMC protocol engine.
 *
 * Safety: this file contains no data-write path. Register reads are checked
 * against the command knowledge base before a frame is sent.
 *
 * SPDX-License-Identifier: GPL-2.0-only
 */
#include "sdforge/protocol.h"

#include <stdio.h>
#include <string.h>

#include "sdforge/crc.h"
#include "sdforge/decoder.h"
#include "sdforge/log.h"
#include "sdforge/result.h"
#include "sdforge/util.h"

#define DEFAULT_CMD_TIMEOUT_MS 1000u
#define INIT_TIMEOUT_MS 3000u

static bool r1_is_illegal(const struct sf_transport *t, uint32_t r1)
{
	if (sf_transport_is_spi(t))
		return (r1 & 0x04u) != 0;
	return (r1 & (1u << 22)) != 0;
}

static bool r1_is_error(const struct sf_transport *t, uint32_t r1)
{
	if (sf_transport_is_spi(t))
		return (r1 & 0x7eu) != 0;
	return (r1 & 0xfff9e008u) != 0;
}

static int exec_cmd(struct sf_transport *t, uint8_t index, uint32_t arg,
		    enum sf_resp_type resp_type, uint8_t *data,
		    size_t block_size, size_t block_count, unsigned timeout_ms,
		    struct sf_response *resp)
{
	struct sf_cmd cmd;

	memset(&cmd, 0, sizeof(cmd));
	cmd.index = index;
	cmd.arg = arg;
	cmd.resp = resp_type;
	cmd.data = data;
	cmd.block_size = block_size;
	cmd.block_count = block_count;
	cmd.timeout_ms = timeout_ms;
	if (data && block_size && block_count)
		cmd.dir = SF_DATA_READ;
	return sf_transport_exec(t, &cmd, resp);
}

static int send_app_prefix(struct sf_transport *t, uint16_t rca,
			   unsigned timeout_ms)
{
	struct sf_response resp;
	uint32_t arg = 0;

	if (!sf_transport_is_spi(t))
		arg = (uint32_t)rca << 16;
	return exec_cmd(t, 55, arg, SF_RESP_R1, NULL, 0, 0, timeout_ms, &resp);
}

int sf_sd_read_register(struct sf_transport *t, const struct sf_sd_state *state,
			bool app, uint8_t index, uint32_t arg, void *buf,
			size_t len, char *err, size_t errlen)
{
	const struct sf_cmd_info *info = sf_cmd_lookup(index, app);
	struct sf_response resp;
	uint32_t real_arg = arg;
	unsigned timeout;
	int rc;

	if (!t || !state || !buf || len == 0) {
		sf_set_error(err, errlen, "invalid register read arguments");
		return SF_EINVAL;
	}
	if (!info) {
		sf_set_error(err, errlen, "%s%u is not in the knowledge base",
			     app ? "ACMD" : "CMD", index);
		return SF_ENOTSUP;
	}
	if (info->risk != SF_CMD_RISK_SAFE &&
	    info->risk != SF_CMD_RISK_STATE) {
		sf_set_error(err, errlen, "%s is %s and is refused",
			     sf_cmd_name(index, app), sf_cmd_risk_name(info->risk));
		return SF_EPERM;
	}
	if (app &&
	    send_app_prefix(t, state->rca, state->spi ? DEFAULT_CMD_TIMEOUT_MS
						      : 500) != SF_OK) {
		sf_set_error(err, errlen, "CMD55 prefix failed");
		return SF_EIO;
	}
	if (!app && !sf_transport_is_spi(t) &&
	    (index == 9 || index == 10 || index == 13 || index == 7))
		real_arg = (uint32_t)state->rca << 16;
	timeout = index == 13 ? 500 : 2000;
	rc = exec_cmd(t, index, real_arg,
		      (sf_transport_is_spi(t) && app && index == 13)
			      ? SF_RESP_R2
			      : SF_RESP_R1,
		      buf, len, 1, timeout, &resp);
	if (rc != SF_OK) {
		sf_set_error(err, errlen, "CMD%u failed: %s", index,
			     sf_strerror(rc));
		return rc;
	}
	if (r1_is_illegal(t, resp.r1)) {
		sf_set_error(err, errlen, "CMD%u not supported (illegal command)",
			     index);
		return SF_ENOTSUP;
	}
	if (r1_is_error(t, resp.r1)) {
		sf_set_error(err, errlen, "CMD%u card error, R1=0x%08x", index,
			     resp.r1);
		return SF_EIO;
	}
	return SF_OK;
}

int sf_sd_send_status(struct sf_transport *t,
		      const struct sf_sd_state *state, uint32_t *r1, char *err,
		      size_t errlen)
{
	struct sf_response resp;
	uint32_t arg = 0;
	int rc;

	if (!t || !state || !r1) {
		sf_set_error(err, errlen, "invalid status arguments");
		return SF_EINVAL;
	}
	if (!sf_transport_is_spi(t))
		arg = (uint32_t)state->rca << 16;
	rc = exec_cmd(t, 13, arg,
		      sf_transport_is_spi(t) ? SF_RESP_R2 : SF_RESP_R1, NULL, 0,
		      0, 500, &resp);
	if (rc != SF_OK) {
		sf_set_error(err, errlen, "CMD13 failed: %s", sf_strerror(rc));
		return rc;
	}
	if (sf_transport_is_spi(t))
		*r1 = ((uint32_t)resp.r1 << 8) | resp.raw[0];
	else
		*r1 = resp.r1;
	return SF_OK;
}

static int read_reg_simple(struct sf_transport *t,
			   const struct sf_sd_state *state, bool app,
			   uint8_t index, void *buf, size_t len, char *err,
			   size_t errlen)
{
	return sf_sd_read_register(t, state, app, index, 0, buf, len, err,
				   errlen);
}

static int read_csd_cid(struct sf_transport *t, struct sf_sd_state *state,
			char *err, size_t errlen)
{
	uint8_t cid[16];
	uint8_t csd[16];
	struct sf_csd decoded;
	int rc;

	rc = read_reg_simple(t, state, false, 10, cid, sizeof(cid), err, errlen);
	if (rc != SF_OK)
		return rc;
	rc = read_reg_simple(t, state, false, 9, csd, sizeof(csd), err, errlen);
	if (rc != SF_OK)
		return rc;
	if (sf_decode_csd(state->mmc ? SF_CARD_MMC : SF_CARD_SD, csd, &decoded,
			  err, errlen) == SF_OK) {
		state->capacity_bytes = decoded.capacity_bytes;
		state->block_count = (uint32_t)(decoded.capacity_bytes / 512u);
		if (state->mmc)
			SF_LOGD("CSD capacity is a legacy view; EXT_CSD wins");
	}
	return SF_OK;
}

int sf_sd_spi_init(struct sf_transport *t, const struct sf_init_options *opts,
		   struct sf_sd_state *state, char *err, size_t errlen)
{
	struct sf_init_options defaults = { 0 };
	struct sf_response resp;
	bool v2 = false;
	uint32_t ocr = 0;
	unsigned timeout;
	int rc;

	if (!t || !state) {
		sf_set_error(err, errlen, "invalid initialization arguments");
		return SF_EINVAL;
	}
	if (!opts)
		opts = &defaults;
	if (opts->mmc)
		return sf_mmc_spi_init(t, opts, state, err, errlen);
	if (!sf_transport_is_spi(t)) {
		sf_set_error(err, errlen, "SPI init requires an SPI transport");
		return SF_ENOTSUP;
	}
	memset(state, 0, sizeof(*state));
	state->spi = true;
	state->block_size = 512;

	/* At least 74 clocks with CS high put the card in native mode. */
	rc = sf_transport_spi_idle_clocks(t, 80);
	if (rc != SF_OK) {
		sf_set_error(err, errlen, "failed to clock the card: %s",
			     sf_strerror(rc));
		return rc;
	}
	rc = exec_cmd(t, 0, 0, SF_RESP_R1, NULL, 0, 0, 500, &resp);
	if (rc != SF_OK || (resp.r1 & 0x7f) != 0x01) {
		sf_set_error(err, errlen,
			     "CMD0 did not enter SPI idle state (R1=0x%02x)",
			     resp.r1 & 0xff);
		return rc != SF_OK ? rc : SF_EIO;
	}

	rc = exec_cmd(t, 8, 0x1aa, SF_RESP_R7, NULL, 0, 0, 500, &resp);
	if (rc == SF_OK && !(resp.r1 & 0x04) && resp.extra[2] == 0x01 &&
	    resp.extra[3] == 0xaa) {
		v2 = true;
	} else if (rc != SF_OK) {
		sf_set_error(err, errlen, "CMD8 timed out");
		return rc;
	} else {
		SF_LOGD("CMD8 rejected: SD v1.x card (R1=0x%02x)", resp.r1 & 0xff);
	}

	timeout = opts->init_timeout_ms ? opts->init_timeout_ms
					: INIT_TIMEOUT_MS;
	{
		uint64_t deadline = sf_now_us() + (uint64_t)timeout * 1000u;
		bool ready = false;

		do {
			rc = send_app_prefix(t, 0, 500);
			if (rc != SF_OK) {
				sf_set_error(err, errlen,
					     "CMD55 failed during ACMD41");
				return rc;
			}
			rc = exec_cmd(t, 41, v2 ? 0x40000000u : 0,
				      SF_RESP_R1, NULL, 0, 0, 500, &resp);
			if (rc != SF_OK) {
				sf_set_error(err, errlen,
					     "ACMD41 failed: %s",
					     sf_strerror(rc));
				return rc;
			}
			if (resp.r1 & 0x04) {
				sf_set_error(err, errlen,
					     "card rejected ACMD41 (not an SD card?)");
				return SF_ENOTSUP;
			}
			if ((resp.r1 & 0x7f) == 0x00) {
				ready = true;
				break;
			}
			if ((resp.r1 & 0x7f) != 0x01) {
				sf_set_error(err, errlen,
					     "ACMD41 error, R1=0x%02x",
					     resp.r1 & 0xff);
				return SF_EIO;
			}
			sf_sleep_ms(10);
		} while (sf_now_us() < deadline);
		if (!ready) {
			sf_set_error(err, errlen,
				     "card did not leave idle within %u ms",
				     timeout);
			return SF_ETIMEDOUT;
		}
	}

	rc = exec_cmd(t, 58, 0, SF_RESP_R3, NULL, 0, 0, 500, &resp);
	if (rc != SF_OK) {
		sf_set_error(err, errlen, "CMD58 failed: %s", sf_strerror(rc));
		return rc;
	}
	ocr = ((uint32_t)resp.extra[0] << 24) |
	      ((uint32_t)resp.extra[1] << 16) |
	      ((uint32_t)resp.extra[2] << 8) | resp.extra[3];
	state->ocr = ocr;
	state->block_addressed = (ocr >> 30) & 1;
	state->sdxc = state->block_addressed && v2;

	if (!state->block_addressed) {
		rc = exec_cmd(t, 16, 512, SF_RESP_R1, NULL, 0, 0, 500, &resp);
		if (rc != SF_OK || (resp.r1 & 0x7f)) {
			sf_set_error(err, errlen,
				     "CMD16 could not set a 512-byte block");
			return SF_EIO;
		}
	}
	state->initialized = true;
	rc = sf_transport_spi_set_addressing(t, state->block_addressed);
	if (rc != SF_OK) {
		sf_set_error(err, errlen, "failed to set transport addressing");
		return rc;
	}

	if (opts->read_cid_csd) {
		char sub[SF_ERRLEN];

		rc = read_csd_cid(t, state, sub, sizeof(sub));
		if (rc != SF_OK)
			SF_LOGD("CSD/CID read failed after init: %s", sub);
		else
			SF_LOGD("card capacity from CSD: %llu bytes",
			     (unsigned long long)state->capacity_bytes);
	}
	return SF_OK;
}

int sf_mmc_spi_init(struct sf_transport *t, const struct sf_init_options *opts,
		    struct sf_sd_state *state, char *err, size_t errlen)
{
	struct sf_init_options defaults = { 0 };
	struct sf_response resp;
	uint64_t deadline;
	uint32_t arg;
	unsigned timeout;
	bool ready = false;
	int rc;

	if (!t || !state) {
		sf_set_error(err, errlen, "invalid initialization arguments");
		return SF_EINVAL;
	}
	if (!opts)
		opts = &defaults;
	if (!sf_transport_is_spi(t)) {
		sf_set_error(err, errlen, "SPI init requires an SPI transport");
		return SF_ENOTSUP;
	}
	memset(state, 0, sizeof(*state));
	state->spi = true;
	state->mmc = true;
	state->block_size = 512;
	rc = sf_transport_spi_idle_clocks(t, 80);
	if (rc != SF_OK) {
		sf_set_error(err, errlen, "failed to clock the card");
		return rc;
	}
	rc = exec_cmd(t, 0, 0, SF_RESP_R1, NULL, 0, 0, 500, &resp);
	if (rc != SF_OK || (resp.r1 & 0x7f) != 0x01) {
		sf_set_error(err, errlen, "CMD0 failed (R1=0x%02x)",
			     resp.r1 & 0xff);
		return rc != SF_OK ? rc : SF_EIO;
	}
	arg = 0x00ff8080u; /* 2.7-3.6 V */
	if (opts->force_block)
		arg |= 1u << 30;
	timeout = opts->init_timeout_ms ? opts->init_timeout_ms
					: INIT_TIMEOUT_MS;
	deadline = sf_now_us() + (uint64_t)timeout * 1000u;
	do {
		rc = exec_cmd(t, 1, arg, SF_RESP_R1, NULL, 0, 0, 500, &resp);
		if (rc != SF_OK) {
			sf_set_error(err, errlen, "CMD1 failed: %s",
				     sf_strerror(rc));
			return rc;
		}
		if ((resp.r1 & 0x7f) == 0x00) {
			ready = true;
			break;
		}
		if ((resp.r1 & 0x7f) != 0x01) {
			sf_set_error(err, errlen, "CMD1 error, R1=0x%02x",
				     resp.r1 & 0xff);
			return SF_EIO;
		}
		sf_sleep_ms(10);
	} while (sf_now_us() < deadline);
	if (!ready) {
		sf_set_error(err, errlen, "MMC did not leave idle");
		return SF_ETIMEDOUT;
	}
	state->block_addressed = opts->force_block;
	if (!state->block_addressed) {
		rc = exec_cmd(t, 16, 512, SF_RESP_R1, NULL, 0, 0, 500, &resp);
		if (rc != SF_OK || (resp.r1 & 0x7f)) {
			sf_set_error(err, errlen, "CMD16 failed");
			return SF_EIO;
		}
	}
	state->initialized = true;
	sf_transport_spi_set_addressing(t, state->block_addressed);
	if (opts->read_cid_csd) {
		char sub[SF_ERRLEN];

		if (read_csd_cid(t, state, sub, sizeof(sub)) != SF_OK)
			SF_LOGD("MMC CSD/CID read failed: %s", sub);
	}
	return SF_OK;
}

int sf_native_probe(struct sf_transport *t, const struct sf_device *dev,
		    struct sf_sd_state *state, char *err, size_t errlen)
{
	struct sf_response resp;
	uint32_t r1 = 0;
	int rc;

	if (!t || !dev || !state) {
		sf_set_error(err, errlen, "invalid native probe arguments");
		return SF_EINVAL;
	}
	if (sf_transport_is_spi(t)) {
		sf_set_error(err, errlen, "native probe cannot use SPI");
		return SF_EINVAL;
	}
	memset(state, 0, sizeof(*state));
	state->mmc = dev->type == SF_CARD_MMC;
	state->rca = dev->rca;
	state->ocr = dev->ocr_raw;
	state->block_size = 512;
	state->capacity_bytes = dev->size_bytes;
	state->block_count = dev->size_bytes / 512u;
	state->has_ext_csd = dev->has_ext_csd;
	state->bus_width = dev->bus_width;
	state->block_addressed = state->mmc ||
				 (dev->has_ocr && ((dev->ocr_raw >> 30) & 1));
	state->initialized = true;
	if (!state->rca) {
		sf_set_error(err, errlen, "card has no RCA in sysfs");
		return SF_ENOTSUP;
	}
	rc = exec_cmd(t, 13, (uint32_t)state->rca << 16, SF_RESP_R1, NULL, 0, 0,
		      500, &resp);
	if (rc != SF_OK) {
		sf_set_error(err, errlen, "CMD13 probe failed: %s",
			     sf_strerror(rc));
		return rc;
	}
	r1 = resp.r1;
	if (r1_is_illegal(t, r1)) {
		sf_set_error(err, errlen, "card rejected CMD13");
		return SF_ENOTSUP;
	}
	if (r1_is_error(t, r1)) {
		sf_set_error(err, errlen,
			     "card reports an error in R1 (0x%08x)", r1);
		return SF_EIO;
	}
	return SF_OK;
}

int sf_mmc_read_ext_csd(struct sf_transport *t,
			const struct sf_sd_state *state, uint8_t *out,
			size_t *outlen, char *err, size_t errlen)
{
	struct sf_response resp;
	int rc;

	if (!t || !state || !out || !outlen) {
		sf_set_error(err, errlen, "invalid EXT_CSD arguments");
		return SF_EINVAL;
	}
	if (sf_transport_is_spi(t)) {
		sf_set_error(err, errlen,
			     "EXT_CSD is read with CMD8, which is SEND_IF_COND in SPI mode");
		return SF_ENOTSUP;
	}
	if (!state->mmc) {
		sf_set_error(err, errlen, "EXT_CSD is an MMC/eMMC register");
		return SF_EINVAL;
	}
	rc = exec_cmd(t, 8, 0, SF_RESP_R1, out, 512, 1, 2000, &resp);
	if (rc != SF_OK) {
		sf_set_error(err, errlen, "EXT_CSD read failed: %s",
			     sf_strerror(rc));
		return rc;
	}
	if (r1_is_error(t, resp.r1)) {
		sf_set_error(err, errlen, "EXT_CSD read R1 error 0x%08x",
			     resp.r1);
		return SF_EIO;
	}
	*outlen = 512;
	return SF_OK;
}

int sf_card_read_blocks(struct sf_transport *t,
			const struct sf_sd_state *state, uint64_t lba, void *buf,
			size_t count, char *err, size_t errlen)
{
	int rc;

	if (!t || !state || !buf || count == 0) {
		sf_set_error(err, errlen, "invalid read arguments");
		return SF_EINVAL;
	}
	if (state->block_addressed && lba > UINT32_MAX) {
		sf_set_error(err, errlen, "LBA %llu exceeds 32-bit addressing",
			     (unsigned long long)lba);
		return SF_ERANGE;
	}
	if (!state->block_addressed && lba * state->block_size > UINT32_MAX) {
		sf_set_error(err, errlen,
			     "byte address for LBA %llu exceeds 32 bits",
			     (unsigned long long)lba);
		return SF_ERANGE;
	}
	rc = sf_transport_read_blocks(t, lba, buf, count, state->block_size);
	if (rc != SF_OK)
		sf_set_error(err, errlen, "block read at LBA %llu failed: %s",
			     (unsigned long long)lba, sf_strerror(rc));
	return rc;
}

void sf_r1_decode(uint32_t r1, struct sf_r1_status *out)
{
	memset(out, 0, sizeof(*out));
	out->raw = r1;
	out->state = (r1 >> 9) & 0x0f;
	out->ready_for_data = ((r1 >> 8) & 1) != 0;
	out->crc_error = ((r1 >> 23) & 1) != 0;
	out->illegal_command = ((r1 >> 22) & 1) != 0;
	out->erase_reset = ((r1 >> 13) & 1) != 0;
	out->error = (r1 & 0xfff9e008u) != 0;
	if (r1 == 0)
		out->error = false;
}

const char *sf_r1_state_name(unsigned state)
{
	static const char *names[] = { "idle",	  "ready", "ident",
				       "stand-by", "transfer", "data",
				       "receive", "programming", "disconnect" };

	if (state < SF_ARRAY_SIZE(names))
		return names[state];
	return "reserved";
}
