/*
 * CLI command implementations.
 * SPDX-License-Identifier: GPL-2.0-only
 */
#include <ctype.h>
#include <errno.h>
#include <glob.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "sdforge/cli.h"
#include "sdforge/crc.h"
#include "sdforge/database.h"
#include "sdforge/decoder.h"
#include "sdforge/diagnostics.h"
#include "sdforge/device.h"
#include "sdforge/json.h"
#include "sdforge/log.h"
#include "sdforge/platform.h"
#include "sdforge/protocol.h"
#include "sdforge/result.h"
#include "sdforge/spi.h"
#include "sdforge/trace.h"
#include "sdforge/util.h"

#define MAX_READ_BLOCKS 4096

void sf_print_size(FILE *out, uint64_t bytes)
{
	char buf[32];

	fprintf(out, "%s", sf_size_human(bytes, buf, sizeof(buf)));
}

static const char *crc_label(enum sf_card_type type, bool ok, uint8_t crc)
{
	if (ok)
		return "ok";
	if (type == SF_CARD_MMC && crc == 0)
		return "not set";
	return "BAD";
}

const char *sf_severity_marker(int severity)
{
	switch (severity) {
	case SF_SEV_CRITICAL:
		return "!!";
	case SF_SEV_WARNING:
		return "! ";
	case SF_SEV_NOTICE:
		return "* ";
	default:
		return "i ";
	}
}

static struct sf_json *json_start(struct sf_cli *cli)
{
	struct sf_json *j;

	if (cli->format != SF_FORMAT_JSON)
		return NULL;
	j = calloc(1, sizeof(*j));
	if (!j) {
		fprintf(stderr, "sdforge: out of memory\n");
		return NULL;
	}
	sf_json_init(j, stdout, false);
	return j;
}

static int json_end(struct sf_json *j)
{
	int rc;

	if (!j)
		return 0;
	rc = sf_json_ok(j) ? 0 : 1;
	free(j);
	return rc;
}

static const struct sf_table *db_table(struct sf_cli *cli, const char *name)
{
	return cli->db ? sf_db_table(cli->db, name) : NULL;
}

static void print_manufacturer_text(struct sf_cli *cli, const uint8_t cid[16],
				    uint8_t mid, uint16_t oid)
{
	const struct sf_table *table = db_table(cli, "manufacturers");
	const struct sf_row *row;

	if (!table)
		return;
	row = sf_db_lookup_manufacturer(cli->db, mid, oid);
	if (row) {
		const char *vendor = sf_row_get(row, table, "vendor");
		const char *conf = sf_row_get(row, table, "confidence");
		const char *src = sf_row_get(row, table, "source");

		printf("  manufacturer: %s (%s confidence)\n",
		       vendor ? vendor : "unknown",
		       conf ? conf : "unknown");
		if (src && *src)
			printf("  evidence: %s\n", src);
	}
	table = db_table(cli, "cards");
	if (table) {
		row = sf_db_lookup_cid(cli->db, cid);
		if (row) {
			const char *label = sf_row_get(row, table, "label");
			const char *conf = sf_row_get(row, table, "confidence");

			printf("  card sample: %s (%s confidence)\n",
			       label ? label : "observed",
			       conf ? conf : "unknown");
		}
	}
}

static void manufacturer_json(struct sf_cli *cli, struct sf_json *j,
			      const uint8_t cid[16], uint8_t mid, uint16_t oid)
{
	const struct sf_table *table = db_table(cli, "manufacturers");
	const struct sf_row *row;
	const struct sf_table *cards = db_table(cli, "cards");

	sf_json_object_begin(j);
	row = table ? sf_db_lookup_manufacturer(cli->db, mid, oid) : NULL;
	if (row) {
		sf_json_kv_string(j, "vendor",
				  sf_row_get(row, table, "vendor"));
		sf_json_kv_string(j, "confidence",
				  sf_row_get(row, table, "confidence"));
		sf_json_kv_string(j, "source",
				  sf_row_get(row, table, "source"));
		sf_json_kv_string(j, "notes",
				  sf_row_get(row, table, "notes"));
	} else {
		sf_json_kv_null(j, "vendor");
	}
	row = cards ? sf_db_lookup_cid(cli->db, cid) : NULL;
	if (row) {
		sf_json_kv_string(j, "card_label",
				  sf_row_get(row, cards, "label"));
		sf_json_kv_string(j, "card_confidence",
				  sf_row_get(row, cards, "confidence"));
		sf_json_kv_string(j, "card_source",
				  sf_row_get(row, cards, "source"));
	}
	sf_json_object_end(j);
}

static int device_has_any_register(const struct sf_device *dev)
{
	return dev->has_cid || dev->has_csd || dev->has_scr ||
	       dev->has_ssr || dev->has_ocr || dev->has_ext_csd;
}

static void device_summary_json(struct sf_cli *cli, struct sf_json *j,
				const struct sf_device *dev)
{
	SF_UNUSED(cli);
	sf_json_object_begin(j);
	sf_json_kv_string(j, "path",
			  dev->sysfs_path[0] ? dev->sysfs_path : dev->blockdev);
	sf_json_kv_string(j, "type", sf_card_type_name(dev->type));
	sf_json_kv_string(j, "bus", sf_bus_kind_name(dev->bus));
	sf_json_kv_string(j, "name", dev->name);
	sf_json_kv_string(j, "host", dev->host);
	sf_json_kv_string(j, "driver", dev->driver);
	sf_json_kv_string(j, "block_device", dev->blockdev);
	sf_json_kv_size(j, "size_bytes", dev->size_bytes);
	sf_json_kv_uint(j, "clock_hz", dev->clock_hz);
	sf_json_kv_uint(j, "bus_width", dev->bus_width);
	sf_json_kv_string(j, "timing", dev->timing);
	sf_json_kv_string(j, "signal_voltage", dev->signal_voltage);
	sf_json_kv_bool(j, "removable", dev->removable);
	sf_json_kv_bool(j, "native", dev->native);
	sf_json_kv_uint(j, "rca", dev->rca);
	sf_json_kv_bool(j, "has_native_registers",
			device_has_any_register(dev));
	sf_json_object_end(j);
}

static void device_summary_text(const struct sf_device *dev)
{
	char size[32];

	if (dev->size_bytes)
		sf_size_human(dev->size_bytes, size, sizeof(size));
	else
		sf_strlcpy(size, "-", sizeof(size));
	printf("%-46s %-4s %-24s %-10s %s\n",
	       dev->sysfs_path[0] ? dev->sysfs_path : dev->blockdev,
	       sf_card_type_name(dev->type),
	       dev->name[0] ? dev->name : "-", size,
	       dev->blockdev[0] ? dev->blockdev : "-");
	(void)dev;
}

static int diag_decode_device(struct sf_cli *cli, const struct sf_device *dev,
			      bool text)
{
	struct sf_cid cid;
	struct sf_csd csd;
	struct sf_ocr ocr;
	struct sf_scr scr;
	struct sf_ssr ssr;
	unsigned ext_rev = dev->ext_csd_rev;
	bool have_cid = false, have_csd = false;
	char raw[64];
	char human[32];

	if (!text)
		return SF_EINVAL;
	if (dev->has_ext_csd) {
		struct sf_ext_csd ext;

		if (sf_decode_ext_csd(dev->ext_csd, &ext, NULL, 0) == SF_OK)
			ext_rev = ext.revision;
	}
	if (dev->has_cid &&
	    sf_decode_cid(dev->type, dev->cid, ext_rev, &cid, NULL, 0) ==
		    SF_OK)
		have_cid = true;
	if (dev->has_csd &&
	    sf_decode_csd(dev->type, dev->csd, &csd, NULL, 0) == SF_OK)
		have_csd = true;
	sf_hex_encode(dev->cid, 16, raw, sizeof(raw));
	if (have_cid) {
		printf("  CID: %s\n", raw);
		printf("       MID=0x%02X OID=0x%04X PNM=\"%s\" "
		       "PRV=%u.%u PSN=0x%08X MDT=%04u-%02u crc=%s\n",
		       cid.mid, cid.oid, cid.pnm, cid.prv_major,
		       cid.prv_minor, cid.psn, cid.mdt_year, cid.mdt_month,
		       cid.crc_ok ? "ok"
				  : (dev->type == SF_CARD_MMC && cid.crc == 0)
					    ? "not set"
					    : "BAD");
		print_manufacturer_text(cli, dev->cid, cid.mid, cid.oid);
	}
	if (have_csd) {
		printf("  CSD: structure=%u spec=%u capacity=%s "
		       "max_dtr=%u Hz crc=%s\n",
		       csd.structure, csd.spec_vers,
		       sf_size_human(csd.capacity_bytes, human, sizeof(human)),
		       csd.max_dtr_hz,
		       crc_label(dev->type, csd.crc_ok, csd.crc));
		if (!csd.capacity_authoritative)
			printf("       capacity is a legacy CSD view; use "
			       "EXT_CSD/block size for eMMC\n");
	}
	if (dev->has_ocr) {
		uint8_t b[4];

		b[0] = (uint8_t)(dev->ocr_raw >> 24);
		b[1] = (uint8_t)(dev->ocr_raw >> 16);
		b[2] = (uint8_t)(dev->ocr_raw >> 8);
		b[3] = (uint8_t)dev->ocr_raw;
		sf_decode_ocr(b, &ocr);
		printf("  OCR: 0x%08X voltage=0x%02X CCS=%u busy=%u S18A=%u\n",
		       ocr.raw, ocr.voltage_mask, ocr.ccs, ocr.busy, ocr.s18a);
	}
	if (dev->has_scr &&
	    sf_decode_scr(dev->scr, &scr, NULL, 0) == SF_OK)
		printf("  SCR: spec=%u (%s) spec3=%u spec4=%u specx=%u "
		       "bus=0x%X crc=%s\n",
		       scr.spec, sf_sd_spec_name(scr.spec), scr.spec3,
		       scr.spec4, scr.specx, scr.bus_widths,
		       scr.crc == 0 ? "not set"
				    : (scr.crc_ok ? "ok" : "BAD"));
	if (dev->has_ssr &&
	    sf_decode_ssr(dev->ssr, &ssr, NULL, 0) == SF_OK)
		printf("  SSR: speed_class=%s UHS_grade=%u video_class=%u "
		       "app_perf=%u\n",
		       sf_speed_class_name(ssr.speed_class),
		       ssr.uhs_speed_grade, ssr.video_speed_class,
		       ssr.app_perf_class);
	if (dev->has_ext_csd) {
		struct sf_ext_csd ext;

		if (sf_decode_ext_csd(dev->ext_csd, &ext, NULL, 0) == SF_OK)
			printf("  EXT_CSD: rev=%u sec_count=%u capacity=%s "
			       "bus_width=%u hs_timing=%u pre_eol=%u "
			       "life=%u/%u\n",
			       ext.revision, ext.sec_count,
			       sf_size_human(ext.capacity_bytes, human,
					     sizeof(human)),
			       ext.bus_width, ext.hs_timing, ext.pre_eol_info,
			       ext.life_time_est_a, ext.life_time_est_b);
	}
	return SF_OK;
}

static void device_full_json(struct sf_cli *cli, struct sf_device *dev,
			     struct sf_json *j)
{
	struct sf_cid cid;
	struct sf_csd csd;
	struct sf_ocr ocr;
	struct sf_scr scr;
	struct sf_ssr ssr;
	unsigned ext_rev = dev->ext_csd_rev;
	bool have_cid = false, have_csd = false;

	if (dev->has_ext_csd) {
		struct sf_ext_csd ext;

		if (sf_decode_ext_csd(dev->ext_csd, &ext, NULL, 0) == SF_OK)
			ext_rev = ext.revision;
	}
	if (dev->has_cid &&
	    sf_decode_cid(dev->type, dev->cid, ext_rev, &cid, NULL, 0) ==
		    SF_OK)
		have_cid = true;
	if (dev->has_csd &&
	    sf_decode_csd(dev->type, dev->csd, &csd, NULL, 0) == SF_OK)
		have_csd = true;

