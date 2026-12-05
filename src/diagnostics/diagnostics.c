/*
 * Read-only diagnostics. Every operation in this file is a read: no write,
 * erase, lock or vendor command is issued.
 *
 * SPDX-License-Identifier: GPL-2.0-only
 */
#include "sdforge/diagnostics.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "sdforge/crc.h"
#include "sdforge/json.h"
#include "sdforge/log.h"
#include "sdforge/result.h"
#include "sdforge/util.h"

#define DEFAULT_STABILITY_SAMPLES 8
#define DEFAULT_LATENCY_SAMPLES 32
#define MAX_BINARY_PROBES 18

const char *sf_diag_id_name(enum sf_diag_id id)
{
	switch (id) {
	case SF_DIAG_CAPACITY:
		return "capacity";
	case SF_DIAG_REGISTERS:
		return "registers";
	case SF_DIAG_STABILITY:
		return "stability";
	case SF_DIAG_LATENCY:
		return "latency";
	case SF_DIAG_FINGERPRINT:
		return "fingerprint";
	case SF_DIAG_ALL:
		return "all";
	default:
		return "unknown";
	}
}

const char *sf_diag_severity_name(enum sf_diag_severity sev)
{
	switch (sev) {
	case SF_SEV_CRITICAL:
		return "critical";
	case SF_SEV_WARNING:
		return "warning";
	case SF_SEV_NOTICE:
		return "notice";
	default:
		return "info";
	}
}

void sf_diag_report_init(struct sf_diag_report *r, enum sf_diag_id id,
			 const char *title)
{
	memset(r, 0, sizeof(*r));
	r->id = id;
	r->started_us = sf_now_us();
	sf_strlcpy(r->title, title ? title : sf_diag_id_name(id),
		   sizeof(r->title));
}

void sf_diag_report_free(struct sf_diag_report *r)
{
	if (!r)
		return;
	free(r->findings);
	free(r->metrics);
	r->findings = NULL;
	r->metrics = NULL;
	r->finding_count = 0;
	r->metric_count = 0;
}

void sf_diag_add_finding(struct sf_diag_report *r, const char *id,
			 enum sf_diag_severity sev, const char *summary,
			 const char *detail)
{
	struct sf_diag_finding *tmp;

	tmp = realloc(r->findings, (r->finding_count + 1) * sizeof(*tmp));
	if (!tmp)
		return;
	r->findings = tmp;
	memset(&r->findings[r->finding_count], 0,
	       sizeof(r->findings[r->finding_count]));
	sf_strlcpy(r->findings[r->finding_count].id, id ? id : "finding",
		   sizeof(r->findings[r->finding_count].id));
	r->findings[r->finding_count].severity = sev;
	sf_strlcpy(r->findings[r->finding_count].summary, summary ? summary : "",
		   sizeof(r->findings[r->finding_count].summary));
	sf_strlcpy(r->findings[r->finding_count].detail, detail ? detail : "",
		   sizeof(r->findings[r->finding_count].detail));
	r->finding_count++;
}

void sf_diag_add_metric(struct sf_diag_report *r, const char *key,
			const char *label, const char *value)
{
	struct sf_diag_metric *tmp;

	tmp = realloc(r->metrics, (r->metric_count + 1) * sizeof(*tmp));
	if (!tmp)
		return;
	r->metrics = tmp;
	memset(&r->metrics[r->metric_count], 0,
	       sizeof(r->metrics[r->metric_count]));
	sf_strlcpy(r->metrics[r->metric_count].key, key ? key : "metric",
		   sizeof(r->metrics[r->metric_count].key));
	sf_strlcpy(r->metrics[r->metric_count].label, label ? label : "",
		   sizeof(r->metrics[r->metric_count].label));
	sf_strlcpy(r->metrics[r->metric_count].value, value ? value : "",
		   sizeof(r->metrics[r->metric_count].value));
	r->metric_count++;
}

