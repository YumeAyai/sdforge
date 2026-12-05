/*
 * Linux sysfs and block-layer device discovery.
 * SPDX-License-Identifier: GPL-2.0-only
 */
#include "sdforge/device.h"

#include <ctype.h>
#include <errno.h>
#include <glob.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "sdforge/log.h"
#include "sdforge/result.h"
#include "sdforge/util.h"

const char *sf_card_type_name(enum sf_card_type type)
{
	switch (type) {
	case SF_CARD_SD:
		return "SD";
	case SF_CARD_MMC:
		return "MMC";
	case SF_CARD_SDIO:
		return "SDIO";
	case SF_CARD_COMBO:
		return "SD combo";
	default:
		return "unknown";
	}
}

const char *sf_bus_kind_name(enum sf_bus_kind bus)
{
	switch (bus) {
	case SF_BUS_NATIVE:
		return "native";
	case SF_BUS_USB:
		return "usb";
	case SF_BUS_SPI:
		return "spi";
	default:
		return "unknown";
	}
}

enum sf_card_type sf_card_type_parse(const char *s)
{
	if (!s)
		return SF_CARD_UNKNOWN;
	if (sf_equals_ci(s, "sd"))
		return SF_CARD_SD;
	if (sf_equals_ci(s, "mmc") || sf_equals_ci(s, "emmc"))
		return SF_CARD_MMC;
	if (sf_equals_ci(s, "sdio"))
		return SF_CARD_SDIO;
	if (sf_equals_ci(s, "sdcombo") || sf_equals_ci(s, "combo"))
		return SF_CARD_COMBO;
	return SF_CARD_UNKNOWN;
}

static int read_attr(const char *dir, const char *name, char *buf, size_t cap)
{
	char path[PATH_MAX];

	if (sf_path_join(path, sizeof(path), dir, name) != SF_OK)
		return SF_ERANGE;
	return sf_read_text(path, buf, cap);
}

static int read_hex_attr(const char *dir, const char *name, uint8_t *out,
			 size_t cap)
{
	char path[PATH_MAX];
	size_t len = 0;

	if (sf_path_join(path, sizeof(path), dir, name) != SF_OK)
		return SF_ERANGE;
	return sf_read_hex(path, out, cap, &len);
}

static uint16_t parse_u16_hex(const char *s)
{
	uint64_t v;

	if (sf_parse_u64(s, &v) != SF_OK)
		return 0;
	return (uint16_t)v;
}

int sf_device_resolve_host(const char *sysfs, char *out, size_t outcap)
{
	char real[PATH_MAX];
	char *slash;

	if (!sysfs || !out)
		return SF_EINVAL;
	if (!realpath(sysfs, real)) {
		sf_strlcpy(real, sysfs, sizeof(real));
	}
	slash = strrchr(real, '/');
	if (!slash)
		return SF_EINVAL;
	*slash = '\0';
	sf_strlcpy(out, real, outcap);
	return SF_OK;
}

static int read_driver(const char *host, char *out, size_t cap)
{
	char path[PATH_MAX];
	char target[PATH_MAX];
	ssize_t n;

	if (sf_path_join(path, sizeof(path), host, "device/driver") != SF_OK)
		return SF_ERANGE;
	n = readlink(path, target, sizeof(target) - 1);
	if (n < 0)
		return SF_ENOENT;
	target[n] = '\0';
	sf_strlcpy(out, sf_basename(target), cap);
	return SF_OK;
}

static void read_host_ios(const char *host, struct sf_device *dev)
{
	char path[PATH_MAX];
	char line[256];
	FILE *fp;
	const char *hostname = sf_basename(host);

	snprintf(path, sizeof(path), "/sys/kernel/debug/%s/ios", hostname);
	fp = fopen(path, "r");
	if (!fp)
		return;
	while (fgets(line, sizeof(line), fp)) {
		char *colon;
		char *value;

		sf_trim(line);
		colon = strchr(line, ':');
		if (!colon)
			continue;
		*colon = '\0';
		value = colon + 1;
		sf_trim(value);
		if (!strcmp(line, "clock")) {
			char *end = NULL;
			unsigned long v = strtoul(value, &end, 10);

			if (end != value)
				dev->clock_hz = (unsigned)v;
		} else if (!strcmp(line, "bus width")) {
			dev->bus_width = (unsigned)strtoul(value, NULL, 10);
		} else if (!strcmp(line, "timing spec")) {
			sf_strlcpy(dev->timing, value, sizeof(dev->timing));
		} else if (!strcmp(line, "signal voltage")) {
			sf_strlcpy(dev->signal_voltage, value,
				   sizeof(dev->signal_voltage));
		}
	}
	fclose(fp);
}

