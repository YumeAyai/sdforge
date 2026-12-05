/*
 * Card and host description as seen by Linux (sysfs, block layer).
 * SPDX-License-Identifier: GPL-2.0-only
 */
#ifndef SDFORGE_DEVICE_H
#define SDFORGE_DEVICE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "sdforge/sdforge.h"

enum sf_card_type {
	SF_CARD_UNKNOWN = 0,
	SF_CARD_SD,
	SF_CARD_MMC,
	SF_CARD_SDIO,
	SF_CARD_COMBO,
};

enum sf_bus_kind {
	SF_BUS_UNKNOWN = 0,
	SF_BUS_NATIVE, /* native MMC host controller */
	SF_BUS_USB,    /* USB mass-storage reader: block layer only */
	SF_BUS_SPI,    /* bit-banged SPI rescue path */
};

/*
 * A card as observed through a Linux interface. Raw registers are kept
 * verbatim; decoding is a separate, pure step.
 */
struct sf_device {
	char sysfs_path[PATH_MAX];
	char host[64];
	char blockdev[PATH_MAX];
	char name[160];
	char date[16];
	char fwrev[32];
	char hwrev[32];
	char driver[64];

	enum sf_card_type type;
	enum sf_bus_kind bus;
	bool removable;
	bool native;
	bool is_emmc;

	bool has_cid;
	bool has_csd;
	bool has_scr;
	bool has_ssr;
	bool has_ocr;
	bool has_ext_csd;
	bool has_ext_csd_rev;
	uint8_t ext_csd_rev;

	uint8_t cid[16];
	uint8_t csd[16];
	uint8_t scr[8];
	uint8_t ssr[64];
	uint8_t ext_csd[512];
	size_t ext_csd_len;
	uint32_t ocr_raw;
	uint16_t rca;

	uint64_t size_bytes; /* block-device size; 0 when not visible */
	uint32_t erase_size;
	uint32_t boot_size_bytes;
	char speed[32];
	unsigned bus_width;
	unsigned clock_hz;
	char timing[32];
	char signal_voltage[16];
};

struct sf_device_list {
	struct sf_device *items;
	size_t count;
};

const char *sf_card_type_name(enum sf_card_type type);
const char *sf_bus_kind_name(enum sf_bus_kind bus);
enum sf_card_type sf_card_type_parse(const char *s);

/* Enumerate /sys/bus/mmc/devices/mmc*:*. */
int sf_device_discover(struct sf_device_list *list, char *err, size_t errlen);
void sf_device_list_free(struct sf_device_list *list);

/*
 * Load from a sysfs card directory (e.g. /sys/bus/mmc/devices/mmc0:0001)
 * or from a block device path (native mmcblk or USB reader).
 */
int sf_device_load(const char *path, struct sf_device *dev, char *err,
		   size_t errlen);
int sf_device_load_sysfs(const char *sysfs, struct sf_device *dev, char *err,
			 size_t errlen);
int sf_device_load_block(const char *blockdev, struct sf_device *dev, char *err,
			 size_t errlen);

/* Locate the whole-device node for an enumerated card, if one exists. */
int sf_device_resolve_blockdev(const struct sf_device *dev, char *out,
			       size_t outcap);
/* Locate host sysfs directory for a card directory. */
int sf_device_resolve_host(const char *sysfs, char *out, size_t outcap);
/* Check whether a block device (or any partition of it) is mounted. */
int sf_device_is_mounted(const char *blockdev, bool *mounted);

#endif /* SDFORGE_DEVICE_H */
