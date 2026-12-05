/*
 * Board profiles for the GPIO rescue path.
 * SPDX-License-Identifier: GPL-2.0-only
 */
#ifndef SDFORGE_PLATFORM_H
#define SDFORGE_PLATFORM_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "sdforge/database.h"
#include "sdforge/sdforge.h"

struct sf_platform_profile {
	const char *id;
	const char *name;
	const char *soc;
	const char *compatible; /* device-tree compatible substring */

	/* Empirically used Linux GPIO numbers for the rescue wiring. */
	int pin_clk;
	int pin_mosi;
	int pin_miso;
	int pin_cs;

	/* Pinmux changes are board-specific and may be unverified. */
	bool pinmux_known;
	unsigned long pinmux_addr[2];
	uint32_t pinmux_set[2];
	uint32_t pinmux_restore[2];

	/* MMIO GPIO backend is only usable with a verified bank base. */
	bool gpio_mmio_known;
	unsigned long gpio_mmio_base;

	enum sf_confidence confidence;
	const char *source;
	const char *notes;
};

/* Detect the running board from device-tree; returns NULL when unknown. */
const struct sf_platform_profile *sf_platform_detect(void);
const struct sf_platform_profile *sf_platform_find(const char *id);
const struct sf_platform_profile *sf_platform_table(size_t *count);

/*
 * Apply or restore the pinmux values through /dev/mem. `apply` must be true
 * for anything to be written; otherwise this is a dry run. The current
 * values are read first and can be restored by calling with restore=true.
 */
int sf_platform_pinmux_apply(const struct sf_platform_profile *p, bool restore,
			     bool apply, bool restore_on_exit, char *err,
			     size_t errlen);

#endif /* SDFORGE_PLATFORM_H */