static int read_size_bytes(const char *blockdev, uint64_t *out)
{
	char path[PATH_MAX];
	const char *base = sf_basename(blockdev);
	uint64_t sectors;

	snprintf(path, sizeof(path), "/sys/class/block/%s/size", base);
	if (sf_read_u64(path, &sectors) != SF_OK)
		return SF_ENOENT;
	*out = sectors * 512u;
	return SF_OK;
}

int sf_device_resolve_blockdev(const struct sf_device *dev, char *out,
			       size_t outcap)
{
	if (!dev || !out || !*dev->blockdev)
		return SF_ENOENT;
	if (access(dev->blockdev, F_OK) != 0)
		return SF_ENOENT;
	sf_strlcpy(out, dev->blockdev, outcap);
	return SF_OK;
}

static void find_blockdev(struct sf_device *dev, const char *dir)
{
	char pattern[PATH_MAX];
	glob_t g;
	size_t i;

	snprintf(pattern, sizeof(pattern), "%s/block/mmcblk*", dir);
	memset(&g, 0, sizeof(g));
	if (glob(pattern, 0, NULL, &g) != 0) {
		globfree(&g);
		return;
	}
	for (i = 0; i < g.gl_pathc; i++) {
		const char *base = sf_basename(g.gl_pathv[i]);

		if (strstr(base, "boot") || strstr(base, "rpmb"))
			continue;
		snprintf(dev->blockdev, sizeof(dev->blockdev), "/dev/%s", base);
		read_size_bytes(dev->blockdev, &dev->size_bytes);
		break;
	}
	globfree(&g);
}

int sf_device_load_sysfs(const char *sysfs, struct sf_device *dev, char *err,
			 size_t errlen)
{
	char buf[256];
	char host[PATH_MAX];
	uint8_t ocr[4];
	size_t len = 0;
	uint64_t v;

	if (!sysfs || !dev) {
		sf_set_error(err, errlen, "missing sysfs path");
		return SF_EINVAL;
	}
	memset(dev, 0, sizeof(*dev));
	sf_strlcpy(dev->sysfs_path, sysfs, sizeof(dev->sysfs_path));
	dev->native = true;
	dev->bus = SF_BUS_NATIVE;
	dev->type = SF_CARD_UNKNOWN;

	if (read_attr(sysfs, "type", buf, sizeof(buf)) == SF_OK)
		dev->type = sf_card_type_parse(buf);
	if (read_attr(sysfs, "name", dev->name, sizeof(dev->name)) != SF_OK)
		dev->name[0] = '\0';
	read_attr(sysfs, "date", dev->date, sizeof(dev->date));
	read_attr(sysfs, "fwrev", dev->fwrev, sizeof(dev->fwrev));
	read_attr(sysfs, "hwrev", dev->hwrev, sizeof(dev->hwrev));

	if (read_attr(sysfs, "removable", buf, sizeof(buf)) == SF_OK) {
		bool b;

		if (sf_parse_bool(buf, &b) == SF_OK)
			dev->removable = b;
	}
	if (read_attr(sysfs, "rca", buf, sizeof(buf)) == SF_OK)
		dev->rca = parse_u16_hex(buf);
	if (read_attr(sysfs, "ocr", buf, sizeof(buf)) == SF_OK &&
	    sf_parse_hex(buf, ocr, sizeof(ocr), &len) == SF_OK && len == 4) {
		dev->ocr_raw = ((uint32_t)ocr[0] << 24) |
			       ((uint32_t)ocr[1] << 16) |
			       ((uint32_t)ocr[2] << 8) | ocr[3];
		dev->has_ocr = true;
	}

	if (read_hex_attr(sysfs, "cid", dev->cid, sizeof(dev->cid)) == SF_OK)
		dev->has_cid = true;
	if (read_hex_attr(sysfs, "csd", dev->csd, sizeof(dev->csd)) == SF_OK)
		dev->has_csd = true;
	if (read_hex_attr(sysfs, "scr", dev->scr, sizeof(dev->scr)) == SF_OK)
		dev->has_scr = true;
	if (read_hex_attr(sysfs, "ssr", dev->ssr, sizeof(dev->ssr)) == SF_OK)
		dev->has_ssr = true;
	if (read_hex_attr(sysfs, "ext_csd", dev->ext_csd,
			  sizeof(dev->ext_csd)) == SF_OK) {
		dev->has_ext_csd = true;
		dev->ext_csd_len = 512;
	}
	if (read_attr(sysfs, "rev", buf, sizeof(buf)) == SF_OK) {
		uint64_t rev;

		if (sf_parse_u64(buf, &rev) == SF_OK && rev <= 255) {
			dev->ext_csd_rev = (uint8_t)rev;
			dev->has_ext_csd_rev = true;
		}
	}

	if (sf_device_resolve_host(sysfs, host, sizeof(host)) == SF_OK &&
	    strstr(host, "/mmc_host/")) {
		sf_strlcpy(dev->host, sf_basename(host), sizeof(dev->host));
		read_driver(host, dev->driver, sizeof(dev->driver));
		read_host_ios(host, dev);
	}
	find_blockdev(dev, sysfs);
	if (read_attr(sysfs, "erase_size", buf, sizeof(buf)) == SF_OK) {
		if (sf_parse_u64(buf, &v) == SF_OK)
			dev->erase_size = (uint32_t)v;
	}
	if (dev->type == SF_CARD_MMC)
		dev->is_emmc = true;
	if (!dev->size_bytes && dev->blockdev[0])
		read_size_bytes(dev->blockdev, &dev->size_bytes);
	return SF_OK;
}