void sf_diag_report_print(const struct sf_diag_report *r, FILE *out)
{
	size_t i;

	if (!r || !out)
		return;
	fprintf(out, "\n%s\n", r->title);
	fprintf(out, "%s\n", "----------------------------------------");
	for (i = 0; i < r->metric_count; i++)
		fprintf(out, "  %-28s %s\n", r->metrics[i].label,
			r->metrics[i].value);
	if (r->finding_count) {
		fputc('\n', out);
		for (i = 0; i < r->finding_count; i++) {
			const char *marker =
				r->findings[i].severity == SF_SEV_CRITICAL
					? "!!"
				: r->findings[i].severity == SF_SEV_WARNING
					? "! "
				: r->findings[i].severity == SF_SEV_NOTICE
					? "* "
					: "i ";
			fprintf(out, "  %s %s\n", marker,
				r->findings[i].summary);
			if (r->findings[i].detail[0])
				fprintf(out, "     %s\n",
					r->findings[i].detail);
		}
	} else {
		fputs("\n  no findings\n", out);
	}
	if (r->incomplete)
		fputs("  (incomplete: some probes failed)\n", out);
}

void sf_diag_report_json(const struct sf_diag_report *r, struct sf_json *json)
{
	size_t i;

	sf_json_object_begin(json);
	sf_json_kv_string(json, "id", sf_diag_id_name(r->id));
	sf_json_kv_string(json, "title", r->title);
	sf_json_kv_uint(json, "elapsed_us", r->elapsed_us);
	sf_json_kv_bool(json, "incomplete", r->incomplete);
	sf_json_key(json, "metrics");
	sf_json_array_begin(json);
	for (i = 0; i < r->metric_count; i++) {
		sf_json_object_begin(json);
		sf_json_kv_string(json, "key", r->metrics[i].key);
		sf_json_kv_string(json, "label", r->metrics[i].label);
		sf_json_kv_string(json, "value", r->metrics[i].value);
		sf_json_object_end(json);
	}
	sf_json_array_end(json);
	sf_json_key(json, "findings");
	sf_json_array_begin(json);
	for (i = 0; i < r->finding_count; i++) {
		sf_json_object_begin(json);
		sf_json_kv_string(json, "id", r->findings[i].id);
		sf_json_kv_string(json, "severity",
				  sf_diag_severity_name(r->findings[i].severity));
		sf_json_kv_string(json, "summary", r->findings[i].summary);
		sf_json_kv_string(json, "detail", r->findings[i].detail);
		sf_json_object_end(json);
	}
	sf_json_array_end(json);
	sf_json_object_end(json);
}

static int read_block(struct sf_transport *t, const struct sf_sd_state *state,
		      uint64_t lba, void *buf, char *err, size_t errlen)
{
	return sf_card_read_blocks(t, state, lba, buf, 1, err, errlen);
}

static bool buffer_is_constant(const uint8_t *buf, size_t len, uint8_t value)
{
	for (size_t i = 0; i < len; i++)
		if (buf[i] != value)
			return false;
	return true;
}

/* ------------------------------------------------------------------ */
/* Capacity                                                           */
/* ------------------------------------------------------------------ */

static int diag_capacity(struct sf_transport *t, const struct sf_device *dev,
			 const struct sf_sd_state *state,
			 const struct sf_diag_options *opts,
			 struct sf_diag_report *r, char *err, size_t errlen)
{
	uint8_t *buf = malloc(512);
	uint64_t max_lba = 0;
	uint64_t readable = 0;
	uint64_t csd_bytes = state->capacity_bytes;
	uint64_t block_bytes = dev ? dev->size_bytes : 0;
	char human[32];

	if (!buf)
		return SF_ENOMEM;
	if (state->block_count)
		max_lba = state->block_count - 1;
	else if (block_bytes)
		max_lba = block_bytes / 512u - 1;
	else if (csd_bytes)
		max_lba = csd_bytes / 512u - 1;

