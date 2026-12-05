/*
 * MMIO GPIO backend.
 *
 * A memory-mapped bit-bang backend needs three verified facts per SoC:
 * the GPIO bank base address, the register layout, and the pin-to-bit
 * mapping. SDForge does not ship guessed values: the RV1103 platform
 * profile deliberately marks its GPIO bank mapping as unverified, so this
 * backend refuses to run until a board profile supplies confirmed data.
 *
 * The transport kind exists so that adding a verified profile does not
 * change the public architecture. See docs/rescue.md.
 *
 * SPDX-License-Identifier: GPL-2.0-only
 */
#include <stdio.h>
#include <string.h>

#include "sdforge/result.h"
#include "spi_backend.h"

int sf_spi_mmio_backend_init(const struct sf_transport_config *cfg,
			     struct sf_spi_backend *backend, char *err,
			     size_t errlen)
{
	SF_UNUSED(cfg);
	SF_UNUSED(backend);
	sf_set_error(err, errlen,
		     "MMIO GPIO is not enabled: no verified GPIO bank base or "
		     "register layout is available for this platform. Use the "
		     "sysfs or gpiochip backend, or add a verified platform "
		     "profile (see docs/rescue.md).");
	return SF_ENOTSUP;
}

int sf_transport_open_spi_mmio(struct sf_transport **out,
			       const struct sf_transport_config *cfg, char *err,
			       size_t errlen)
{
	SF_UNUSED(out);
	SF_UNUSED(cfg);
	sf_set_error(err, errlen,
		     "MMIO SPI backend unavailable: verified GPIO register "
		     "layout missing for this platform");
	return SF_ENOTSUP;
}