	sf_json_object_begin(j);
	sf_json_kv_string(j, "path",
			  dev->sysfs_path[0] ? dev->sysfs_path : dev->blockdev);
	sf_json_kv_string(j, "type", sf_card_type_name(dev->type));
	sf_json_kv_string(j, "bus", sf_bus_kind_name(dev->bus));
	sf_json_kv_string(j, "name", dev->name);
	sf_json_kv_string(j, "date", dev->date);
	sf_json_kv_string(j, "fwrev", dev->fwrev);
	sf_json_kv_string(j, "hwrev", dev->hwrev);
	sf_json_kv_string(j, "host", dev->host);
	sf_json_kv_string(j, "driver", dev->driver);
	sf_json_kv_string(j, "block_device", dev->blockdev);
	sf_json_kv_size(j, "size_bytes", dev->size_bytes);
	sf_json_kv_uint(j, "clock_hz", dev->clock_hz);
	sf_json_kv_uint(j, "bus_width", dev->bus_width);
	sf_json_kv_string(j, "timing", dev->timing);
	sf_json_kv_string(j, "signal_voltage", dev->signal_voltage);
	sf_json_kv_bool(j, "removable", dev->removable);
	sf_json_kv_bool(j, "native", dev->native);
	sf_json_kv_uint(j, "rca", dev->rca);
	sf_json_kv_uint(j, "erase_size", dev->erase_size);
	if (dev->has_cid) {
		sf_json_key(j, "cid");
		sf_json_object_begin(j);
		sf_json_kv_hex(j, "raw", dev->cid, 16);
		if (have_cid) {
			sf_json_key(j, "decoded");
			sf_cid_to_json(&cid, j);
			sf_json_key(j, "database");
			manufacturer_json(cli, j, dev->cid, cid.mid, cid.oid);
		}
		sf_json_object_end(j);
	}
	if (dev->has_csd) {
		sf_json_key(j, "csd");
		sf_json_object_begin(j);
		sf_json_kv_hex(j, "raw", dev->csd, 16);
		if (have_csd) {
			sf_json_key(j, "decoded");
			sf_csd_to_json(&csd, j);
		}
		sf_json_object_end(j);
	}
	if (dev->has_ocr) {
		uint8_t b[4];

		b[0] = (uint8_t)(dev->ocr_raw >> 24);
		b[1] = (uint8_t)(dev->ocr_raw >> 16);
		b[2] = (uint8_t)(dev->ocr_raw >> 8);
		b[3] = (uint8_t)dev->ocr_raw;
		sf_decode_ocr(b, &ocr);
		sf_json_key(j, "ocr");
		sf_ocr_to_json(&ocr, j);
	}
	if (dev->has_scr && sf_decode_scr(dev->scr, &scr, NULL, 0) == SF_OK) {
		sf_json_key(j, "scr");
		sf_json_object_begin(j);
		sf_json_kv_hex(j, "raw", dev->scr, 8);
		sf_json_key(j, "decoded");
		sf_scr_to_json(&scr, j);
		sf_json_object_end(j);
	}
	if (dev->has_ssr && sf_decode_ssr(dev->ssr, &ssr, NULL, 0) == SF_OK) {
		sf_json_key(j, "ssr");
		sf_json_object_begin(j);
		sf_json_kv_hex(j, "raw", dev->ssr, 64);
		sf_json_key(j, "decoded");
		sf_ssr_to_json(&ssr, j);
		sf_json_object_end(j);
	}
	if (dev->has_ext_csd) {
		struct sf_ext_csd ext;

		if (sf_decode_ext_csd(dev->ext_csd, &ext, NULL, 0) == SF_OK) {
			sf_json_key(j, "ext_csd");
			sf_ext_csd_to_json(&ext, j);
		}
	}
	sf_json_object_end(j);
}

/* ------------------------------------------------------------------ */
/* list / identify / info                                             */
/* ------------------------------------------------------------------ */

int sf_cmd_list(struct sf_cli *cli, int argc, char **argv)
{
	struct sf_device_list list;
	char err[SF_ERRLEN];
	struct sf_json *j;
	int rc;
	size_t i;

	SF_UNUSED(argc);
	SF_UNUSED(argv);
	rc = sf_device_discover(&list, err, sizeof(err));
	if (rc != SF_OK) {
		fprintf(stderr, "sdforge: %s\n", err);
		return rc;
	}
	j = json_start(cli);
	if (j) {
		sf_json_object_begin(j);
		sf_json_kv_string(j, "schema", "sdforge.devices.v1");
		sf_json_kv_uint(j, "count", list.count);
		sf_json_key(j, "devices");
		sf_json_array_begin(j);
		for (i = 0; i < list.count; i++)
			device_summary_json(cli, j, &list.items[i]);
		sf_json_array_end(j);
		sf_json_object_end(j);
		rc = json_end(j);
	} else {
		if (list.count == 0)
			printf("No enumerated native MMC cards. USB readers "
			       "expose only block-level information.\n");
		else
			printf("%-46s %-4s %-24s %-10s %s\n", "PATH", "TYPE",
			       "NAME", "SIZE", "BLOCK");
		for (i = 0; i < list.count; i++)
			device_summary_text(&list.items[i]);
	}
	sf_device_list_free(&list);
	return rc;
}

static int identify_one(struct sf_cli *cli, struct sf_device *dev, bool json_mode,
			struct sf_json *array)
{
	if (json_mode) {
		device_full_json(cli, dev, array);
		return SF_OK;
	}
	printf("\n%s [%s]", dev->sysfs_path[0] ? dev->sysfs_path : dev->blockdev,
	       sf_card_type_name(dev->type));
	if (dev->host[0])
		printf("  host=%s", dev->host);
	printf("\n");
	if (dev->name[0])
		printf("  name: %s\n", dev->name);
	if (dev->driver[0])
		printf("  driver: %s\n", dev->driver);
	if (dev->clock_hz || dev->bus_width || dev->timing[0]) {
		printf("  bus:");
		if (dev->bus_width)
			printf(" %u-bit", dev->bus_width);
		if (dev->clock_hz)
			printf(" %u Hz", dev->clock_hz);
		if (dev->timing[0])
			printf(" %s", dev->timing);
		if (dev->signal_voltage[0])
			printf(" %s", dev->signal_voltage);
		printf("\n");
	}
	if (dev->blockdev[0])
		printf("  block: %s", dev->blockdev);
	if (dev->size_bytes) {
		printf("  size: ");
		sf_print_size(stdout, dev->size_bytes);
	}
	printf("\n");
	if (!device_has_any_register(dev)) {
		printf("  no native card registers available (USB/block-only "
		       "transport)\n");
		return SF_OK;
	}
	return diag_decode_device(cli, dev, true);
}

int sf_cmd_identify(struct sf_cli *cli, int argc, char **argv)
{
	struct sf_json *j = NULL;
	bool json_mode = cli->format == SF_FORMAT_JSON;
	int rc = SF_OK;

	if (sf_cli_load_db(cli) != SF_OK && cli->db_dir) {
		/* An explicitly requested database must load. */
		return SF_ENOENT;
	}
	if (argc >= 2) {
		struct sf_device dev;

		rc = sf_device_load(argv[1], &dev, NULL, 0);
		if (rc != SF_OK) {
			fprintf(stderr, "sdforge: cannot load %s\n", argv[1]);
			return rc;
		}
		if (json_mode) {
			j = json_start(cli);
			if (!j)
				return SF_ENOMEM;
			sf_json_object_begin(j);
			sf_json_kv_string(j, "schema", "sdforge.device.v1");
			sf_json_key(j, "device");
			device_full_json(cli, &dev, j);
			sf_json_object_end(j);
			return json_end(j);
		}
		return identify_one(cli, &dev, false, NULL);
	} else {
		struct sf_device_list list;
		char err[SF_ERRLEN];

		rc = sf_device_discover(&list, err, sizeof(err));
		if (rc != SF_OK) {
			fprintf(stderr, "sdforge: %s\n", err);
			return rc;
		}
		if (json_mode) {
			size_t i;

			j = json_start(cli);
			if (!j) {
				sf_device_list_free(&list);
				return SF_ENOMEM;
			}
			sf_json_object_begin(j);
			sf_json_kv_string(j, "schema", "sdforge.devices.v1");
			sf_json_kv_uint(j, "count", list.count);
			sf_json_key(j, "devices");
			sf_json_array_begin(j);
			for (i = 0; i < list.count; i++)
				device_full_json(cli, &list.items[i], j);
			sf_json_array_end(j);
			sf_json_object_end(j);
			rc = json_end(j);
		} else {
			if (list.count == 0)
				printf("No enumerated native MMC cards.\n");
			for (size_t i = 0; i < list.count; i++)
				identify_one(cli, &list.items[i], false, NULL);
		}
		sf_device_list_free(&list);
	}
	return rc;
}

int sf_cmd_info(struct sf_cli *cli, int argc, char **argv)
{
	if (argc < 2) {
		fprintf(stderr, "usage: sdforge info PATH\n");
		return SF_EINVAL;
	}
	return sf_cmd_identify(cli, argc, argv);
}

/* ------------------------------------------------------------------ */
/* hosts                                                              */
/* ------------------------------------------------------------------ */

static void host_json(struct sf_json *j, const char *path)
{
	char driver_path[PATH_MAX];
	char target[PATH_MAX];
	char ios[PATH_MAX];
	char line[256];
	ssize_t n;
	FILE *fp;

	sf_json_object_begin(j);
	sf_json_kv_string(j, "path", path);
	sf_json_kv_string(j, "name", sf_basename(path));
	snprintf(driver_path, sizeof(driver_path), "%s/device/driver", path);
	n = readlink(driver_path, target, sizeof(target) - 1);
	if (n > 0) {
		target[n] = '\0';
		sf_json_kv_string(j, "driver", sf_basename(target));
	} else {
		sf_json_kv_null(j, "driver");
	}
	snprintf(ios, sizeof(ios), "/sys/kernel/debug/%s/ios",
		 sf_basename(path));
	fp = fopen(ios, "r");
	if (fp) {
		sf_json_key(j, "ios");
		sf_json_object_begin(j);
		while (fgets(line, sizeof(line), fp)) {
			char *colon;

			sf_trim(line);
			colon = strchr(line, ':');
			if (!colon)
				continue;
			*colon = '\0';
			sf_trim(colon + 1);
			sf_json_kv_string(j, line, colon + 1);
		}
		sf_json_object_end(j);
		fclose(fp);
	} else {
		sf_json_kv_string(j, "ios", "unavailable (debugfs or permission)");
	}
	sf_json_object_end(j);
}

int sf_cmd_hosts(struct sf_cli *cli, int argc, char **argv)
{
	glob_t g;
	struct sf_json *j;
	size_t i;
	int rc = SF_OK;

	SF_UNUSED(argc);
	SF_UNUSED(argv);
	memset(&g, 0, sizeof(g));
	if (glob("/sys/class/mmc_host/mmc*", 0, NULL, &g) == GLOB_NOMATCH) {
		globfree(&g);
		if (cli->format == SF_FORMAT_JSON) {
			j = json_start(cli);
			if (!j)
				return SF_ENOMEM;
			sf_json_object_begin(j);
			sf_json_kv_string(j, "schema", "sdforge.hosts.v1");
			sf_json_kv_uint(j, "count", 0);
			sf_json_key(j, "hosts");
			sf_json_array_begin(j);
			sf_json_array_end(j);
			sf_json_object_end(j);
			return json_end(j);
		}
		printf("No native MMC hosts found.\n");
		return SF_OK;
	}
	if (cli->format == SF_FORMAT_JSON) {
		j = json_start(cli);
		if (!j) {
			globfree(&g);
			return SF_ENOMEM;
		}
		sf_json_object_begin(j);
		sf_json_kv_string(j, "schema", "sdforge.hosts.v1");
		sf_json_kv_uint(j, "count", g.gl_pathc);
		sf_json_key(j, "hosts");
		sf_json_array_begin(j);
		for (i = 0; i < g.gl_pathc; i++)
			host_json(j, g.gl_pathv[i]);
		sf_json_array_end(j);
		sf_json_object_end(j);
		rc = json_end(j);
	} else {
		for (i = 0; i < g.gl_pathc; i++) {
			char driver_path[PATH_MAX];
			char target[PATH_MAX];
			char ios[PATH_MAX];
			char line[256];
			ssize_t n;
			FILE *fp;

			printf("Host: %s\n", g.gl_pathv[i]);
			snprintf(driver_path, sizeof(driver_path), "%s/device/driver",
				 g.gl_pathv[i]);
			n = readlink(driver_path, target, sizeof(target) - 1);
			if (n > 0) {
				target[n] = '\0';
				printf("  Driver: %s\n", sf_basename(target));
			}
			snprintf(ios, sizeof(ios), "/sys/kernel/debug/%s/ios",
				 sf_basename(g.gl_pathv[i]));
			fp = fopen(ios, "r");
			if (fp) {
				while (fgets(line, sizeof(line), fp))
					printf("  %s", line);
				fclose(fp);
			} else {
				printf("  Bus state unavailable (debugfs or "
				       "permissions)\n");
			}
		}
		printf("GPIO takeover capability is never inferred "
		       "automatically.\n");
	}
	globfree(&g);
	return rc;
}

/* ------------------------------------------------------------------ */
/* Transport plumbing                                                 */
/* ------------------------------------------------------------------ */

static int state_from_device(const struct sf_device *dev,
			     struct sf_sd_state *state)
{
	struct sf_csd csd;
	uint64_t capacity;