	sf_size_human(csd_bytes, human, sizeof(human));
	sf_diag_add_metric(r, "csd_capacity", "CSD capacity",
			   csd_bytes ? human : "unknown");
	if (block_bytes) {
		sf_diag_add_metric(r, "blockdev_size", "Block device size",
				   sf_size_human(block_bytes, human,
						 sizeof(human)));
	}
	if (csd_bytes && block_bytes && csd_bytes > 0) {
		uint64_t diff = csd_bytes > block_bytes ? csd_bytes - block_bytes
							: block_bytes - csd_bytes;
		if (diff > block_bytes / 100) {
			sf_diag_add_finding(
				r, "capacity-mismatch", SF_SEV_WARNING,
				"CSD and block-device capacities differ",
				"The CSD describes a different capacity than the "
				"block layer. This can be a controller quirk, a "
				"partitioned device, or a capacity defect.");
		}
	}
	if (max_lba > 0) {
		char sub[SF_ERRLEN];
		uint64_t low = 0, high = max_lba;
		unsigned probes = 0;
		bool last_ok;

		last_ok = read_block(t, state, max_lba, buf, sub, sizeof(sub)) ==
			  SF_OK;
		probes++;
		if (last_ok) {
			readable = high;
			sf_diag_add_finding(
				r, "last-block-readable", SF_SEV_INFO,
				"The last advertised block is readable",
				"The CSD/block size agrees with a successful read "
				"at the upper boundary.");
		} else if (opts->quick) {
			r->incomplete = true;
			sf_diag_add_finding(
				r, "last-block-failed", SF_SEV_WARNING,
				"The last advertised block could not be read",
				sub);
		} else {
			/* Find the highest readable LBA by bisection. */
			while (low < high && probes < MAX_BINARY_PROBES) {
				uint64_t mid = low + (high - low + 1) / 2;

				probes++;
				if (read_block(t, state, mid, buf, sub,
					       sizeof(sub)) == SF_OK)
					low = mid;
				else
					high = mid - 1;
			}
			readable = low;
			if (readable < max_lba) {
				char detail[256];
				char rh[32];

				snprintf(detail, sizeof(detail),
					 "Highest readable LBA %llu (%s); "
					 "advertised last LBA %llu. %u probes.",
					 (unsigned long long)readable,
					 sf_size_human(readable * 512u, rh,
						       sizeof(rh)),
					 (unsigned long long)max_lba, probes);
				sf_diag_add_finding(
					r, "capacity-boundary", SF_SEV_CRITICAL,
					"Readable capacity ends before the "
					"advertised end", detail);
			}
		}
		{
			char detail[128];

			snprintf(detail, sizeof(detail),
				 "last readable LBA %llu (%s), probes %u",
				 (unsigned long long)readable,
				 sf_size_human(readable * 512u, human,
					       sizeof(human)),
				 probes);
			sf_diag_add_metric(r, "readable_last_lba",
					   "Last readable LBA", detail);
		}
	}
	free(buf);
	(void)errlen;
	(void)err;
	return SF_OK;
}

/* ------------------------------------------------------------------ */
/* Register consistency                                               */
/* ------------------------------------------------------------------ */

static int diag_registers(const struct sf_device *dev,
			  const struct sf_sd_state *state,
			  struct sf_diag_report *r, char *err, size_t errlen)
{
	struct sf_cid cid;
	struct sf_csd csd;
	struct sf_ocr ocr;
	char human[32];

