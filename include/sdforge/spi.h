/*
 * SPI framing layer, independent of how the pins are toggled.
 * SPDX-License-Identifier: GPL-2.0-only
 */
#ifndef SDFORGE_SPI_H
#define SDFORGE_SPI_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "sdforge/transport.h"

/*
 * Full-duplex byte transfer callback. Implementations must drive MOSI/CLK
 * and sample MISO; they may be slow. Return SF_OK or a negative SF_* code.
 */
struct sf_spi_io {
	void *ctx;
	int (*xfer)(void *ctx, uint8_t *buf, size_t len);
	int (*cs)(void *ctx, bool asserted);
};

int sf_spi_select(struct sf_spi_io *io, bool asserted);
int sf_spi_idle_clocks(struct sf_spi_io *io, unsigned count);

/*
 * Execute one command frame. Handles CRC7, R1/R2/R3/R7, R1b busy wait,
 * read data tokens and CRC16 verification. On transport-level failure the
 * response is still filled as far as possible.
 */
int sf_spi_command(struct sf_spi_io *io, const struct sf_cmd *cmd,
		   struct sf_response *resp);

/* Utility used by the framing layer and tests. */
int sf_spi_wait_ready(struct sf_spi_io *io, unsigned timeout_ms,
		      uint8_t *last, char *err, size_t errlen);

#endif /* SDFORGE_SPI_H */
