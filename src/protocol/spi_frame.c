/*
 * SPI command/data framing for SD and MMC cards.
 *
 * The framing layer knows nothing about GPIO: it only calls the byte
 * transfer callback. This keeps CRC, token and timeout handling testable
 * with a simulated card.
 *
 * SPDX-License-Identifier: GPL-2.0-only
 */
#include "sdforge/spi.h"

#include <stdio.h>
#include <string.h>

#include "sdforge/crc.h"
#include "sdforge/result.h"
#include "sdforge/util.h"

#define SPI_TOKEN_START 0xfe
#define SPI_TOKEN_START_ALT 0xfc
#define SPI_TOKEN_BUSY 0xff
#define SPI_DEFAULT_TIMEOUT_MS 1000u

static int bus_xfer(struct sf_spi_io *io, uint8_t *buf, size_t len)
{
	if (!io || !io->xfer || !buf)
		return SF_EINVAL;
	if (len == 0)
		return SF_OK;
	return io->xfer(io->ctx, buf, len);
}

static int bus_cs(struct sf_spi_io *io, bool asserted)
{
	if (!io || !io->cs)
		return SF_EINVAL;
	return io->cs(io->ctx, asserted);
}

int sf_spi_select(struct sf_spi_io *io, bool asserted)
{
	return bus_cs(io, asserted);
}

int sf_spi_idle_clocks(struct sf_spi_io *io, unsigned count)
{
	uint8_t ff = 0xff;
	unsigned i;

	for (i = 0; i < count; i++) {
		int rc = bus_xfer(io, &ff, 1);

		if (rc != SF_OK)
			return rc;
	}
	return SF_OK;
}

static int wait_r1(struct sf_spi_io *io, unsigned timeout_ms, uint8_t *r1)
{
	uint64_t deadline = sf_now_us() + (uint64_t)timeout_ms * 1000u;

	for (;;) {
		uint8_t b = 0xff;
		int rc = bus_xfer(io, &b, 1);

		if (rc != SF_OK)
			return rc;
		if ((b & 0x80) == 0) {
			*r1 = b;
			return SF_OK;
		}
		if (sf_now_us() >= deadline)
			return SF_ETIMEDOUT;
	}
}

static int read_bytes(struct sf_spi_io *io, uint8_t *out, size_t len,
		      unsigned timeout_ms)
{
	uint64_t deadline = sf_now_us() + (uint64_t)timeout_ms * 1000u;
	size_t done = 0;

	while (done < len) {
		uint8_t chunk[64];
		size_t n = len - done;

		if (n > sizeof(chunk))
			n = sizeof(chunk);
		memset(chunk, 0xff, n);
		if (bus_xfer(io, chunk, n) != SF_OK)
			return SF_EIO;
		memcpy(out + done, chunk, n);
		done += n;
		if (done < len && sf_now_us() >= deadline)
			return SF_ETIMEDOUT;
	}
	return SF_OK;
}

int sf_spi_wait_ready(struct sf_spi_io *io, unsigned timeout_ms, uint8_t *last,
		      char *err, size_t errlen)
{
	uint64_t deadline = sf_now_us() + (uint64_t)timeout_ms * 1000u;

	for (;;) {
		uint8_t b = 0xff;
		int rc = bus_xfer(io, &b, 1);

		if (rc != SF_OK) {
			sf_set_error(err, errlen, "SPI transfer failed during busy wait");
			return rc;
		}
		if (last)
			*last = b;
		if (b == 0xff)
			return SF_OK;
		if (sf_now_us() >= deadline) {
			sf_set_error(err, errlen, "card stayed busy for %u ms",
				     timeout_ms);
			return SF_ETIMEDOUT;
		}
	}
}

static int wait_data_token(struct sf_spi_io *io, unsigned timeout_ms,
			   uint8_t *token)
{
	uint64_t deadline = sf_now_us() + (uint64_t)timeout_ms * 1000u;

	for (;;) {
		uint8_t b = 0xff;
		int rc = bus_xfer(io, &b, 1);

		if (rc != SF_OK)
			return rc;
		if (b == SPI_TOKEN_START || b == SPI_TOKEN_START_ALT) {
			*token = b;
			return SF_OK;
		}
		if (b != SPI_TOKEN_BUSY && b != 0x00) {
			/* Data error token: low nibble describes the failure. */
			*token = b;
			return SF_EIO;
		}
		if (sf_now_us() >= deadline)
			return SF_ETIMEDOUT;
	}
}

int sf_spi_command(struct sf_spi_io *io, const struct sf_cmd *cmd,
		   struct sf_response *resp)
{
	uint8_t frame[6];
	uint8_t r1 = 0xff;
	unsigned timeout_ms;
	uint64_t started_us;
	int rc = SF_OK;
	int finish_rc;
	bool data_crc_checked = false;

	if (!io || !cmd || !resp)
		return SF_EINVAL;
	if (cmd->index > 63)
		return SF_EINVAL;
	if ((cmd->dir == SF_DATA_READ || cmd->dir == SF_DATA_WRITE) &&
	    (!cmd->data || cmd->block_size == 0 || cmd->block_count == 0))
		return SF_EINVAL;
	if (cmd->block_size != 0 &&
	    cmd->block_count > SIZE_MAX / cmd->block_size)
		return SF_EINVAL;
	timeout_ms = cmd->timeout_ms ? cmd->timeout_ms : SPI_DEFAULT_TIMEOUT_MS;
	memset(resp, 0, sizeof(*resp));
	resp->crc_ok = true;
	started_us = sf_now_us();