	memset(state, 0, sizeof(*state));
	state->initialized = true;
	state->mmc = dev->type == SF_CARD_MMC;
	state->rca = dev->rca;
	state->ocr = dev->ocr_raw;
	state->block_size = 512;
	state->has_ext_csd = dev->has_ext_csd;
	state->ext_csd_rev = dev->ext_csd_rev;
	capacity = dev->size_bytes;
	if (!capacity && dev->has_csd &&
	    sf_decode_csd(dev->type, dev->csd, &csd, NULL, 0) == SF_OK)
		capacity = csd.capacity_bytes;
	state->capacity_bytes = capacity;
	state->block_count = (uint32_t)(capacity / 512u);
	if (dev->has_ocr)
		state->block_addressed = state->mmc ||
					 ((dev->ocr_raw >> 30) & 1) != 0;
	else
		state->block_addressed = state->mmc || capacity >= (2ull << 30);
	if (dev->type == SF_CARD_UNKNOWN)
		state->block_addressed = true;
	state->clock_hz = dev->clock_hz;
	state->bus_width = dev->bus_width;
	if (dev->has_ext_csd) {
		struct sf_ext_csd ext;

		if (sf_decode_ext_csd(dev->ext_csd, &ext, NULL, 0) == SF_OK) {
			state->ext_csd_rev = ext.revision;
			state->capacity_bytes = ext.capacity_bytes;
			state->block_count = ext.sec_count;
		}
	}
	return SF_OK;
}

int sf_cli_resolve_pins(struct sf_cli *cli, struct sf_transport_config *cfg,
			char *err, size_t errlen)
{
	if (cli->chardev && !cli->pins_set) {
		sf_set_error(err, errlen,
			     "--chardev uses line offsets relative to --chip; "
			     "pass all four --pin-* values as offsets");
		return SF_EINVAL;
	}
	if (cli->pins_set) {
		cfg->spi.pin_clk = cli->pin_clk;
		cfg->spi.pin_mosi = cli->pin_mosi;
		cfg->spi.pin_miso = cli->pin_miso;
		cfg->spi.pin_cs = cli->pin_cs;
	} else {
		const struct sf_platform_profile *p = sf_platform_detect();

		if (!p) {
			sf_set_error(err, errlen,
				     "no GPIO pins configured and no known "
				     "platform detected; use --pin-clk, "
				     "--pin-mosi, --pin-miso, --pin-cs");
			return SF_EINVAL;
		}
		cfg->spi.pin_clk = p->pin_clk;
		cfg->spi.pin_mosi = p->pin_mosi;
		cfg->spi.pin_miso = p->pin_miso;
		cfg->spi.pin_cs = p->pin_cs;
		SF_LOGI("using pins from platform profile %s (low confidence)",
			p->id);
	}
	if (cfg->spi.pin_clk < 0 || cfg->spi.pin_mosi < 0 ||
	    cfg->spi.pin_miso < 0 || cfg->spi.pin_cs < 0) {
		sf_set_error(err, errlen, "all four --pin-* options are required");
		return SF_EINVAL;
	}
	return SF_OK;
}

static int open_transport(struct sf_cli *cli, enum sf_transport_kind kind,
			  const char *device, uint16_t rca,
			  struct sf_transport **out, char *err, size_t errlen)
{
	struct sf_transport_config cfg;
	int rc;

	memset(&cfg, 0, sizeof(cfg));
	cfg.device = device;
	cfg.rca = rca;
	cfg.direct_io = false;
	cfg.timeout_ms = cli->timeout_ms;
	cfg.spi.chardev = cli->chardev;
	cfg.spi.clk_delay_us = cli->clk_delay_us;
	sf_strlcpy(cfg.spi.chip, cli->chip, sizeof(cfg.spi.chip));
	if (kind == SF_TRANSPORT_SPI_GPIO || kind == SF_TRANSPORT_SPI_MMIO) {
		rc = sf_cli_resolve_pins(cli, &cfg, err, errlen);
		if (rc != SF_OK)
			return rc;
	}
	rc = sf_transport_open(kind, &cfg, out, err, errlen);
	if (rc == SF_OK) {
		sf_transport_set_trace(*out, cli->trace);
		SF_LOGD("opened %s transport", sf_transport_name(*out));
	}
	return rc;
}

static bool mounted_mmc_exists(char *name, size_t namecap)
{
	FILE *fp = fopen("/proc/self/mounts", "r");
	char line[1024];

	if (!fp)
		return false;
	while (fgets(line, sizeof(line), fp)) {
		char *p = line;

		if (strncmp(p, "/dev/mmcblk", 11) != 0)
			continue;
		{
			char *sp = p;

			while (*sp && *sp != ' ' && *sp != '\t')
				sp++;
			*sp = '\0';
			sf_strlcpy(name, p, namecap);
			fclose(fp);
			return true;
		}
	}
	fclose(fp);
	return false;
}

int sf_cli_spi_initialize(struct sf_cli *cli, struct sf_transport *t,
			  struct sf_sd_state *state, char *err, size_t errlen)
{
	struct sf_init_options opts;
	char mounted[PATH_MAX];
	int rc;

	if (!cli->yes && mounted_mmc_exists(mounted, sizeof(mounted))) {
		sf_set_error(err, errlen,
			     "mounted MMC block device %s is present; GPIO "
			     "takeover may disturb it. Unmount it or pass "
			     "--yes if you are certain the rescue target is a "
			     "different card.", mounted);
		return SF_EPERM;
	}

	memset(&opts, 0, sizeof(opts));
	opts.read_cid_csd = true;
	opts.init_timeout_ms = cli->timeout_ms > 5000 ? cli->timeout_ms : 5000;
	rc = sf_sd_spi_init(t, &opts, state, err, errlen);
	if (rc == SF_OK)
		return SF_OK;
	SF_LOGI("SD initialization failed (%s); trying MMC", err);
	rc = sf_mmc_spi_init(t, &opts, state, err, errlen);
	return rc;
}

/* Open a transport able to execute commands and/or read blocks. */
static int open_device_transport(struct sf_cli *cli, const struct sf_device *dev,
				 struct sf_transport **t,
				 struct sf_sd_state *state, char *err,
				 size_t errlen)
{
	int rc;

	if (cli->spi) {
		rc = open_transport(cli, SF_TRANSPORT_SPI_GPIO, "-", 0, t, err,
				    errlen);
		if (rc != SF_OK)
			return rc;
		rc = sf_cli_spi_initialize(cli, *t, state, err, errlen);
		if (rc != SF_OK) {
			sf_transport_close(*t);
			*t = NULL;
			return rc;
		}
		return SF_OK;
	}
	if (!dev->blockdev[0]) {
		sf_set_error(err, errlen,
			     "%s has no block device node; use --spi or run "
			     "with the native MMC device available",
			     dev->sysfs_path[0] ? dev->sysfs_path : "(device)");
		return SF_ENOTSUP;
	}
	state_from_device(dev, state);
	if (cli->ioctl) {
		rc = open_transport(cli, SF_TRANSPORT_MMC_IOCTL, dev->blockdev,
				    dev->rca, t, err, errlen);
	} else {
		rc = open_transport(cli, SF_TRANSPORT_BLOCK, dev->blockdev, 0,
				    t, err, errlen);
	}
	return rc;
}

static int load_device_or_die(const char *path, struct sf_device *dev)
{
	char err[SF_ERRLEN];
	int rc = sf_device_load(path, dev, err, sizeof(err));

	if (rc != SF_OK) {
		fprintf(stderr, "sdforge: %s\n", err[0] ? err : "cannot load device");
		return rc;
	}
	return SF_OK;
}

/* ------------------------------------------------------------------ */
/* Register output                                                    */
/* ------------------------------------------------------------------ */

static void r1_text(uint32_t r1)
{
	struct sf_r1_status st;

	sf_r1_decode(r1, &st);
	printf("R1=0x%08X state=%u (%s) ready=%u error=%u crc=%u illegal=%u\n",
	       r1, st.state, sf_r1_state_name(st.state), st.ready_for_data,
	       st.error, st.crc_error, st.illegal_command);
}

static void r1_json(struct sf_json *j, uint32_t r1)
{
	struct sf_r1_status st;

	sf_r1_decode(r1, &st);
	sf_json_object_begin(j);
	sf_json_kv_uint(j, "raw", r1);
	sf_json_kv_uint(j, "state", st.state);
	sf_json_kv_string(j, "state_name", sf_r1_state_name(st.state));
	sf_json_kv_bool(j, "ready_for_data", st.ready_for_data);
	sf_json_kv_bool(j, "error", st.error);
	sf_json_kv_bool(j, "crc_error", st.crc_error);
	sf_json_kv_bool(j, "illegal_command", st.illegal_command);
	sf_json_object_end(j);
}

static bool register_data(const struct sf_device *dev, const char *name,
			  const uint8_t **data, size_t *len)
{
	static uint8_t ocr[4];

	if (!strcmp(name, "cid") && dev->has_cid) {
		*data = dev->cid;
		*len = 16;
		return true;
	}
	if (!strcmp(name, "csd") && dev->has_csd) {
		*data = dev->csd;
		*len = 16;
		return true;
	}
	if (!strcmp(name, "scr") && dev->has_scr) {
		*data = dev->scr;
		*len = 8;
		return true;
	}
	if (!strcmp(name, "sd-status") && dev->has_ssr) {
		*data = dev->ssr;
		*len = 64;
		return true;
	}
	if (!strcmp(name, "ext-csd") && dev->has_ext_csd) {
		*data = dev->ext_csd;
		*len = 512;
		return true;
	}
	if (!strcmp(name, "ocr") && dev->has_ocr) {
		ocr[0] = (uint8_t)(dev->ocr_raw >> 24);
		ocr[1] = (uint8_t)(dev->ocr_raw >> 16);
		ocr[2] = (uint8_t)(dev->ocr_raw >> 8);
		ocr[3] = (uint8_t)dev->ocr_raw;
		*data = ocr;
		*len = 4;
		return true;
	}
	return false;
}

static void register_text(enum sf_card_type type, unsigned ext_rev,
			  const char *name, const uint8_t *data, size_t len)
{
	char raw[1100];

	sf_hex_encode(data, len, raw, sizeof(raw));
	printf("%s: %s\n", name, raw);
	if (!strcmp(name, "cid")) {
		struct sf_cid cid;

		if (sf_decode_cid(type, data, ext_rev, &cid, NULL, 0) == SF_OK)
			printf("  MID=0x%02X OID=0x%04X PNM=\"%s\" PRV=%u.%u "
			       "PSN=0x%08X MDT=%04u-%02u%s CRC=%s\n",
			       cid.mid, cid.oid, cid.pnm, cid.prv_major,
			       cid.prv_minor, cid.psn, cid.mdt_year,
			       cid.mdt_month,
			       cid.year_resolved ? ""
						 : " (raw year, unresolved)",
			       crc_label(type, cid.crc_ok, cid.crc));
	} else if (!strcmp(name, "csd")) {
		struct sf_csd csd;

		if (sf_decode_csd(type, data, &csd, NULL, 0) == SF_OK) {
			char human[32];

			printf("  structure=%u capacity=%s max_dtr=%u Hz "
			       "physical_erase=%u CRC=%s\n",
			       csd.structure,
			       sf_size_human(csd.capacity_bytes, human,
					     sizeof(human)),
			       csd.max_dtr_hz, csd.erase_size,
			       crc_label(type, csd.crc_ok, csd.crc));
		}
	} else if (!strcmp(name, "scr")) {
		struct sf_scr scr;

		if (sf_decode_scr(data, &scr, NULL, 0) == SF_OK)
			printf("  spec=%u (%s) spec3=%u spec4=%u bus=0x%X "
			       "CRC=%s\n",
			       scr.spec, sf_sd_spec_name(scr.spec), scr.spec3,
			       scr.spec4, scr.bus_widths,
			       scr.crc == 0 ? "not set"
					    : (scr.crc_ok ? "ok" : "BAD"));
	} else if (!strcmp(name, "ocr")) {
		struct sf_ocr ocr;

		sf_decode_ocr(data, &ocr);
		printf("  voltage=0x%02X CCS=%u busy=%u S18A=%u UHS2=%u\n",
		       ocr.voltage_mask, ocr.ccs, ocr.busy, ocr.s18a,
		       ocr.uhs2);
	} else if (!strcmp(name, "sd-status")) {
		struct sf_ssr ssr;

		if (sf_decode_ssr(data, &ssr, NULL, 0) == SF_OK)
			printf("  speed_class=%s UHS=%u video=%u app_perf=%u "
			       "au=%u erase=%u\n",
			       sf_speed_class_name(ssr.speed_class),
			       ssr.uhs_speed_grade, ssr.video_speed_class,
			       ssr.app_perf_class, ssr.au_size,
			       ssr.erase_size);
	} else if (!strcmp(name, "ext-csd")) {
		struct sf_ext_csd ext;

		if (sf_decode_ext_csd(data, &ext, NULL, 0) == SF_OK) {
			char human[32];

			printf("  rev=%u sec_count=%u capacity=%s "
			       "bus_width=%u hs_timing=%u pre_eol=%u "
			       "life=%u/%u fw=\"%s\"\n",
			       ext.revision, ext.sec_count,
			       sf_size_human(ext.capacity_bytes, human,
					     sizeof(human)),
			       ext.bus_width, ext.hs_timing, ext.pre_eol_info,
			       ext.life_time_est_a, ext.life_time_est_b,
			       ext.firmware);
		}
	}
}