static void read_usb_identity(const char *base, struct sf_device *dev)
{
	char path[PATH_MAX];
	char vendor[64] = "";
	char model[64] = "";

	snprintf(path, sizeof(path), "/sys/class/block/%s/device/vendor", base);
	sf_read_text(path, vendor, sizeof(vendor));
	snprintf(path, sizeof(path), "/sys/class/block/%s/device/model", base);
	sf_read_text(path, model, sizeof(model));
	if (vendor[0] || model[0])
		snprintf(dev->name, sizeof(dev->name), "%s %s", vendor, model);
	else
		sf_strlcpy(dev->name, "block device", sizeof(dev->name));
}

int sf_device_load_block(const char *blockdev, struct sf_device *dev, char *err,
			 size_t errlen)
{
	struct stat st;
	char base[64];
	char path[PATH_MAX];
	char real[PATH_MAX];
	char *block_marker;
	if (!blockdev || !dev) {
		sf_set_error(err, errlen, "missing block device");
		return SF_EINVAL;
	}
	if (stat(blockdev, &st) != 0) {
		sf_set_error(err, errlen, "cannot stat %s: %s", blockdev,
			     strerror(errno));
		return SF_ENOENT;
	}
	if (!S_ISBLK(st.st_mode)) {
		sf_set_error(err, errlen, "%s is not a block device", blockdev);
		return SF_EINVAL;
	}
	memset(dev, 0, sizeof(*dev));
	sf_strlcpy(dev->blockdev, blockdev, sizeof(dev->blockdev));
	sf_strlcpy(base, sf_basename(blockdev), sizeof(base));
	sf_strlcpy(dev->name, base, sizeof(dev->name));
	dev->bus = SF_BUS_UNKNOWN;
	read_size_bytes(blockdev, &dev->size_bytes);
	snprintf(path, sizeof(path), "/sys/class/block/%s/removable", base);
	{
		char b[16];

		if (sf_read_text(path, b, sizeof(b)) == SF_OK)
			dev->removable = strcmp(b, "0") != 0;
	}

	/* Is this an mmcblk device? Resolve the card directory if possible. */
	{
		uint64_t part_size = dev->size_bytes;

		snprintf(path, sizeof(path), "/sys/class/block/%s", base);
		if (realpath(path, real)) {
		block_marker = strstr(real, "/block/");
		if (block_marker && strstr(real, "/mmc_host/")) {
			*block_marker = '\0';
			if (sf_device_load_sysfs(real, dev, err, errlen) == SF_OK) {
				sf_strlcpy(dev->blockdev, blockdev,
					   sizeof(dev->blockdev));
				dev->size_bytes = part_size;
				return SF_OK;
			}
			memset(dev, 0, sizeof(*dev));
			sf_strlcpy(dev->blockdev, blockdev,
				   sizeof(dev->blockdev));
		}
	}
	}
	read_usb_identity(base, dev);
	dev->bus = SF_BUS_USB;
	if (!dev->size_bytes)
		read_size_bytes(blockdev, &dev->size_bytes);
	return SF_OK;
}