	frame[0] = (uint8_t)(0x40 | cmd->index);
	frame[1] = (uint8_t)(cmd->arg >> 24);
	frame[2] = (uint8_t)(cmd->arg >> 16);
	frame[3] = (uint8_t)(cmd->arg >> 8);
	frame[4] = (uint8_t)cmd->arg;
	frame[5] = (uint8_t)((sf_crc7(frame, 5) << 1) | 1);

	if (bus_cs(io, true) != SF_OK) {
		resp->error = SF_EIO;
		return SF_EIO;
	}
	if (bus_xfer(io, frame, sizeof(frame)) != SF_OK) {
		rc = SF_EIO;
		goto out;
	}
	rc = wait_r1(io, timeout_ms, &r1);
	if (rc != SF_OK) {
		resp->timeout = (rc == SF_ETIMEDOUT);
		goto out;
	}
	resp->r1 = r1;
	resp->illegal_command = (r1 & 0x04) != 0;

	switch (cmd->resp) {
	case SF_RESP_NONE:
		break;
	case SF_RESP_R1:
	case SF_RESP_R1B:
		break;
	case SF_RESP_R2:
		if (read_bytes(io, &resp->raw[0], 1, timeout_ms) != SF_OK) {
			rc = SF_ETIMEDOUT;
			goto out;
		}
		break;
	case SF_RESP_R3:
	case SF_RESP_R7:
		if (read_bytes(io, &resp->extra[0], 4, timeout_ms) != SF_OK) {
			rc = SF_ETIMEDOUT;
			goto out;
		}
		memcpy(resp->raw, resp->extra, 4);
		break;
	default:
		rc = SF_ENOTSUP;
		goto out;
	}

	if (cmd->resp == SF_RESP_R1B) {
		if (sf_spi_wait_ready(io, timeout_ms, NULL, NULL, 0) != SF_OK) {
			resp->busy_timeout = true;
			rc = SF_ETIMEDOUT;
			goto out;
		}
	}

	if (cmd->dir != SF_DATA_NONE && (r1 & 0x04)) {
		rc = SF_ENOTSUP;
		goto out;
	}
	if (cmd->dir != SF_DATA_NONE && (r1 & 0xfd)) {
		rc = SF_EIO;
		goto out;
	}

	if (cmd->dir == SF_DATA_READ) {
		uint8_t token = 0xff;
		size_t total = cmd->block_size * cmd->block_count;
		uint8_t crc_bytes[2];
		uint16_t got_crc;
		uint16_t want_crc;

		rc = wait_data_token(io, timeout_ms, &token);
		if (rc != SF_OK) {
			resp->raw[0] = token;
			resp->timeout = (rc == SF_ETIMEDOUT);
			goto out;
		}
		if (read_bytes(io, cmd->data, total, timeout_ms) != SF_OK) {
			rc = SF_ETIMEDOUT;
			goto out;
		}
		if (read_bytes(io, crc_bytes, 2, timeout_ms) != SF_OK) {
			rc = SF_ETIMEDOUT;
			goto out;
		}
		got_crc = (uint16_t)((uint16_t)crc_bytes[0] << 8 | crc_bytes[1]);
		want_crc = sf_crc16(cmd->data, total);
		data_crc_checked = true;
		resp->crc_ok = (got_crc == want_crc);
		if (!resp->crc_ok) {
			rc = SF_ECRC;
			goto out;
		}
	} else if (cmd->dir == SF_DATA_WRITE) {
		uint8_t token = SPI_TOKEN_START;
		uint8_t crc_bytes[2];
		uint8_t data_response = 0xff;
		size_t total = cmd->block_size * cmd->block_count;
		uint16_t crc = sf_crc16(cmd->data, total);

		crc_bytes[0] = (uint8_t)(crc >> 8);
		crc_bytes[1] = (uint8_t)crc;
		if (bus_xfer(io, &token, 1) != SF_OK ||
		    bus_xfer(io, cmd->data, total) != SF_OK ||
		    bus_xfer(io, crc_bytes, 2) != SF_OK) {
			rc = SF_EIO;
			goto out;
		}
		{
			uint64_t deadline = sf_now_us() +
					    (uint64_t)timeout_ms * 1000u;
			bool got = false;

			while (sf_now_us() < deadline) {
				if (bus_xfer(io, &data_response, 1) != SF_OK) {
					rc = SF_EIO;
					goto out;
				}
				if (data_response != 0xff) {
					got = true;
					break;
				}
			}
			if (!got) {
				rc = SF_ETIMEDOUT;
				goto out;
			}
		}
		if ((data_response & 0x1f) != 0x05) {
			resp->raw[0] = data_response;
			rc = SF_EIO;
			goto out;
		}
		if (sf_spi_wait_ready(io, timeout_ms, NULL, NULL, 0) != SF_OK) {
			resp->busy_timeout = true;
			rc = SF_ETIMEDOUT;
			goto out;
		}
	}

out:
	if (!data_crc_checked)
		resp->crc_ok = true;
	resp->error = rc;
	resp->elapsed_us = (unsigned)(sf_now_us() - started_us);
	finish_rc = bus_cs(io, false);
	sf_spi_idle_clocks(io, 8);
	if (finish_rc != SF_OK && rc == SF_OK)
		rc = finish_rc;
	return rc;
}