static void register_json_value(enum sf_card_type type,
				unsigned ext_rev, struct sf_json *j,
				const char *name, const uint8_t *data,
				size_t len)
{
	sf_json_object_begin(j);
	sf_json_kv_string(j, "name", name);
	sf_json_kv_hex(j, "raw", data, len);
	sf_json_key(j, "decoded");
	if (!strcmp(name, "cid")) {
		struct sf_cid cid;

		if (sf_decode_cid(type, data, ext_rev, &cid, NULL, 0) == SF_OK)
			sf_cid_to_json(&cid, j);
		else
			sf_json_null(j);
	} else if (!strcmp(name, "csd")) {
		struct sf_csd csd;

		if (sf_decode_csd(type, data, &csd, NULL, 0) == SF_OK)
			sf_csd_to_json(&csd, j);
		else
			sf_json_null(j);
	} else if (!strcmp(name, "scr")) {
		struct sf_scr scr;

		if (sf_decode_scr(data, &scr, NULL, 0) == SF_OK)
			sf_scr_to_json(&scr, j);
		else
			sf_json_null(j);
	} else if (!strcmp(name, "ocr")) {
		struct sf_ocr ocr;

		sf_decode_ocr(data, &ocr);
		sf_ocr_to_json(&ocr, j);
	} else if (!strcmp(name, "sd-status")) {
		struct sf_ssr ssr;

		if (sf_decode_ssr(data, &ssr, NULL, 0) == SF_OK)
			sf_ssr_to_json(&ssr, j);
		else
			sf_json_null(j);
	} else if (!strcmp(name, "ext-csd")) {
		struct sf_ext_csd ext;

		if (sf_decode_ext_csd(data, &ext, NULL, 0) == SF_OK)
			sf_ext_csd_to_json(&ext, j);
		else
			sf_json_null(j);
	} else {
		sf_json_null(j);
	}
	sf_json_object_end(j);
}

/* ------------------------------------------------------------------ */
/* get / status / read                                                */
/* ------------------------------------------------------------------ */

static int fetch_register(struct sf_transport *t, struct sf_sd_state *state,
			  const char *name, uint8_t *buf, size_t cap,
			  size_t *len, uint32_t *r1, char *err, size_t errlen)
{
	uint32_t status = 0;

	SF_UNUSED(cap);

	if (!strcmp(name, "cid")) {
		if (sf_sd_read_register(t, state, false, 10, 0, buf, 16, err,
					errlen) != SF_OK)
			return SF_EIO;
		*len = 16;
		return SF_OK;
	}
	if (!strcmp(name, "csd")) {
		if (sf_sd_read_register(t, state, false, 9, 0, buf, 16, err,
					errlen) != SF_OK)
			return SF_EIO;
		*len = 16;
		return SF_OK;
	}
	if (!strcmp(name, "scr")) {
		if (sf_sd_read_register(t, state, true, 51, 0, buf, 8, err,
					errlen) != SF_OK)
			return SF_EIO;
		*len = 8;
		return SF_OK;
	}
	if (!strcmp(name, "sd-status")) {
		if (sf_sd_read_register(t, state, true, 13, 0, buf, 64, err,
					errlen) != SF_OK)
			return SF_EIO;
		*len = 64;
		return SF_OK;
	}
	if (!strcmp(name, "ocr")) {
		struct sf_response resp;
		struct sf_cmd cmd;

		memset(&cmd, 0, sizeof(cmd));
		cmd.index = 58;
		cmd.resp = SF_RESP_R3;
		if (sf_transport_exec(t, &cmd, &resp) != SF_OK)
			return SF_EIO;
		memcpy(buf, resp.extra, 4);
		*len = 4;
		return SF_OK;
	}
	if (!strcmp(name, "ext-csd")) {
		if (!state->mmc) {
			sf_set_error(err, errlen, "EXT_CSD is MMC/eMMC only");
			return SF_ENOTSUP;
		}
		if (sf_mmc_read_ext_csd(t, state, buf, len, err, errlen) != SF_OK)
			return SF_EIO;
		return SF_OK;
	}
	if (!strcmp(name, "status")) {
		if (sf_sd_send_status(t, state, &status, err, errlen) != SF_OK)
			return SF_EIO;
		*r1 = status;
		*len = 0;
		return SF_OK;
	}
	sf_set_error(err, errlen, "unknown register '%s'", name);
	return SF_EINVAL;
}

static const char *normalize_register(const char *name)
{
	if (sf_equals_ci(name, "cid"))
		return "cid";
	if (sf_equals_ci(name, "csd"))
		return "csd";
	if (sf_equals_ci(name, "scr"))
		return "scr";
	if (sf_equals_ci(name, "ocr"))
		return "ocr";
	if (sf_equals_ci(name, "status"))
		return "status";
	if (sf_equals_ci(name, "sd-status") || sf_equals_ci(name, "sd_status") ||
	    sf_equals_ci(name, "ssr"))
		return "sd-status";
	if (sf_equals_ci(name, "ext-csd") || sf_equals_ci(name, "ext_csd") ||
	    sf_equals_ci(name, "extcsd"))
		return "ext-csd";
	return name;
}

int sf_cmd_get(struct sf_cli *cli, int argc, char **argv)
{
	struct sf_device dev;
	struct sf_transport *t = NULL;
	struct sf_sd_state state;
	const uint8_t *offline = NULL;
	size_t offline_len = 0;
	uint8_t buf[512];
	size_t len = 0;
	uint32_t r1 = 0;
	char err[SF_ERRLEN] = "";
	const char *name;
	int rc;

	if (argc < 3) {
		fprintf(stderr,
			"usage: sdforge get PATH REG (cid, csd, scr, ocr, "
			"status, sd-status, ssr, ext-csd)\n");
		return SF_EINVAL;
	}
	name = normalize_register(argv[2]);
	rc = load_device_or_die(argv[1], &dev);
	if (rc != SF_OK)
		return rc;
	sf_cli_load_db(cli);

	if (!cli->spi && (!cli->ioctl || !strcmp(name, "ocr")) &&
	    register_data(&dev, name, &offline, &offline_len)) {
		if (cli->format == SF_FORMAT_JSON) {
			struct sf_json *j = json_start(cli);

			sf_json_object_begin(j);
			sf_json_kv_string(j, "schema", "sdforge.register.v1");
			sf_json_kv_string(j, "device", argv[1]);
			sf_json_kv_string(j, "source", "sysfs");
			sf_json_key(j, "register");
			register_json_value(dev.type, dev.ext_csd_rev, j, name, offline,
					    offline_len);
			sf_json_object_end(j);
			return json_end(j);
		}
		printf("source: sysfs (no command sent)\n");
		register_text(dev.type, dev.ext_csd_rev, name, offline, offline_len);
		return SF_OK;
	}
	if (!cli->spi && !strcmp(name, "ocr") && !dev.has_ocr) {
		fprintf(stderr, "sdforge: OCR is not exposed by sysfs on this "
				"device and CMD58 is SPI-only; use --spi\n");
		return SF_ENOTSUP;
	}

	if (cli->spi) {
		rc = open_transport(cli, SF_TRANSPORT_SPI_GPIO, "-", 0, &t, err,
				    sizeof(err));
		if (rc == SF_OK)
			rc = sf_cli_spi_initialize(cli, t, &state, err, sizeof(err));
	} else {
		if (!dev.rca) {
			fprintf(stderr, "sdforge: no RCA for %s\n", argv[1]);
			return SF_ENOTSUP;
		}
		state_from_device(&dev, &state);
		rc = open_transport(cli, SF_TRANSPORT_MMC_IOCTL, dev.blockdev,
				    dev.rca, &t, err, sizeof(err));
	}
	if (rc != SF_OK) {
		fprintf(stderr, "sdforge: %s\n", err);
		return rc;
	}
	rc = fetch_register(t, &state, name, buf, sizeof(buf), &len, &r1, err,
			    sizeof(err));
	if (rc == SF_OK && !strcmp(name, "status")) {
		if (cli->format == SF_FORMAT_JSON) {
			struct sf_json *j = json_start(cli);

			sf_json_object_begin(j);
			sf_json_kv_string(j, "schema", "sdforge.status.v1");
			sf_json_kv_string(j, "device", argv[1]);
			sf_json_key(j, "status");
			r1_json(j, r1);
			sf_json_object_end(j);
			rc = json_end(j);
		} else {
			r1_text(r1);
		}
	} else if (rc == SF_OK) {
		if (cli->format == SF_FORMAT_JSON) {
			struct sf_json *j = json_start(cli);

			sf_json_object_begin(j);
			sf_json_kv_string(j, "schema", "sdforge.register.v1");
			sf_json_kv_string(j, "device", argv[1]);
			sf_json_kv_string(j, "source",
					  cli->spi ? "spi" : "mmc_ioctl");
			sf_json_key(j, "register");
			register_json_value(state.mmc ? SF_CARD_MMC : dev.type,
					    state.ext_csd_rev, j, name, buf, len);
			sf_json_object_end(j);
			rc = json_end(j);
		} else {
			register_text(state.mmc ? SF_CARD_MMC : dev.type,
			      state.ext_csd_rev, name, buf, len);
		}
	} else {
		fprintf(stderr, "sdforge: %s\n", err);
	}
	sf_transport_close(t);
	return rc;
}

int sf_cmd_status(struct sf_cli *cli, int argc, char **argv)
{
	struct sf_device dev;
	struct sf_transport *t = NULL;
	struct sf_sd_state state;
	uint32_t r1 = 0;
	uint16_t rca;
	char err[SF_ERRLEN] = "";
	int rc;

	if (argc < 2) {
		fprintf(stderr, "usage: sdforge status PATH [RCA]\n");
		return SF_EINVAL;
	}
	rc = load_device_or_die(argv[1], &dev);
	if (rc != SF_OK)
		return rc;
	if (argc >= 3) {
		uint64_t v;

		if (sf_parse_u64(argv[2], &v) != SF_OK || v > 0xffff) {
			fprintf(stderr, "sdforge: invalid RCA\n");
			return SF_EINVAL;
		}
		rca = (uint16_t)v;
		if (dev.rca && rca != dev.rca) {
			fprintf(stderr, "sdforge: RCA does not match sysfs "
					"(0x%04X)\n", dev.rca);
			return SF_EINVAL;
		}
	} else {
		rca = dev.rca;
	}
	if (cli->spi) {
		rc = open_transport(cli, SF_TRANSPORT_SPI_GPIO, "-", 0, &t, err,
				    sizeof(err));
		if (rc == SF_OK)
			rc = sf_cli_spi_initialize(cli, t, &state, err, sizeof(err));
	} else {
		if (!rca) {
			fprintf(stderr, "sdforge: no RCA available; pass one "
					"explicitly\n");
			return SF_EINVAL;
		}
		state_from_device(&dev, &state);
		state.rca = rca;
		rc = open_transport(cli, SF_TRANSPORT_MMC_IOCTL, dev.blockdev,
				    rca, &t, err, sizeof(err));
	}
	if (rc != SF_OK) {
		fprintf(stderr, "sdforge: %s\n", err);
		return rc;
	}
	rc = sf_sd_send_status(t, &state, &r1, err, sizeof(err));
	if (rc != SF_OK) {
		fprintf(stderr, "sdforge: %s\n", err);
		sf_transport_close(t);
		return rc;
	}
	if (cli->format == SF_FORMAT_JSON) {
		struct sf_json *j = json_start(cli);

		sf_json_object_begin(j);
		sf_json_kv_string(j, "schema", "sdforge.status.v1");
		sf_json_kv_string(j, "device", argv[1]);
		sf_json_kv_string(j, "transport", sf_transport_name(t));
		sf_json_key(j, "status");
		r1_json(j, r1);
		sf_json_object_end(j);
		rc = json_end(j);
	} else {
		printf("CMD13 SEND_STATUS via %s\n", sf_transport_name(t));
		r1_text(r1);
	}
	sf_transport_close(t);
	return rc;
}