	if (!dev) {
		sf_set_error(err, errlen, "no device for register check");
		return SF_EINVAL;
	}
	if (dev->has_cid &&
	    sf_decode_cid(dev->type, dev->cid, state->ext_csd_rev, &cid, err,
			  errlen) == SF_OK) {
		if (!cid.crc_ok && dev->type == SF_CARD_SD)
			sf_diag_add_finding(r, "cid-crc", SF_SEV_CRITICAL,
					    "CID CRC7 mismatch",
					    "The CID read from the kernel does "
					    "not validate; treat identification "
					    "as unreliable.");
		else if (!cid.crc_ok)
			sf_diag_add_finding(r, "cid-crc-zero", SF_SEV_NOTICE,
					    "CID CRC field is not programmed",
					    "This eMMC sample stores zero in the "
					    "CID CRC field. Some vendors do not "
					    "program it; the kernel does not "
					    "validate it either.");
		sf_diag_add_metric(r, "cid", "CID", "decoded");
		sf_diag_add_metric(r, "cid_product", "Product name", cid.pnm);
		if (dev->name[0] && strncmp(cid.pnm, dev->name,
					    strlen(dev->name)) != 0 &&
		    strncmp(dev->name, cid.pnm, strlen(cid.pnm)) != 0) {
			char detail[192];

			snprintf(detail, sizeof(detail),
				 "CID PNM '%.40s' vs sysfs name '%.80s'", cid.pnm,
				 dev->name);
			sf_diag_add_finding(r, "cid-name-mismatch",
					    SF_SEV_WARNING,
					    "Product name disagrees with sysfs",
					    detail);
		}
	}
	if (dev->has_csd &&
	    sf_decode_csd(dev->type, dev->csd, &csd, err, errlen) == SF_OK) {
		if (!csd.crc_ok && dev->type == SF_CARD_SD)
			sf_diag_add_finding(r, "csd-crc", SF_SEV_CRITICAL,
					    "CSD CRC7 mismatch",
					    "The CSD does not validate.");
		else if (!csd.crc_ok)
			sf_diag_add_finding(r, "csd-crc-zero", SF_SEV_NOTICE,
					    "CSD CRC field is not programmed",
					    "This eMMC sample stores zero in the "
					    "CSD CRC field.");
		sf_diag_add_metric(r, "csd_capacity", "CSD capacity",
				   sf_size_human(csd.capacity_bytes, human,
						 sizeof(human)));
		if (dev->type == SF_CARD_SD && csd.capacity_authoritative &&
		    csd.capacity_bytes && dev->size_bytes) {
			uint64_t diff = csd.capacity_bytes > dev->size_bytes
						? csd.capacity_bytes -
							  dev->size_bytes
						: dev->size_bytes -
							  csd.capacity_bytes;

			if (diff > dev->size_bytes / 100)
				sf_diag_add_finding(
					r, "csd-size-mismatch",
					SF_SEV_WARNING,
					"SD CSD capacity differs from the "
					"block device",
					"CSD and block layer disagree by more "
					"than 1%. Inspect partitions and the "
					"capacity checks.");
		}
	}
	if (dev->has_ocr) {
		uint8_t ocr_raw[4];

		ocr_raw[0] = (uint8_t)(dev->ocr_raw >> 24);
		ocr_raw[1] = (uint8_t)(dev->ocr_raw >> 16);
		ocr_raw[2] = (uint8_t)(dev->ocr_raw >> 8);
		ocr_raw[3] = (uint8_t)dev->ocr_raw;
		sf_decode_ocr(ocr_raw, &ocr);
		snprintf(human, sizeof(human), "0x%08x", ocr.raw);
		sf_diag_add_metric(r, "ocr", "OCR", human);
		if (state->block_addressed != ocr.ccs &&
		    dev->type != SF_CARD_MMC)
			sf_diag_add_finding(r, "ocr-ccs", SF_SEV_WARNING,
					    "OCR CCS and addressing mode differ",
					    "The OCR card-capacity bit does not "
					    "match the transport addressing "
					    "decision.");
	}
	if (dev->has_scr) {
		struct sf_scr scr;

		if (sf_decode_scr(dev->scr, &scr, err, errlen) == SF_OK) {
			sf_diag_add_metric(r, "sd_spec", "SD spec",
					   sf_sd_spec_name(scr.spec));
			if (!scr.crc_ok) {
				if (scr.crc == 0)
					sf_diag_add_finding(
						r, "scr-crc-zero", SF_SEV_NOTICE,
						"SCR CRC field is not programmed",
						"This card stores zero in the SCR "
						"CRC7 field, as observed on a real "
						"128 MB SDSC sample. The fields "
						"still decode, but the CRC cannot "
						"be verified.");
				else
					sf_diag_add_finding(
						r, "scr-crc", SF_SEV_WARNING,
						"SCR CRC7 mismatch",
						"SCR decoding is unreliable.");
			}
			if (!(scr.bus_widths & 0x5))
				sf_diag_add_finding(
					r, "scr-buswidth", SF_SEV_WARNING,
					"SCR does not advertise 1-bit and "
					"4-bit support",
					"The SD spec requires both bits; the "
					"register may be corrupt.");
		}
	}
	if (dev->has_ssr) {
		struct sf_ssr ssr;

		if (sf_decode_ssr(dev->ssr, &ssr, err, errlen) == SF_OK)
			sf_diag_add_metric(r, "speed_class", "Speed class",
					   sf_speed_class_name(
						   ssr.speed_class));
	}
	return SF_OK;
}

/* ------------------------------------------------------------------ */
/* Read stability                                                     */
/* ------------------------------------------------------------------ */

struct latency_point {
	uint64_t us;
};

