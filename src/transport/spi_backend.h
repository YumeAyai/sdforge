/*
 * Internal SPI backend contract shared by the GPIO and MMIO implementations.
 * SPDX-License-Identifier: GPL-2.0-only
 */
#ifndef SDFORGE_SPI_BACKEND_H
#define SDFORGE_SPI_BACKEND_H

#include <stdbool.h>
#include <stddef.h>

#include "sdforge/spi.h"

struct sf_spi_backend {
	struct sf_spi_io io;
	void *priv;
	void (*close)(void *priv);
	unsigned delay_us;
	char detail[160];
};

int sf_spi_gpio_backend_init(const struct sf_transport_config *cfg,
			     struct sf_spi_backend *backend, char *err,
			     size_t errlen);
int sf_spi_mmio_backend_init(const struct sf_transport_config *cfg,
			     struct sf_spi_backend *backend, char *err,
			     size_t errlen);

/* Implemented in spi_transport.c. */
int sf_spi_transport_create(const struct sf_transport_config *cfg,
			    struct sf_spi_backend *backend,
			    enum sf_transport_kind kind,
			    struct sf_transport **out, char *err, size_t errlen);

#endif /* SDFORGE_SPI_BACKEND_H */