int sf_cmd_read(struct sf_cli *cli, int argc, char **argv)
{
	struct sf_device dev;
	struct sf_transport *t = NULL;
	struct sf_sd_state state;
	uint64_t lba, count = 1;
	uint8_t *buf;
	size_t total;
	int rc;

	if (argc < 3) {
		fprintf(stderr, "usage: sdforge read PATH LBA [COUNT]\n");
		return SF_EINVAL;
	}
	if (sf_parse_u64(argv[2], &lba) != SF_OK) {
		fprintf(stderr, "sdforge: invalid LBA\n");
		return SF_EINVAL;
	}
	if (argc >= 4 && sf_parse_u64(argv[3], &count) != SF_OK) {
		fprintf(stderr, "sdforge: invalid block count\n");
		return SF_EINVAL;
	}
	if (count == 0 || count > MAX_READ_BLOCKS) {
		fprintf(stderr, "sdforge: count must be 1..%d\n",
			MAX_READ_BLOCKS);
		return SF_EINVAL;
	}
	rc = load_device_or_die(argv[1], &dev);
	if (rc != SF_OK)
		return rc;
	rc = open_device_transport(cli, &dev, &t, &state, NULL, 0);
	if (rc != SF_OK) {
		/* open_device_transport wrote no message with err=NULL. */
		fprintf(stderr, "sdforge: cannot open a readable transport for "
				"%s (use --spi for a prepared rescue setup)\n",
			argv[1]);
		return rc;
	}
	if (count > SIZE_MAX / state.block_size) {
		sf_transport_close(t);
		return SF_ERANGE;
	}
	total = (size_t)count * state.block_size;
	buf = malloc(total);
	if (!buf) {
		sf_transport_close(t);
		return SF_ENOMEM;
	}
	rc = sf_card_read_blocks(t, &state, lba, buf, (size_t)count, NULL, 0);
	if (rc != SF_OK) {
		fprintf(stderr, "sdforge: read failed at LBA %llu\n",
			(unsigned long long)lba);
		free(buf);
		sf_transport_close(t);
		return rc;
	}
	if (cli->format == SF_FORMAT_JSON) {
		struct sf_json *j = json_start(cli);

		sf_json_object_begin(j);
		sf_json_kv_string(j, "schema", "sdforge.read.v1");
		sf_json_kv_string(j, "device", argv[1]);
		sf_json_kv_string(j, "transport", sf_transport_name(t));
		sf_json_kv_uint(j, "lba", lba);
		sf_json_kv_uint(j, "count", count);
		sf_json_kv_uint(j, "block_size", state.block_size);
		sf_json_key(j, "blocks");
		sf_json_array_begin(j);
		for (uint64_t i = 0; i < count; i++) {
			sf_json_object_begin(j);
			sf_json_kv_uint(j, "lba", lba + i);
			sf_json_kv_hex(j, "data",
				       buf + i * state.block_size,
				       state.block_size);
			sf_json_object_end(j);
		}
		sf_json_array_end(j);
		sf_json_object_end(j);
		rc = json_end(j);
	} else {
		for (uint64_t i = 0; i < count; i++) {
			printf("LBA %llu\n", (unsigned long long)(lba + i));
			sf_hex_dump(stdout, buf + i * state.block_size,
				    state.block_size, lba + i);
		}
	}
	free(buf);
	sf_transport_close(t);
	return rc;
}

/* ------------------------------------------------------------------ */
/* rawcmd                                                             */
/* ------------------------------------------------------------------ */

static bool info_has_data(const struct sf_cmd_info *info)
{
	const char *d;

	if (!info || !info->data)
		return false;
	d = info->data;
	if (!strcmp(d, "-") || !strcmp(d, "0") || strstr(d, "no data") ||
	    strstr(d, "No data"))
		return false;
	return true;
}

static enum sf_resp_type info_resp_type(const struct sf_cmd_info *info,
					uint8_t index, bool spi)
{
	if (!info)
		return SF_RESP_R1;
	if (spi && index == 13)
		return SF_RESP_R2;
	if (strstr(info->response, "R2"))
		return SF_RESP_R2;
	if (strstr(info->response, "R3"))
		return SF_RESP_R3;
	if (strstr(info->response, "R7"))
		return SF_RESP_R7;
	if (strstr(info->response, "R1b"))
		return SF_RESP_R1B;
	return SF_RESP_R1;
}

static bool confirm(const char *prompt)
{
	char line[16];

	printf("%s Type YES to continue: ", prompt);
	fflush(stdout);
	if (!fgets(line, sizeof(line), stdin))
		return false;
	return strcmp(line, "YES\n") == 0 || strcmp(line, "YES") == 0;
}

int sf_cmd_rawcmd(struct sf_cli *cli, int argc, char **argv)
{
	struct sf_device dev;
	struct sf_transport *t = NULL;
	struct sf_sd_state state;
	struct sf_cmd cmd;
	struct sf_response resp;
	const struct sf_cmd_info *info;
	uint8_t index;
	uint32_t arg = 0;
	uint8_t *data = NULL;
	size_t data_len = 0;
	char err[SF_ERRLEN] = "";
	int rc;
	int pos = 3;

	if (argc < 3) {
		fprintf(stderr,
			"usage: sdforge rawcmd PATH CMD [ARG] [--len N]\n"
			"  --len 512 reads one block (CMD56 read direction only)\n");
		return SF_EINVAL;
	}
	if (sf_parse_u32(argv[2], &arg) != SF_OK || arg > 63) {
		fprintf(stderr, "sdforge: command index must be 0..63\n");
		return SF_EINVAL;
	}
	index = (uint8_t)arg;
	arg = 0;
	if (pos < argc && argv[pos][0] != '-') {
		if (sf_parse_u32(argv[pos], &arg) != SF_OK) {
			fprintf(stderr, "sdforge: invalid argument\n");
			return SF_EINVAL;
		}
		pos++;
	}
	while (pos < argc) {
		if (!strcmp(argv[pos], "--len") && pos + 1 < argc) {
			uint64_t v;

			if (sf_parse_u64(argv[++pos], &v) != SF_OK ||
			    v != 512) {
				fprintf(stderr,
					"sdforge: --len must be 512 (one SD "
					"block)\n");
				return SF_EINVAL;
			}
			data_len = (size_t)v;
			pos++;
		} else {
			fprintf(stderr, "sdforge: unknown option '%s'\n",
				argv[pos]);
			return SF_EINVAL;
		}
	}
	info = sf_cmd_lookup(index, false);
	if (!info) {
		if (!cli->allow_unsafe) {
			fprintf(stderr,
				"sdforge: CMD%u is not in the knowledge base; "
				"pass --unsafe to send it\n", index);
			return SF_EPERM;
		}
	} else if (info->risk >= SF_CMD_RISK_WRITE && !cli->allow_unsafe) {
		fprintf(stderr, "sdforge: %s is %s; pass --unsafe to send it\n",
			sf_cmd_name(index, false),
			sf_cmd_risk_name(info->risk));
		return SF_EPERM;
	}
	if (!cli->spi && index == 8) {
		fprintf(stderr,
			"sdforge: CMD8 is SEND_EXT_CSD in MMC mode and needs a "
			"data read; use 'get ext-csd'.\n");
		return SF_ENOTSUP;
	}
	if (data_len) {
		if (index != 56 || !(arg & 1)) {
			fprintf(stderr,
				"sdforge: raw data reads are limited to CMD56 "
				"with direction bit 0 set (arg & 1).\n");
			return SF_ENOTSUP;
		}
	} else if (info_has_data(info)) {
		fprintf(stderr,
			"sdforge: %s transfers data; pass --len 512 for a CMD56 "
			"read, or use get/read.\n",
			sf_cmd_name(index, false));
		return SF_ENOTSUP;
	}
	rc = load_device_or_die(argv[1], &dev);
	if (rc != SF_OK)
		return rc;
	if (cli->spi) {
		rc = open_transport(cli, SF_TRANSPORT_SPI_GPIO, "-", 0, &t, err,
				    sizeof(err));
		if (rc == SF_OK)
			rc = sf_cli_spi_initialize(cli, t, &state, err,
						   sizeof(err));
	} else {
		state_from_device(&dev, &state);
		if (!dev.rca) {
			fprintf(stderr, "sdforge: no RCA; native raw commands "
					"need a selected card\n");
			return SF_ENOTSUP;
		}
		rc = open_transport(cli, SF_TRANSPORT_MMC_IOCTL, dev.blockdev,
				    dev.rca, &t, err, sizeof(err));
	}
	if (rc != SF_OK) {
		fprintf(stderr, "sdforge: %s\n", err);
		return rc;
	}
	if ((!info || info->risk >= SF_CMD_RISK_WRITE) && !cli->yes &&
	    !confirm("This command can change card state or data.")) {
		sf_transport_close(t);
		return SF_ECANCELED;
	}
	memset(&cmd, 0, sizeof(cmd));
	cmd.index = index;
	cmd.arg = arg;
	cmd.resp = info_resp_type(info, index, cli->spi);
	cmd.timeout_ms = cli->timeout_ms;
	if (data_len) {
		data = malloc(data_len);
		if (!data) {
			sf_transport_close(t);
			return SF_ENOMEM;
		}
		cmd.dir = SF_DATA_READ;
		cmd.block_size = data_len;
		cmd.block_count = 1;
		cmd.data = data;
	}
	rc = sf_transport_exec(t, &cmd, &resp);
	if (cli->format == SF_FORMAT_JSON) {
		struct sf_json *j = json_start(cli);

		sf_json_object_begin(j);
		sf_json_kv_string(j, "schema", "sdforge.rawcmd.v1");
		sf_json_kv_string(j, "device", argv[1]);
		sf_json_kv_uint(j, "cmd", index);
		sf_json_kv_uint(j, "arg", arg);
		sf_json_kv_string(j, "name", sf_cmd_name(index, false));
		sf_json_kv_string(j, "risk",
				  sf_cmd_risk_name(info ? info->risk
							: SF_CMD_RISK_VENDOR));
		if (rc == SF_OK) {
			sf_json_key(j, "status");
			r1_json(j, resp.r1);
		} else {
			sf_json_kv_string(j, "error", sf_strerror(rc));
		}
		if (rc == SF_OK && data_len)
			sf_json_kv_hex(j, "data", data, data_len);
		sf_json_object_end(j);
		rc = json_end(j);
	} else if (rc == SF_OK) {
		printf("CMD%u arg=0x%08X\n", index, arg);
		r1_text(resp.r1);
		if (data_len)
			sf_hex_dump(stdout, data, data_len, 0);
	} else {
		fprintf(stderr, "sdforge: command failed: %s\n",
			sf_strerror(rc));
	}
	free(data);
	sf_transport_close(t);
	return rc;
}

/* ------------------------------------------------------------------ */
/* Diagnostics                                                        */
/* ------------------------------------------------------------------ */

static enum sf_diag_id parse_diag_id(const char *s)
{
	if (!s || sf_equals_ci(s, "all"))
		return SF_DIAG_ALL;
	if (sf_equals_ci(s, "capacity"))
		return SF_DIAG_CAPACITY;
	if (sf_equals_ci(s, "registers") || sf_equals_ci(s, "regs"))
		return SF_DIAG_REGISTERS;
	if (sf_equals_ci(s, "stability") || sf_equals_ci(s, "read"))
		return SF_DIAG_STABILITY;
	if (sf_equals_ci(s, "latency"))
		return SF_DIAG_LATENCY;
	if (sf_equals_ci(s, "fingerprint") || sf_equals_ci(s, "fingerprints"))
		return SF_DIAG_FINGERPRINT;
	return (enum sf_diag_id)-1;
}