static int diag_stability(struct sf_transport *t,
			  const struct sf_sd_state *state,
			  const struct sf_diag_options *opts,
			  struct sf_diag_report *r, char *err, size_t errlen)
{
	size_t samples = opts->samples ? opts->samples
				       : DEFAULT_STABILITY_SAMPLES;
	size_t block_size = 512;
	uint8_t *a = NULL;
	uint8_t *b = NULL;
	size_t unstable = 0;
	size_t repeated = 0;
	size_t changed = 0;
	size_t usable = 0;
	uint32_t prev_crc = 0;
	bool have_prev = false;
	uint64_t start = opts->lba;

	if (samples == 0)
		samples = 1;
	a = malloc(block_size);
	b = malloc(block_size);
	if (!a || !b) {
		free(a);
		free(b);
		return SF_ENOMEM;
	}
	for (size_t i = 0; i < samples; i++) {
		uint32_t first_crc;
		uint32_t second_crc;

		if (read_block(t, state, start + i, a, err, errlen) != SF_OK) {
			r->incomplete = true;
			continue;
		}
		usable++;
		first_crc = sf_crc32(a, block_size);
		if (read_block(t, state, start + i, b, err, errlen) != SF_OK) {
			r->incomplete = true;
			continue;
		}
		second_crc = sf_crc32(b, block_size);
		if (first_crc != second_crc) {
			unstable++;
			if (changed == 0) {
				char detail[192];

				snprintf(detail, sizeof(detail),
					 "first reread changed at LBA %llu",
					 (unsigned long long)(start + i));
				sf_diag_add_finding(
					r, "unstable-read", SF_SEV_WARNING,
					"The same block changed between two reads",
					detail);
			}
			changed++;
		}
		if (have_prev && first_crc == prev_crc &&
		    !buffer_is_constant(a, block_size, 0x00) &&
		    !buffer_is_constant(a, block_size, 0xff))
			repeated++;
		prev_crc = first_crc;
		have_prev = true;
	}
	free(a);
	free(b);
	{
		char value[64];

		snprintf(value, sizeof(value), "%zu", usable);
		sf_diag_add_metric(r, "samples_read", "Blocks read", value);
		snprintf(value, sizeof(value), "%zu", unstable);
		sf_diag_add_metric(r, "unstable", "Unstable blocks", value);
		snprintf(value, sizeof(value), "%zu", repeated);
		sf_diag_add_metric(r, "repeated", "Repeated neighbours", value);
		snprintf(value, sizeof(value), "%zu", changed);
		sf_diag_add_metric(r, "changed_reads", "Changed rereads", value);
	}
	if (usable && repeated + 1 >= usable)
		sf_diag_add_finding(
			r, "repeated-content", SF_SEV_WARNING,
			"Every probed block contains identical data",
			"This is expected for freshly erased media, but on a "
			"card with real data it suggests aliasing or a fake "
			"capacity.");
	if (opts->delay_ms) {
		uint8_t *a2 = malloc(block_size);

		if (a2) {
			uint32_t c1;
			uint32_t c2;

			if (read_block(t, state, start, a2, err, errlen) ==
			    SF_OK) {
				c1 = sf_crc32(a2, block_size);
				sf_sleep_ms(opts->delay_ms);
				if (read_block(t, state, start, a2, err,
					       errlen) == SF_OK) {
					c2 = sf_crc32(a2, block_size);
					if (c1 != c2) {
						char detail[128];

						snprintf(detail,
							 sizeof(detail),
							 "LBA %llu changed after "
							 "%u ms",
							 (unsigned long long)
								 start,
							 opts->delay_ms);
						sf_diag_add_finding(
							r, "dynamic-content",
							SF_SEV_WARNING,
							"Block content is not "
							"stable over time",
							detail);
					}
				}
			}
			free(a2);
		}
	}
	return SF_OK;
}

/* ------------------------------------------------------------------ */
/* Latency                                                            */
/* ------------------------------------------------------------------ */

static int cmp_u64(const void *a, const void *b)
{
	uint64_t x = *(const uint64_t *)a;
	uint64_t y = *(const uint64_t *)b;

	return (x > y) - (x < y);
}

