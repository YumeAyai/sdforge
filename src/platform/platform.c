/*
 * Board profiles and the RV1103 rescue experiment.
 *
 * The RV1103 entries are empirical values recorded on one Luckfox Pico
 * Mini B board. They are NOT taken from a public TRM and are not valid for
 * other boards. The profile is marked low confidence on purpose.
 *
 * SPDX-License-Identifier: GPL-2.0-only
 */
#include "sdforge/platform.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

#include "sdforge/log.h"
#include "sdforge/result.h"
#include "sdforge/util.h"

static const struct sf_platform_profile profiles[] = {
	{
		.id = "rv1103",
		.name = "Luckfox Pico Mini B (RV1103)",
		.soc = "Rockchip RV1103",
		.compatible = "rockchip,rv1103",
		.pin_clk = 100,
		.pin_mosi = 101,
		.pin_miso = 99,
		.pin_cs = 102,
		.pinmux_known = true,
		.pinmux_addr = { 0xff558040UL, 0xff558044UL },
		.pinmux_set = { 0xff000000u, 0xffff0000u },
		.pinmux_restore = { 0xff001100u, 0xffff1111u },
		.gpio_mmio_known = false,
		.gpio_mmio_base = 0,
		.confidence = SF_CONF_LOW,
		.source = "local experiment on one board; README-v0.1; no public TRM",
		.notes = "Pinmux values and GPIO numbers are board-specific and "
			 "were not independently re-verified. GPIO MMIO base is "
			 "deliberately unknown, so the MMIO backend stays disabled.",
	},
};

const struct sf_platform_profile *sf_platform_table(size_t *count)
{
	if (count)
		*count = SF_ARRAY_SIZE(profiles);
	return profiles;
}

const struct sf_platform_profile *sf_platform_find(const char *id)
{
	size_t i;

	if (!id)
		return NULL;
	for (i = 0; i < SF_ARRAY_SIZE(profiles); i++)
		if (sf_equals_ci(profiles[i].id, id) ||
		    sf_contains_ci(profiles[i].name, id))
			return &profiles[i];
	return NULL;
}

static bool read_dt_string(const char *path, char *buf, size_t cap)
{
	FILE *fp = fopen(path, "rb");
	size_t n;

	if (!fp)
		return false;
	n = fread(buf, 1, cap - 1, fp);
	fclose(fp);
	buf[n] = '\0';
	return n > 0;
}

const struct sf_platform_profile *sf_platform_detect(void)
{
	char compat[1024];
	char model[256];
	static const char *paths[] = {
		"/proc/device-tree/compatible",
		"/sys/firmware/devicetree/base/compatible",
	};

	for (size_t i = 0; i < SF_ARRAY_SIZE(paths); i++) {
		if (!read_dt_string(paths[i], compat, sizeof(compat)))
			continue;
		if (strstr(compat, "rv1103") || strstr(compat, "rv1106"))
			return sf_platform_find("rv1103");
	}
	if (read_dt_string("/proc/device-tree/model", model, sizeof(model)) &&
	    (strstr(model, "RV1103") || strstr(model, "rv1103") ||
	     strstr(model, "Luckfox")))
		return sf_platform_find("rv1103");
	return NULL;
}

static volatile uint32_t *map_register(int fd, unsigned long address,
				       void **map_base, size_t *map_len)
{
	long page = sysconf(_SC_PAGESIZE);
	unsigned long page_base = address & ~((unsigned long)page - 1);
	unsigned long offset = address - page_base;
	void *base;

	if (page <= 0)
		return NULL;
	base = mmap(NULL, (size_t)page, PROT_READ | PROT_WRITE, MAP_SHARED, fd,
		    (off_t)page_base);
	if (base == MAP_FAILED)
		return NULL;
	*map_base = base;
	*map_len = (size_t)page;
	return (volatile uint32_t *)((uint8_t *)base + offset);
}

static bool g_saved_valid;
static uint32_t g_saved[2];
static int g_mem_fd = -1;
static void *g_maps[2];
static size_t g_map_lens[2];
static volatile uint32_t *g_regs[2];
static const struct sf_platform_profile *g_applied;