int sf_cmd_diag(struct sf_cli *cli, int argc, char **argv)
{
	struct sf_device dev;
	struct sf_transport *t = NULL;
	struct sf_sd_state state;
	struct sf_diag_options opts;
	struct sf_diag_report report;
	enum sf_diag_id id = SF_DIAG_ALL;
	const char *device;
	char err[SF_ERRLEN] = "";
	int rc;

	if (argc < 2) {
		fprintf(stderr, "usage: sdforge diag PATH [CHECK] [--lba N] "
				"[--samples N] [--delay MS] [--quick]\n");
		return SF_EINVAL;
	}
	device = argv[1];
	memset(&opts, 0, sizeof(opts));
	opts.samples = 8;
	opts.blocks = 1;
	for (int i = 2; i < argc; i++) {
		if (!strcmp(argv[i], "--lba") && i + 1 < argc) {
			if (sf_parse_u64(argv[++i], &opts.lba) != SF_OK) {
				fprintf(stderr, "sdforge: invalid LBA\n");
				return SF_EINVAL;
			}
		} else if (!strcmp(argv[i], "--samples") && i + 1 < argc) {
			uint64_t v;

			if (sf_parse_u64(argv[++i], &v) != SF_OK || v == 0 ||
			    v > 10000) {
				fprintf(stderr, "sdforge: invalid sample count\n");
				return SF_EINVAL;
			}
			opts.samples = (size_t)v;
		} else if (!strcmp(argv[i], "--delay") && i + 1 < argc) {
			uint64_t v;

			if (sf_parse_u64(argv[++i], &v) != SF_OK || v > 60000) {
				fprintf(stderr, "sdforge: invalid delay\n");
				return SF_EINVAL;
			}
			opts.delay_ms = (unsigned)v;
		} else if (!strcmp(argv[i], "--quick")) {
			opts.quick = true;
		} else if (argv[i][0] != '-') {
			id = parse_diag_id(argv[i]);
			if ((int)id < 0) {
				fprintf(stderr, "sdforge: unknown check '%s'\n",
					argv[i]);
				return SF_EINVAL;
			}
		} else {
			fprintf(stderr, "sdforge: unknown option '%s'\n",
				argv[i]);
			return SF_EINVAL;
		}
	}
	rc = load_device_or_die(device, &dev);
	if (rc != SF_OK)
		return rc;
	if (id == SF_DIAG_REGISTERS && !device_has_any_register(&dev)) {
		fprintf(stderr, "sdforge: %s has no native card registers\n",
			device);
		return SF_ENOTSUP;
	}
	sf_cli_load_db(cli);
	state_from_device(&dev, &state);
	if (cli->spi) {
		rc = open_transport(cli, SF_TRANSPORT_SPI_GPIO, "-", 0, &t, err,
				    sizeof(err));
		if (rc == SF_OK)
			rc = sf_cli_spi_initialize(cli, t, &state, err, sizeof(err));
	} else if (id == SF_DIAG_REGISTERS) {
		rc = open_transport(cli, SF_TRANSPORT_SYSFS,
				    dev.sysfs_path[0] ? dev.sysfs_path
						      : dev.blockdev,
				    0, &t, err, sizeof(err));
	} else if (dev.blockdev[0]) {
		rc = open_transport(cli,
				    cli->ioctl ? SF_TRANSPORT_MMC_IOCTL
					       : SF_TRANSPORT_BLOCK,
				    dev.blockdev, dev.rca, &t, err, sizeof(err));
	} else {
		fprintf(stderr, "sdforge: %s has no block device; diagnostics "
				"need native block access or --spi\n", device);
		return SF_ENOTSUP;
	}
	if (rc != SF_OK) {
		fprintf(stderr, "sdforge: %s\n", err);
		return rc;
	}
	sf_diag_report_init(&report, id, sf_diag_id_name(id));
	rc = sf_diag_run(t, &dev, &state, cli->db, id, &opts, &report, err,
			 sizeof(err));
	if (cli->format == SF_FORMAT_JSON) {
		struct sf_json *j = json_start(cli);

		if (!j) {
			sf_diag_report_free(&report);
			sf_transport_close(t);
			return SF_ENOMEM;
		}
		sf_json_object_begin(j);
		sf_json_kv_string(j, "schema", "sdforge.diag.v1");
		sf_json_kv_string(j, "device", device);
		sf_json_kv_string(j, "transport", sf_transport_name(t));
		sf_json_key(j, "report");
		sf_diag_report_json(&report, j);
		if (rc != SF_OK)
			sf_json_kv_string(j, "error", sf_strerror(rc));
		sf_json_object_end(j);
		rc = json_end(j);
	} else {
		if (rc != SF_OK)
			fprintf(stderr, "sdforge: %s\n",
				err[0] ? err : sf_strerror(rc));
		sf_diag_report_print(&report, stdout);
	}
	sf_diag_report_free(&report);
	sf_transport_close(t);
	return rc;
}

/* ------------------------------------------------------------------ */
/* Knowledge base                                                     */
/* ------------------------------------------------------------------ */

struct topic {
	const char *name;
	const char *title;
	const char *body;
};

static const struct topic topics[] = {
	{ "cid", "Card Identification (CID)",
	  "128-bit read-only register, CMD10/CMD2.\n"
	  "SD: MID[127:120], OID[119:104], PNM[103:64] (5 ASCII bytes),\n"
	  "    PRV[63:56], PSN[55:24], MDT year[19:12]+2000, month[11:8].\n"
	  "MMC: MID[127:120], OID[119:104], PNM[103:64] (6 ASCII bytes),\n"
	  "    PRV[63:56], PSN[47:16], month[15:12], year[11:8]+1997.\n"
	  "MMC manufacturing year also depends on EXT_CSD_REV: revisions\n"
	  ">=5 move the epoch, which is why an eMMC may report 2021 while\n"
	  "the raw nibble suggests 2005. SDForge reports the raw date and\n"
	  "whether it resolved the year.\n"
	  "The final byte contains CRC7[7:1] and the always-1 stop bit.\n"
	  "A matching CID is evidence, not proof of the NAND/controller." },
	{ "csd", "Card Specific Data (CSD)",
	  "128-bit register, CMD9.\n"
	  "CSD_STRUCTURE[127:126]: 0=v1.0 (SDSC), 1=v2.0 (SDHC/SDXC),\n"
	  "2=v3.0 (SDUC), 3=MMC/eMMC v3.0.\n"
	  "SD v1 capacity = (C_SIZE+1) * 2^(C_SIZE_MULT+2) * 2^READ_BL_LEN.\n"
	  "SD v2/v3 capacity = (C_SIZE+1) * 512 KiB.\n"
	  "MMC CSD uses the v1 formula but only describes a legacy <=2 GiB\n"
	  "view; real eMMC capacity comes from EXT_CSD SEC_COUNT.\n"
	  "Other fields: TAAC, NSAC, TRAN_SPEED, CCC, READ_BL_LEN,\n"
	  "WRITE_BL_LEN, R2W_FACTOR, erase size, write protection, CRC7.\n"
	  "sdforge identify prints the decoded capacity and marks whether\n"
	  "the CSD capacity is authoritative." },
	{ "scr", "SD Configuration Register (SCR)",
	  "64-bit register read with ACMD51 (CMD55 then CMD51).\n"
	  "SCR_STRUCTURE[63:60], SD_SPEC[59:56], DATA_STAT_AFTER_ERASE[55],\n"
	  "SD_SECURITY[54:52], SD_BUS_WIDTHS[51:48], SD_SPEC3[47],\n"
	  "SD_SPEC4[42], SD_SPECX[41:38], CMD_SUPPORT[35:32], CRC7[7:1].\n"
	  "Bus widths: bit0 = 1-bit, bit2 = 4-bit. Both are mandatory for\n"
	  "SD memory cards; a zero here is a red flag.\n"
	  "SD_SPEC tells you which version of the physical layer the card\n"
	  "implements, not its marketed speed class." },
	{ "ocr", "Operating Conditions Register (OCR)",
	  "32-bit register. Voltage window is bits 23:15; bit31 = power-up\n"
	  "busy, bit30 = card capacity status (CCS), bit29 = UHS-II,\n"
	  "bit24 = S18A (1.8 V signaling).\n"
	  "CCS=0 means byte addressing (SDSC); CCS=1 means block addressing\n"
	  "(SDHC/SDXC/SDUC). The native sysfs OCR may show only the\n"
	  "selected voltage, not the full card OCR: do not infer addressing\n"
	  "from it alone." },
	{ "ssr", "SD Status (SSR)",
	  "512-bit status read with ACMD13. Not an R1 response.\n"
	  "DAT_BUS_WIDTH[511:510], SD_CARD_TYPE[495:480],\n"
	  "SPEED_CLASS[447:440], AU_SIZE[431:428],\n"
	  "ERASE_SIZE[423:408], ERASE_TIMEOUT[407:402],\n"
	  "UHS_SPEED_GRADE[399:396], UHS_AU_SIZE[395:392],\n"
	  "VIDEO_SPEED_CLASS[391:384], APP_PERF_CLASS[339:336].\n"
	  "Speed class 0/2/4/6/10 corresponds to codes 0/1/2/3/4.\n"
	  "The SSR is a snapshot of proprietary card features." },
	{ "ext_csd", "EXT_CSD (eMMC)",
	  "512-byte register read with CMD8 in MMC mode (not CMD8 SEND_IF_COND).\n"
	  "Key offsets: REV[192], CSD_STRUCTURE[194], CARD_TYPE[196],\n"
	  "SEC_COUNT[212:215] (512-byte units), BUS_WIDTH[183],\n"
	  "HS_TIMING[185], PARTITION_CONFIG[179], BOOT_MULT[226],\n"
	  "RPMB_MULT[168], CACHE_SIZE[249:252], PRE_EOL_INFO[267],\n"
	  "DEVICE_LIFE_TIME_EST_TYP_A[268]/TYP_B[269], FW_VERSION[254:261].\n"
	  "SEC_COUNT is the authoritative capacity for eMMC. CSD capacity\n"
	  "is only a legacy <=2 GiB view.\n"
	  "Do not confuse CMD8 SEND_EXT_CSD (MMC) with CMD8 SEND_IF_COND\n"
	  "(SD): same opcode, different protocol." },
	{ "spi", "SPI mode",
	  "Enter SPI mode with CS low and CMD0 (0x40, arg 0, CRC 0x95)\n"
	  "after at least 74 clocks with CS high. CMD8 (0x1AA) checks\n"
	  "voltage and yields R7; ACMD41 polls until idle clears; CMD58\n"
	  "reads OCR and the CCS bit; CMD16 sets 512-byte blocks for SDSC.\n"
	  "Responses: R1, R2 (2 bytes), R3/R7 (5 bytes), data token 0xFE,\n"
	  "CRC16 over each data block. Every command byte has CRC7.\n"
	  "Software GPIO SPI is slow and has no hard real-time guarantee;\n"
	  "a stalled card is bounded by timeout, not by the bus.\n"
	  "SDForge never writes card data in SPI mode." },
	{ "capacity", "Capacity checks",
	  "Read-only capacity diagnostics compare: CSD capacity, block-device\n"
	  "size, and the highest readable LBA found by bounded bisection.\n"
	  "A card can report a large CSD while aliasing or failing above a\n"
	  "much smaller boundary. This is exactly the 256 MB CBM3080 sample\n"
	  "behaviour (8 MiB readable in rescue mode).\n"
	  "Bisection only reads; it does not write or reformat. On a failing\n"
	  "card, reads can still hang, so every command has a timeout.\n"
	  "Results are evidence, not proof of intent or of a specific\n"
	  "controller/firmware." },
	{ "safety", "Safety model",
	  "Everything is read-only by default. There is no write, erase,\n"
	  "lock, sanitize or vendor-command implementation.\n"
	  "Native MMC_IOC_CMD access requires a whole-device node and\n"
	  "CAP_SYS_RAWIO. Register reads use the command knowledge base to\n"
	  "refuse write/destructive commands.\n"
	  "GPIO rescue is opt-in (--spi). SDForge does not unbind drivers,\n"
	  "does not change pinmux implicitly, and does not mount or format.\n"
	  "Pinmux changes are board-specific, low-confidence experiments;\n"
	  "they require --apply --yes and are restored on exit.\n"
	  "Never unbind an MMC host that carries the root filesystem." },
	{ "trace", "JSONL trace",
	  "Use --trace FILE (or the rescue 'trace FILE' command) to append\n"
	  "one JSON object per event. session_start records tool/version/\n"
	  "transport; command records carry cmd, arg, R1, raw response,\n"
	  "CRC/timeout flags, elapsed_us and data as hex. session_end records\n"
	  "counts. Traces can contain card serials and data; review before\n"
	  "sharing." },
	{ "database", "Evidence database",
	  "TSV tables under database/: manufacturers, cards, controllers,\n"
	  "fingerprints, platforms, quirks, protocol. Each row has a key and\n"
	  "may carry source, confidence and notes columns.\n"
	  "Identification is reported as a match with confidence, never as\n"
	  "proof. An unlisted CID is not suspicious by itself.\n"
	  "SDFORGE_DB overrides the database directory." },
	{ "rescue", "GPIO rescue workflow",
	  "1. Prepare a RAM chroot or otherwise ensure the target card is not\n"
	  "   mounted, not swap, and not the root device.\n"
	  "2. Unbind the native MMC host only if it is not carrying root.\n"
	  "3. Configure/verify the board pinmux; keep the previous values.\n"
	  "4. Use sdforge --spi ... with explicit pins (or a known profile).\n"
	  "5. Insert the card, initialize, inspect, then power down before\n"
	  "   restoring pinmux and rebinding.\n"
	  "SDForge automates steps 4-5 and offers a dry-run pinmux plan, but\n"
	  "never performs privileged driver unbinding on its own." },
};

static void print_cmd_line(const struct sf_cmd_info *info)
{
	printf("%-7s %-26s %-13s %s\n",
	       info->app ? "ACMD" : "CMD", info->name,
	       sf_cmd_risk_name(info->risk), info->summary);
	(void)info;
}

static void print_cmd_detail(const struct sf_cmd_info *info)
{
	printf("%s%u  %s\n", info->app ? "ACMD" : "CMD", info->index,
	       info->summary);
	printf("  name:        %s\n", info->name);
	printf("  argument:    %s\n", info->argument);
	printf("  response:    %s\n", info->response);
	printf("  data:        %s\n", info->data);
	printf("  versions:    %s\n", info->versions);
	printf("  state:       %s\n", info->state_note);
	printf("  SPI:         %s\n", info->spi_note);
	printf("  side effect: %s\n", info->side_effects);
	printf("  risk:        %s\n", sf_cmd_risk_name(info->risk));
}

static const struct topic *find_topic(const char *name)
{
	for (size_t i = 0; i < SF_ARRAY_SIZE(topics); i++)
		if (sf_equals_ci(topics[i].name, name))
			return &topics[i];
	return NULL;
}