static int diag_latency(struct sf_transport *t, const struct sf_sd_state *state,
			const struct sf_diag_options *opts,
			struct sf_diag_report *r, char *err, size_t errlen)
{
	size_t samples = opts->samples ? opts->samples
				       : DEFAULT_LATENCY_SAMPLES;
	uint8_t *buf = malloc(512);
	uint64_t *times;
	size_t ok = 0;
	uint64_t sum = 0;

	if (!buf)
		return SF_ENOMEM;
	if (samples > 10000)
		samples = 10000;
	times = calloc(samples, sizeof(*times));
	if (!times) {
		free(buf);
		return SF_ENOMEM;
	}
	for (size_t i = 0; i < samples; i++) {
		uint64_t t0 = sf_now_us();

		if (read_block(t, state, opts->lba, buf, err, errlen) != SF_OK) {
			r->incomplete = true;
			continue;
		}
		times[ok] = sf_now_us() - t0;
		sum += times[ok];
		ok++;
	}
	if (ok) {
		char value[64];
		uint64_t p50;
		uint64_t p95;
		uint64_t p99;

		qsort(times, ok, sizeof(*times), cmp_u64);
		p50 = times[ok / 2];
		p95 = times[(ok * 95) / 100];
		p99 = times[(ok * 99) / 100];
		snprintf(value, sizeof(value), "%llu",
			 (unsigned long long)times[0]);
		sf_diag_add_metric(r, "min_us", "Min", value);
		snprintf(value, sizeof(value), "%llu",
			 (unsigned long long)p50);
		sf_diag_add_metric(r, "p50_us", "p50", value);
		snprintf(value, sizeof(value), "%llu",
			 (unsigned long long)p95);
		sf_diag_add_metric(r, "p95_us", "p95", value);
		snprintf(value, sizeof(value), "%llu",
			 (unsigned long long)p99);
		sf_diag_add_metric(r, "p99_us", "p99", value);
		snprintf(value, sizeof(value), "%llu",
			 (unsigned long long)times[ok - 1]);
		sf_diag_add_metric(r, "max_us", "Max", value);
		snprintf(value, sizeof(value), "%llu",
			 (unsigned long long)(sum / ok));
		sf_diag_add_metric(r, "mean_us", "Mean", value);
		snprintf(value, sizeof(value), "%zu", ok);
		sf_diag_add_metric(r, "samples", "Successful samples", value);
		if (p50 > 0 && times[ok - 1] > p50 * 20)
			sf_diag_add_finding(
				r, "latency-tail", SF_SEV_NOTICE,
				"Long-tail latency observed",
				"The slowest read is more than 20x p50; this can "
				"be normal for flash garbage collection, but "
				"repeated outliers deserve attention.");
		if (times[ok - 1] > 2000000)
			sf_diag_add_finding(r, "latency-high",
					    SF_SEV_WARNING,
					    "A read took more than 2 seconds",
					    "Check the bus, power supply and "
					    "card health.");
	}
	free(times);
	free(buf);
	return SF_OK;
}

/* ------------------------------------------------------------------ */
/* Fingerprint                                                        */
/* ------------------------------------------------------------------ */

struct known_signature {
	const char *name;
	const char *ascii;
	const char *meaning;
	enum sf_confidence confidence;
};

static const struct known_signature builtin_signatures[] = {
	{ "CBM3080", "Chipsbank CBM3080",
	  "Observed on two industrial samples; suspected controller/"
	  "diagnostic mode, not proven",
	  SF_CONF_LOW },
};

static bool match_signature(const uint8_t *buf, size_t len,
			    const char *signature)
{
	size_t n = strlen(signature);

	if (n == 0 || n > len)
		return false;
	for (size_t off = 0; off + n <= len; off++)
		if (memcmp(buf + off, signature, n) == 0)
			return true;
	return false;
}

static int diag_fingerprint(struct sf_transport *t,
			    const struct sf_device *dev,
			    const struct sf_sd_state *state,
			    const struct sf_db *db,
			    const struct sf_diag_options *opts,
			    struct sf_diag_report *r, char *err, size_t errlen)
{
	size_t blocks = opts->quick ? 2 : 8;
	uint8_t *buf = malloc(blocks * 512);
	size_t found = 0;