static void pinmux_restore_atexit(void)
{
	if (!g_saved_valid || !g_applied)
		return;
	for (size_t i = 0; i < 2; i++)
		if (g_regs[i])
			*g_regs[i] = g_saved[i];
	SF_LOGW("restored RV1103 pinmux during exit");
	for (size_t i = 0; i < 2; i++) {
		if (g_maps[i])
			munmap(g_maps[i], g_map_lens[i]);
		g_maps[i] = NULL;
		g_regs[i] = NULL;
	}
	if (g_mem_fd >= 0) {
		close(g_mem_fd);
		g_mem_fd = -1;
	}
	g_saved_valid = false;
	g_applied = NULL;
}

int sf_platform_pinmux_apply(const struct sf_platform_profile *p, bool restore,
			     bool apply, bool restore_on_exit, char *err,
			     size_t errlen)
{
	uint32_t current[2] = { 0, 0 };
	uint32_t values[2] = { 0, 0 };

	if (!p) {
		sf_set_error(err, errlen, "no platform profile");
		return SF_EINVAL;
	}
	if (!p->pinmux_known) {
		sf_set_error(err, errlen,
			     "no verified pinmux values for %s", p->id);
		return SF_ENOTSUP;
	}
	if (!apply && !restore) {
		SF_LOGI("pinmux dry run for %s:", p->id);
		for (size_t i = 0; i < 2; i++)
			SF_LOGI("  [%zu] 0x%08lx <- 0x%08x (restore 0x%08x)", i,
				p->pinmux_addr[i], p->pinmux_set[i],
				p->pinmux_restore[i]);
		return SF_OK;
	}
	if (restore && g_saved_valid) {
		for (size_t i = 0; i < 2; i++)
			if (g_regs[i])
				*g_regs[i] = g_saved[i];
		SF_LOGI("pinmux restored from in-process snapshot");
		return SF_OK;
	}
	if (g_mem_fd < 0) {
		g_mem_fd = open("/dev/mem", O_RDWR | O_SYNC | O_CLOEXEC);
		if (g_mem_fd < 0) {
			sf_set_error(err, errlen,
				     "cannot open /dev/mem: %s (need root and "
				     "CONFIG_STRICT_DEVMEM exceptions)",
				     strerror(errno));
			return SF_EPERM;
		}
	}
	for (size_t i = 0; i < 2; i++) {
		if (!g_regs[i]) {
			g_regs[i] = map_register(g_mem_fd, p->pinmux_addr[i],
						 &g_maps[i], &g_map_lens[i]);
			if (!g_regs[i]) {
				sf_set_error(err, errlen,
					     "mmap of 0x%08lx failed: %s",
					     p->pinmux_addr[i],
					     strerror(errno));
				return SF_EIO;
			}
		}
		current[i] = *g_regs[i];
	}
	if (apply) {
		if (!g_saved_valid) {
			g_saved[0] = current[0];
			g_saved[1] = current[1];
			g_saved_valid = true;
		}
		g_applied = p;
		values[0] = p->pinmux_set[0];
		values[1] = p->pinmux_set[1];
	} else {
		/* Restore in a fresh process: use the documented values. */
		values[0] = g_saved_valid ? g_saved[0] : p->pinmux_restore[0];
		values[1] = g_saved_valid ? g_saved[1] : p->pinmux_restore[1];
	}
	for (size_t i = 0; i < 2; i++)
		*g_regs[i] = values[i];
	__sync_synchronize();
	for (size_t i = 0; i < 2; i++) {
		uint32_t got = *g_regs[i];

		if (got != values[i]) {
			sf_set_error(err, errlen,
				     "pinmux readback mismatch at 0x%08lx: "
				     "wrote 0x%08x, read 0x%08x",
				     p->pinmux_addr[i], values[i], got);
			return SF_EIO;
		}
		SF_LOGI("pinmux[%zu] 0x%08lx = 0x%08x", i, p->pinmux_addr[i],
			got);
	}
	static bool registered;

	if (apply && restore_on_exit && !registered) {
		atexit(pinmux_restore_atexit);
		registered = true;
	}
	return SF_OK;
}