static int emit_topic(struct sf_cli *cli, const struct topic *t)
{
	if (cli->format == SF_FORMAT_JSON) {
		struct sf_json *j = json_start(cli);

		if (!j)
			return SF_ENOMEM;
		sf_json_object_begin(j);
		sf_json_kv_string(j, "schema", "sdforge.explain.v1");
		sf_json_kv_string(j, "topic", t->name);
		sf_json_kv_string(j, "title", t->title);
		sf_json_kv_string(j, "text", t->body);
		sf_json_object_end(j);
		return json_end(j);
	}
	printf("\n%s\n%s\n%s\n", t->title, "----------------------------------------",
	       t->body);
	return SF_OK;
}

static void help_commands(void)
{
	size_t count;
	const struct sf_cmd_info *table = sf_cmd_table(&count);

	printf("\nCommands (offline knowledge base, %zu entries)\n", count);
	printf("%-7s %-26s %-13s %s\n", "ID", "NAME", "RISK", "SUMMARY");
	for (size_t i = 0; i < count; i++)
		print_cmd_line(&table[i]);
	printf("\nTopics: ");
	for (size_t i = 0; i < SF_ARRAY_SIZE(topics); i++)
		printf("%s%s", i ? ", " : "", topics[i].name);
	printf("\n\nUse 'help QUERY', 'search QUERY' or 'explain TOPIC'.\n");
}

static bool g_help_search_mode;

int sf_cmd_help(struct sf_cli *cli, int argc, char **argv)
{
	const char *query = argc >= 2 ? argv[1] : NULL;

	if (!query) {
		if (cli->format == SF_FORMAT_JSON) {
			struct sf_json *j = json_start(cli);
			size_t count;
			const struct sf_cmd_info *table = sf_cmd_table(&count);

			if (!j)
				return SF_ENOMEM;
			sf_json_object_begin(j);
			sf_json_kv_string(j, "schema", "sdforge.help.v1");
			sf_json_key(j, "commands");
			sf_json_array_begin(j);
			for (size_t i = 0; i < count; i++) {
				sf_json_object_begin(j);
				sf_json_kv_uint(j, "index", table[i].index);
				sf_json_kv_bool(j, "app", table[i].app);
				sf_json_kv_string(j, "name", table[i].name);
				sf_json_kv_string(j, "summary",
						  table[i].summary);
				sf_json_kv_string(j, "risk",
						  sf_cmd_risk_name(
							  table[i].risk));
				sf_json_object_end(j);
			}
			sf_json_array_end(j);
			sf_json_object_end(j);
			return json_end(j);
		}
		help_commands();
		return SF_OK;
	}
	if (!g_help_search_mode) {
		const struct sf_cmd_info *info = NULL;
		const struct topic *topic = find_topic(query);
		unsigned index;
		char kind[8];

		if (sscanf(query, "%7[A-Za-z]%u", kind, &index) == 2 &&
		    index <= 63 &&
		    (sf_equals_ci(kind, "cmd") || sf_equals_ci(kind, "acmd"))) {
			info = sf_cmd_lookup((uint8_t)index,
					     sf_equals_ci(kind, "acmd"));
		} else {
			info = sf_cmd_lookup_name(query);
		}
		if (topic && !info)
			return emit_topic(cli, topic);
		if (info) {
			if (cli->format == SF_FORMAT_JSON) {
				struct sf_json *j = json_start(cli);

				if (!j)
					return SF_ENOMEM;
				sf_json_object_begin(j);
				sf_json_kv_string(j, "schema",
						  "sdforge.command.v1");
				sf_json_kv_uint(j, "index", info->index);
				sf_json_kv_bool(j, "app", info->app);
				sf_json_kv_string(j, "name", info->name);
				sf_json_kv_string(j, "summary", info->summary);
				sf_json_kv_string(j, "argument",
						  info->argument);
				sf_json_kv_string(j, "response",
						  info->response);
				sf_json_kv_string(j, "data", info->data);
				sf_json_kv_string(j, "versions",
						  info->versions);
				sf_json_kv_string(j, "spi_note",
						  info->spi_note);
				sf_json_kv_string(j, "state", info->state_note);
				sf_json_kv_string(j, "side_effects",
						  info->side_effects);
				sf_json_kv_string(j, "risk",
						  sf_cmd_risk_name(info->risk));
				sf_json_object_end(j);
				return json_end(j);
			}
			print_cmd_detail(info);
			return SF_OK;
		}
	}
	if (cli->format == SF_FORMAT_JSON) {
		struct sf_json *j = json_start(cli);
		size_t count;
		const struct sf_cmd_info *table = sf_cmd_table(&count);
		const struct sf_table *proto;

		if (!j)
			return SF_ENOMEM;
		sf_cli_load_db(cli);
		proto = db_table(cli, "protocol");
		sf_json_object_begin(j);
		sf_json_kv_string(j, "schema", "sdforge.search.v1");
		sf_json_kv_string(j, "query", query);
		sf_json_key(j, "commands");
		sf_json_array_begin(j);
		for (size_t i = 0; i < count; i++) {
			if (!(sf_contains_ci(table[i].name, query) ||
			      sf_contains_ci(table[i].summary, query) ||
			      sf_contains_ci(table[i].argument, query) ||
			      sf_contains_ci(table[i].side_effects, query)))
				continue;
			sf_json_object_begin(j);
			sf_json_kv_uint(j, "index", table[i].index);
			sf_json_kv_bool(j, "app", table[i].app);
			sf_json_kv_string(j, "name", table[i].name);
			sf_json_kv_string(j, "summary", table[i].summary);
			sf_json_kv_string(j, "risk",
					  sf_cmd_risk_name(table[i].risk));
			sf_json_object_end(j);
		}
		sf_json_array_end(j);
		sf_json_key(j, "notes");
		sf_json_array_begin(j);
		if (proto) {
			for (size_t i = 0; i < proto->row_count; i++) {
				const struct sf_row *row = &proto->rows[i];
				const char *summary =
					sf_row_get(row, proto, "summary");
				const char *details =
					sf_row_get(row, proto, "details");

				if (!(sf_contains_ci(row->key, query) ||
				      (summary && sf_contains_ci(summary, query)) ||
				      (details && sf_contains_ci(details, query))))
					continue;
				sf_json_object_begin(j);
				sf_json_kv_string(j, "key", row->key);
				sf_json_kv_string(j, "summary", summary);
				sf_json_kv_string(j, "details", details);
				sf_json_object_end(j);
			}
		}
		sf_json_array_end(j);
		sf_json_key(j, "topics");
		sf_json_array_begin(j);
		for (size_t i = 0; i < SF_ARRAY_SIZE(topics); i++)
			if (sf_contains_ci(topics[i].name, query) ||
			    sf_contains_ci(topics[i].title, query) ||
			    sf_contains_ci(topics[i].body, query)) {
				sf_json_object_begin(j);
				sf_json_kv_string(j, "name", topics[i].name);
				sf_json_kv_string(j, "title", topics[i].title);
				sf_json_object_end(j);
			}
		sf_json_array_end(j);
		sf_json_object_end(j);
		return json_end(j);
	}
	{
		int found = 0;
		size_t count;
		const struct sf_cmd_info *table = sf_cmd_table(&count);
		const struct sf_table *proto;

		sf_cli_load_db(cli);
		proto = db_table(cli, "protocol");
		for (size_t i = 0; i < count; i++) {
			if (sf_contains_ci(table[i].name, query) ||
			    sf_contains_ci(table[i].summary, query) ||
			    sf_contains_ci(table[i].argument, query) ||
			    sf_contains_ci(table[i].side_effects, query)) {
				print_cmd_line(&table[i]);
				found++;
			}
		}
		if (proto) {
			for (size_t i = 0; i < proto->row_count; i++) {
				const struct sf_row *row = &proto->rows[i];
				const char *summary =
					sf_row_get(row, proto, "summary");
				const char *details =
					sf_row_get(row, proto, "details");

				if (sf_contains_ci(row->key, query) ||
				    (summary && sf_contains_ci(summary, query)) ||
				    (details && sf_contains_ci(details, query))) {
					printf("%-7s %s\n",
					       row->key,
					       summary ? summary : "");
					found++;
				}
			}
		}
		for (size_t i = 0; i < SF_ARRAY_SIZE(topics); i++)
			if (sf_contains_ci(topics[i].name, query) ||
			    sf_contains_ci(topics[i].title, query) ||
			    sf_contains_ci(topics[i].body, query)) {
				printf("topic: %-12s %s\n", topics[i].name,
				       topics[i].title);
				found++;
			}
		if (!found) {
			printf("No knowledge-base match for '%s'.\n", query);
			return SF_ENOENT;
		}
	}
	return SF_OK;
}

int sf_cmd_search(struct sf_cli *cli, int argc, char **argv)
{
	int rc;

	if (argc < 2) {
		fprintf(stderr, "usage: sdforge search QUERY\n");
		return SF_EINVAL;
	}
	g_help_search_mode = true;
	rc = sf_cmd_help(cli, argc, argv);
	g_help_search_mode = false;
	return rc;
}

int sf_cmd_explain(struct sf_cli *cli, int argc, char **argv)
{
	const struct topic *t;

	if (argc < 2) {
		fprintf(stderr, "usage: sdforge explain TOPIC\nTopics: ");
		for (size_t i = 0; i < SF_ARRAY_SIZE(topics); i++)
			fprintf(stderr, "%s%s", i ? ", " : "",
				topics[i].name);
		fprintf(stderr, "\n");
		return SF_EINVAL;
	}
	t = find_topic(argv[1]);
	if (!t) {
		fprintf(stderr, "sdforge: unknown topic '%s'\n", argv[1]);
		return SF_ENOENT;
	}
	return emit_topic(cli, t);
}

/* ------------------------------------------------------------------ */
/* Database                                                           */
/* ------------------------------------------------------------------ */

static int db_table_json(struct sf_json *j, const struct sf_table *t)
{
	sf_json_object_begin(j);
	sf_json_kv_string(j, "name", t->name);
	sf_json_kv_uint(j, "rows", t->row_count);
	sf_json_key(j, "columns");
	sf_json_array_begin(j);
	for (size_t i = 0; i < t->column_count; i++)
		sf_json_string(j, t->columns[i]);
	sf_json_array_end(j);
	sf_json_object_end(j);
	return 0;
}