	if (!buf)
		return SF_ENOMEM;
	memset(buf, 0, blocks * 512);
	for (size_t i = 0; i < blocks; i++) {
		if (read_block(t, state, i, buf + i * 512, err, errlen) !=
		    SF_OK) {
			r->incomplete = true;
			break;
		}
	}
	for (size_t i = 0; i < SF_ARRAY_SIZE(builtin_signatures); i++) {
		if (match_signature(buf, blocks * 512,
				    builtin_signatures[i].ascii)) {
			sf_diag_add_finding(
				r, builtin_signatures[i].name, SF_SEV_NOTICE,
				builtin_signatures[i].meaning,
				"Built-in signature observed in the first "
				"blocks. Treat as a fingerprint, not proof of "
				"the controller or NAND vendor.");
			found++;
		}
	}
	if (db) {
		const struct sf_table *table = sf_db_table(db, "fingerprints");

		if (table) {
			for (size_t i = 0; i < table->row_count; i++) {
				const char *sig =
					sf_row_get(&table->rows[i], table,
						   "signature");
				const char *meaning =
					sf_row_get(&table->rows[i], table,
						   "meaning");

				if (sig && match_signature(buf, blocks * 512,
							   sig)) {
					sf_diag_add_finding(
						r, table->rows[i].key,
						SF_SEV_NOTICE,
						meaning ? meaning
							: "Known signature found",
						"Matched the local fingerprint "
						"database.");
					found++;
				}
			}
		}
	}
	sf_diag_add_metric(r, "scanned_blocks", "Blocks scanned",
			   opts->quick ? "2" : "8");
	if (found == 0)
		sf_diag_add_finding(r, "no-signature", SF_SEV_INFO,
				    "No known fingerprint found",
				    "Absence of a known signature is not proof "
				    "of a genuine card.");
	if (dev && dev->has_cid) {
		struct sf_cid cid;

		if (sf_decode_cid(dev->type, dev->cid, state->ext_csd_rev, &cid,
				  err, errlen) == SF_OK)
			sf_diag_add_metric(r, "cid_product", "CID product",
					   cid.pnm);
	}
	free(buf);
	return SF_OK;
}

/* ------------------------------------------------------------------ */
/* Entry point                                                        */
/* ------------------------------------------------------------------ */

static int run_one(struct sf_transport *t, const struct sf_device *dev,
		   const struct sf_sd_state *state, const struct sf_db *db,
		   enum sf_diag_id id, const struct sf_diag_options *opts,
		   struct sf_diag_report *r, char *err, size_t errlen)
{
	switch (id) {
	case SF_DIAG_CAPACITY:
		return diag_capacity(t, dev, state, opts, r, err, errlen);
	case SF_DIAG_REGISTERS:
		return diag_registers(dev, state, r, err, errlen);
	case SF_DIAG_STABILITY:
		return diag_stability(t, state, opts, r, err, errlen);
	case SF_DIAG_LATENCY:
		return diag_latency(t, state, opts, r, err, errlen);
	case SF_DIAG_FINGERPRINT:
		return diag_fingerprint(t, dev, state, db, opts, r, err, errlen);
	default:
		return SF_EINVAL;
	}
}

int sf_diag_run(struct sf_transport *t, const struct sf_device *dev,
		const struct sf_sd_state *state, const struct sf_db *db,
		enum sf_diag_id id, const struct sf_diag_options *opts,
		struct sf_diag_report *report, char *err, size_t errlen)
{
	struct sf_diag_options defaults = { 0 };
	int rc = SF_OK;

	if (!t || !state || !report) {
		sf_set_error(err, errlen, "missing diagnostics arguments");
		return SF_EINVAL;
	}
	if (!opts)
		opts = &defaults;
	if (id == SF_DIAG_ALL) {
		static const enum sf_diag_id order[] = {
			SF_DIAG_REGISTERS,	 SF_DIAG_CAPACITY,
			SF_DIAG_FINGERPRINT, SF_DIAG_STABILITY,
			SF_DIAG_LATENCY,
		};

		for (size_t i = 0; i < SF_ARRAY_SIZE(order); i++) {
			int sub = run_one(t, dev, state, db, order[i], opts,
					  report, err, errlen);

			if (sub != SF_OK) {
				rc = sub;
				report->incomplete = true;
			}
		}
	} else {
		rc = run_one(t, dev, state, db, id, opts, report, err, errlen);
	}
	report->elapsed_us = sf_now_us() - report->started_us;
	return rc;
}