int sf_device_load(const char *path, struct sf_device *dev, char *err,
		   size_t errlen)
{
	struct stat st;

	if (!path || !dev) {
		sf_set_error(err, errlen, "missing device path");
		return SF_EINVAL;
	}
	if (stat(path, &st) == 0 && S_ISBLK(st.st_mode))
		return sf_device_load_block(path, dev, err, errlen);
	if (stat(path, &st) == 0 && S_ISDIR(st.st_mode))
		return sf_device_load_sysfs(path, dev, err, errlen);
	/* /dev nodes may be absent inside containers; sysfs may still work. */
	if (sf_starts_ci(path, "/sys/"))
		return sf_device_load_sysfs(path, dev, err, errlen);
	return sf_device_load_block(path, dev, err, errlen);
}

int sf_device_is_mounted(const char *blockdev, bool *mounted)
{
	const char *base;
	const char *files[] = { "/proc/self/mounts", "/proc/swaps" };
	FILE *fp;
	size_t i;

	if (!blockdev || !mounted)
		return SF_EINVAL;
	*mounted = false;
	base = sf_basename(blockdev);
	if (!*base)
		return SF_EINVAL;
	for (i = 0; i < SF_ARRAY_SIZE(files); i++) {
		fp = fopen(files[i], "r");
		if (!fp)
			continue;
		{
			char line[1024];

			while (fgets(line, sizeof(line), fp)) {
				char *src = line;
				char *space;
				size_t n = strlen(base);

				while (*src == ' ' || *src == '\t')
					src++;
				space = src;
				while (*space && *space != ' ' && *space != '\t')
					space++;
				*space = '\0';
				if (strncmp(src, "/dev/", 5) == 0)
					src += 5;
				if (strncmp(src, base, n) != 0)
					continue;
				if (src[n] == '\0' || src[n] == 'p' ||
				    isdigit((unsigned char)src[n])) {
					*mounted = true;
					fclose(fp);
					return SF_OK;
				}
			}
		}
		fclose(fp);
	}
	return SF_OK;
}

int sf_device_discover(struct sf_device_list *list, char *err, size_t errlen)
{
	glob_t g;
	size_t i;

	if (!list) {
		sf_set_error(err, errlen, "missing list");
		return SF_EINVAL;
	}
	memset(list, 0, sizeof(*list));
	memset(&g, 0, sizeof(g));
	{
		int grc = glob("/sys/bus/mmc/devices/mmc*:*", 0, NULL, &g);

		if (grc == GLOB_NOMATCH) {
			globfree(&g);
			return SF_OK;
		}
		if (grc != 0) {
			globfree(&g);
			sf_set_error(err, errlen, "MMC discovery failed");
			return SF_EIO;
		}
	}
	for (i = 0; i < g.gl_pathc; i++) {
		struct sf_device dev;
		char sub[SF_ERRLEN];

		if (sf_device_load_sysfs(g.gl_pathv[i], &dev, sub,
					 sizeof(sub)) != SF_OK) {
			SF_LOGW("cannot read %s: %s", g.gl_pathv[i], sub);
			continue;
		}
		{
			struct sf_device *tmp =
				realloc(list->items,
					(list->count + 1) * sizeof(*tmp));

			if (!tmp) {
				globfree(&g);
				sf_device_list_free(list);
				sf_set_error(err, errlen, "out of memory");
				return SF_ENOMEM;
			}
			list->items = tmp;
			list->items[list->count++] = dev;
		}
	}
	globfree(&g);
	return SF_OK;
}

void sf_device_list_free(struct sf_device_list *list)
{
	if (!list)
		return;
	free(list->items);
	list->items = NULL;
	list->count = 0;
}