int sf_cmd_db(struct sf_cli *cli, int argc, char **argv)
{
	const char *sub = argc >= 2 ? argv[1] : "list";
	int rc;

	if (sf_equals_ci(sub, "path")) {
		char dir[PATH_MAX];

		if (cli->db_dir)
			sf_strlcpy(dir, cli->db_dir, sizeof(dir));
		else if (sf_db_default_dir(dir, sizeof(dir)) != SF_OK)
			return SF_ENOENT;
		if (cli->format == SF_FORMAT_JSON) {
			struct sf_json *j = json_start(cli);

			sf_json_object_begin(j);
			sf_json_kv_string(j, "schema", "sdforge.db.path.v1");
			sf_json_kv_string(j, "path", dir);
			sf_json_object_end(j);
			return json_end(j);
		}
		printf("%s\n", dir);
		return SF_OK;
	}
	rc = sf_cli_load_db(cli);
	if (rc != SF_OK) {
		fprintf(stderr, "sdforge: database unavailable\n");
		return rc;
	}
	if (sf_equals_ci(sub, "verify")) {
		unsigned errors = 0, warnings = 0;

		rc = sf_db_verify(cli->db,
				  cli->format == SF_FORMAT_JSON ? NULL : stdout,
				  &errors, &warnings);
		if (cli->format == SF_FORMAT_JSON) {
			struct sf_json *j = json_start(cli);

			sf_json_object_begin(j);
			sf_json_kv_string(j, "schema", "sdforge.db.verify.v1");
			sf_json_kv_string(j, "path", cli->db->path);
			sf_json_kv_uint(j, "errors", errors);
			sf_json_kv_uint(j, "warnings", warnings);
			sf_json_object_end(j);
			return json_end(j);
		}
		return errors ? SF_EINVAL : SF_OK;
	}
	if (sf_equals_ci(sub, "list")) {
		if (argc >= 3) {
			const struct sf_table *t = sf_db_table(cli->db, argv[2]);

			if (!t) {
				fprintf(stderr, "sdforge: unknown table '%s'\n",
					argv[2]);
				return SF_ENOENT;
			}
			if (cli->format == SF_FORMAT_JSON) {
				struct sf_json *j = json_start(cli);

				sf_json_object_begin(j);
				sf_json_kv_string(j, "schema",
						  "sdforge.db.table.v1");
				sf_json_kv_string(j, "path", cli->db->path);
				sf_json_key(j, "table");
				db_table_json(j, t);
				sf_json_key(j, "rows");
				sf_json_array_begin(j);
				for (size_t r = 0; r < t->row_count; r++) {
					sf_json_object_begin(j);
					sf_json_kv_string(j, "key",
							  t->rows[r].key);
					for (size_t c = 1;
					     c < t->column_count; c++) {
						const char *v = sf_row_get(
							&t->rows[r], t,
							t->columns[c]);
						if (v)
							sf_json_kv_string(
								j,
								t->columns[c],
								v);
					}
					sf_json_object_end(j);
				}
				sf_json_array_end(j);
				sf_json_object_end(j);
				return json_end(j);
			}
			printf("table %s (%zu rows)\n", t->name, t->row_count);
			for (size_t r = 0; r < t->row_count; r++)
				printf("  %-24s\n", t->rows[r].key);
			return SF_OK;
		}
		if (cli->format == SF_FORMAT_JSON) {
			struct sf_json *j = json_start(cli);

			sf_json_object_begin(j);
			sf_json_kv_string(j, "schema", "sdforge.db.v1");
			sf_json_kv_string(j, "path", cli->db->path);
			sf_json_key(j, "tables");
			sf_json_array_begin(j);
			for (size_t i = 0; i < cli->db->table_count; i++)
				db_table_json(j, &cli->db->tables[i]);
			sf_json_array_end(j);
			sf_json_object_end(j);
			return json_end(j);
		}
		printf("database: %s\n", cli->db->path);
		for (size_t i = 0; i < cli->db->table_count; i++)
			printf("  %-16s %zu rows\n", cli->db->tables[i].name,
			       cli->db->tables[i].row_count);
		return SF_OK;
	}
	if (sf_equals_ci(sub, "show")) {
		const struct sf_table *t;
		const struct sf_row *row;

		if (argc < 4) {
			fprintf(stderr, "usage: sdforge db show TABLE KEY\n");
			return SF_EINVAL;
		}
		t = sf_db_table(cli->db, argv[2]);
		if (!t) {
			fprintf(stderr, "sdforge: unknown table '%s'\n", argv[2]);
			return SF_ENOENT;
		}
		row = sf_db_lookup(cli->db, argv[2], argv[3]);
		if (!row) {
			fprintf(stderr, "sdforge: key '%s' not found\n", argv[3]);
			return SF_ENOENT;
		}
		if (cli->format == SF_FORMAT_JSON) {
			struct sf_json *j = json_start(cli);

			sf_json_object_begin(j);
			sf_json_kv_string(j, "schema", "sdforge.db.row.v1");
			sf_json_kv_string(j, "table", t->name);
			sf_json_kv_string(j, "key", row->key);
			for (size_t c = 1; c < t->column_count; c++) {
				const char *v =
					sf_row_get(row, t, t->columns[c]);
				if (v)
					sf_json_kv_string(j, t->columns[c], v);
			}
			sf_json_object_end(j);
			return json_end(j);
		}
		printf("%s / %s\n", t->name, row->key);
		for (size_t c = 1; c < t->column_count; c++) {
			const char *v = sf_row_get(row, t, t->columns[c]);

			printf("  %-16s %s\n", t->columns[c],
			       v ? v : "");
		}
		return SF_OK;
	}
	fprintf(stderr, "sdforge: unknown db subcommand '%s'\n", sub);
	return SF_EINVAL;
}

/* ------------------------------------------------------------------ */
/* Platform                                                           */
/* ------------------------------------------------------------------ */

int sf_cmd_platform(struct sf_cli *cli, int argc, char **argv)
{
	const char *sub = argc >= 2 ? argv[1] : "info";
	bool apply = false, restore = false;
	const struct sf_platform_profile *p;
	const char *profile_id = NULL;

	if (sf_equals_ci(sub, "info") || sf_equals_ci(sub, "show")) {
		size_t count;
		const struct sf_platform_profile *table = sf_platform_table(&count);
		const struct sf_platform_profile *detected = sf_platform_detect();

		if (cli->format == SF_FORMAT_JSON) {
			struct sf_json *j = json_start(cli);

			sf_json_object_begin(j);
			sf_json_kv_string(j, "schema", "sdforge.platform.v1");
			if (detected)
				sf_json_kv_string(j, "detected", detected->id);
			else
				sf_json_kv_null(j, "detected");
			sf_json_key(j, "profiles");
			sf_json_array_begin(j);
			for (size_t i = 0; i < count; i++) {
				sf_json_object_begin(j);
				sf_json_kv_string(j, "id", table[i].id);
				sf_json_kv_string(j, "name", table[i].name);
				sf_json_kv_string(j, "soc", table[i].soc);
				sf_json_kv_string(j, "confidence",
						  sf_confidence_name(
							  table[i].confidence));
				sf_json_kv_string(j, "source", table[i].source);
				sf_json_kv_string(j, "notes", table[i].notes);
				sf_json_kv_bool(j, "pinmux_known",
						table[i].pinmux_known);
				sf_json_kv_bool(j, "gpio_mmio_known",
						table[i].gpio_mmio_known);
				sf_json_kv_int(j, "pin_clk", table[i].pin_clk);
				sf_json_kv_int(j, "pin_mosi",
					       table[i].pin_mosi);
				sf_json_kv_int(j, "pin_miso",
					       table[i].pin_miso);
				sf_json_kv_int(j, "pin_cs", table[i].pin_cs);
				sf_json_object_end(j);
			}
			sf_json_array_end(j);
			sf_json_object_end(j);
			return json_end(j);
		}
		printf("Detected platform: %s\n",
		       detected ? detected->name : "unknown");
		for (size_t i = 0; i < count; i++) {
			printf("\n%s (%s, %s)\n", table[i].name, table[i].id,
			       table[i].soc);
			printf("  confidence: %s\n",
			       sf_confidence_name(table[i].confidence));
			printf("  pins: clk=%d mosi=%d miso=%d cs=%d\n",
			       table[i].pin_clk, table[i].pin_mosi,
			       table[i].pin_miso, table[i].pin_cs);
			printf("  pinmux: %s\n",
			       table[i].pinmux_known ? "known (empirical)"
						     : "unknown");
			printf("  gpio MMIO base: %s\n",
			       table[i].gpio_mmio_known ? "known" : "unknown");
			printf("  source: %s\n", table[i].source);
			printf("  notes: %s\n", table[i].notes);
		}
		return SF_OK;
	}
	if (!sf_equals_ci(sub, "pinmux")) {
		fprintf(stderr, "sdforge: unknown platform subcommand '%s'\n",
			sub);
		return SF_EINVAL;
	}
	for (int i = 2; i < argc; i++) {
		if (!strcmp(argv[i], "--apply"))
			apply = true;
		else if (!strcmp(argv[i], "--restore"))
			restore = true;
		else if (argv[i][0] != '-')
			profile_id = argv[i];
		else {
			fprintf(stderr, "sdforge: unknown option '%s'\n",
				argv[i]);
			return SF_EINVAL;
		}
	}
	p = profile_id ? sf_platform_find(profile_id) : sf_platform_detect();
	if (!p) {
		fprintf(stderr, "sdforge: no platform profile detected; pass "
				"an id (see 'sdforge platform info')\n");
		return SF_ENOENT;
	}
	{
		bool write = (apply || restore) && !cli->dry_run;

		if (write && !cli->yes) {
			fprintf(stderr,
				"sdforge: pinmux writes change hardware state; "
				"re-run with --yes to confirm\n");
			return SF_EPERM;
		}
		if (!write) {
			printf("Dry run for %s (no writes). Use --apply --yes "
			       "to write, --restore --yes to restore the saved "
			       "values.\n", p->id);
			for (size_t i = 0; i < 2; i++)
				printf("  [%zu] 0x%08lx <- 0x%08x (restore "
				       "0x%08x)\n",
				       i, p->pinmux_addr[i],
				       restore ? p->pinmux_restore[i]
					       : p->pinmux_set[i],
				       p->pinmux_restore[i]);
			return SF_OK;
		}
	}
	{
		char err[SF_ERRLEN] = "";
		int rc = sf_platform_pinmux_apply(p, restore, apply, false, err,
						  sizeof(err));

		if (rc != SF_OK) {
			fprintf(stderr, "sdforge: %s\n", err[0] ? err
							      : sf_strerror(rc));
			return rc;
		}
		if (apply)
			printf("pinmux applied and read back for %s\n", p->id);
		else
			printf("pinmux restore issued for %s\n", p->id);
	}
	return SF_OK;
}

/* ------------------------------------------------------------------ */
/* Selftest                                                           */
/* ------------------------------------------------------------------ */

static int selftest_failures;
static int selftest_checks;
static bool selftest_json;

static void check(bool ok, const char *what)
{
	selftest_checks++;
	if (!ok) {
		fprintf(stderr, "FAIL: %s\n", what);
		selftest_failures++;
	} else if (!selftest_json) {
		printf("ok: %s\n", what);
	}
}

int sf_cmd_selftest(struct sf_cli *cli, int argc, char **argv)
{
	static const char *emmc_cid = "90014a68413861503e011050fa8f2800";
	static const char *emmc_csd = "d05e00328f5903ffffffffef8e400000";
	static const char *philips_csd = "400e00325b590001d1eb7f800a4000a1";
	uint8_t buf[64];
	size_t len = 0;
	struct sf_cid cid;
	struct sf_csd csd;
	struct sf_scr scr;
	uint8_t crc_input[5] = { 0x40, 0, 0, 0, 0 };

	SF_UNUSED(argc);
	SF_UNUSED(argv);
	selftest_json = cli->format == SF_FORMAT_JSON;
	if (!selftest_json)
		printf("SDForge %s selftest\n", SF_VERSION);
	check(sf_crc7(crc_input, 5) == 0x4a, "CRC7 CMD0 raw = 0x4a");
	check(((sf_crc7(crc_input, 5) << 1) | 1) == 0x95,
	      "CRC7 CMD0 frame byte = 0x95");
	{
		uint8_t cmd8[5] = { 0x48, 0, 0, 1, 0xaa };

		check(((sf_crc7(cmd8, 5) << 1) | 1) == 0x87,
		      "CRC7 CMD8 frame byte = 0x87");
	}
	check(sf_crc16((const uint8_t *)"123456789", 9) == 0x31c3,
	      "CRC16 XMODEM vector");
	check(sf_crc32("123456789", 9) == 0xcbf43926, "CRC32 vector");

	check(sf_parse_hex(emmc_cid, buf, sizeof(buf), &len) == SF_OK &&
		      len == 16,
	      "parse eMMC CID fixture");
	check(sf_decode_cid(SF_CARD_MMC, buf, 8, &cid, NULL, 0) == SF_OK,
	      "decode eMMC CID");
	check(cid.mid == 0x90 && cid.oid == 0x014a &&
		      strcmp(cid.pnm, "hA8aP>") == 0 &&
		      cid.psn == 0x1050fa8f && cid.mdt_year == 2021 &&
		      cid.mdt_month == 2,
	      "eMMC CID fields resolve to 02/2021");
	check(sf_parse_hex(emmc_csd, buf, sizeof(buf), &len) == SF_OK &&
		      len == 16,
	      "parse eMMC CSD fixture");
	check(sf_decode_csd(SF_CARD_MMC, buf, &csd, NULL, 0) == SF_OK &&
		      csd.structure == 3 && !csd.capacity_authoritative &&
		      csd.capacity_bytes == 1073741824ull,
	      "eMMC CSD v3 is a non-authoritative legacy view");
	check(sf_parse_hex(philips_csd, buf, sizeof(buf), &len) == SF_OK &&
		      len == 16,
	      "parse Philips CSD fixture");
	check(sf_decode_csd(SF_CARD_SD, buf, &csd, NULL, 0) == SF_OK &&
		      csd.structure == 1 &&
		      csd.capacity_bytes == 62534975488ull && csd.crc_ok,
	      "Philips CSD decodes to 62534975488 bytes");
	check(sf_parse_hex("0285848300000000", buf, sizeof(buf), &len) ==
			      SF_OK &&
		      len == 8,
	      "parse Philips SCR fixture");
	check(sf_decode_scr(buf, &scr, NULL, 0) == SF_OK && scr.spec == 2 &&
		      scr.spec3 && scr.spec4 && scr.bus_widths == 5,
	      "Philips SCR fields");
	check(sf_parse_size("64G", (uint64_t[]){ 0 }) == SF_OK,
	      "size suffix parser");
	if (selftest_json) {
		struct sf_json *j = json_start(cli);

		if (!j)
			return SF_ENOMEM;
		sf_json_object_begin(j);
		sf_json_kv_string(j, "schema", "sdforge.selftest.v1");
		sf_json_kv_uint(j, "checks", (uint64_t)selftest_checks);
		sf_json_kv_uint(j, "failures", (uint64_t)selftest_failures);
		sf_json_kv_bool(j, "passed", selftest_failures == 0);
		sf_json_object_end(j);
		json_end(j);
	} else if (selftest_failures) {
		fprintf(stderr, "%d selftest failure(s)\n", selftest_failures);
	} else {
		printf("selftest passed\n");
	}
	return selftest_failures ? SF_EIO : SF_OK;
}
