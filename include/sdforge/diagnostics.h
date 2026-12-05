/*
 * Read-only diagnostics and their structured report.
 * SPDX-License-Identifier: GPL-2.0-only
 */
#ifndef SDFORGE_DIAGNOSTICS_H
#define SDFORGE_DIAGNOSTICS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "sdforge/database.h"
#include "sdforge/decoder.h"
#include "sdforge/device.h"
#include "sdforge/protocol.h"
#include "sdforge/transport.h"

struct sf_json;

enum sf_diag_id {
	SF_DIAG_CAPACITY = 0,
	SF_DIAG_REGISTERS,
	SF_DIAG_STABILITY,
	SF_DIAG_LATENCY,
	SF_DIAG_FINGERPRINT,
	SF_DIAG_ALL,
};

enum sf_diag_severity {
	SF_SEV_INFO = 0,
	SF_SEV_NOTICE,
	SF_SEV_WARNING,
	SF_SEV_CRITICAL,
};

struct sf_diag_finding {
	char id[48];
	enum sf_diag_severity severity;
	char summary[192];
	char detail[512];
};

struct sf_diag_metric {
	char key[48];
	char label[80];
	char value[64];
};

struct sf_diag_report {
	enum sf_diag_id id;
	char title[80];
	uint64_t started_us;
	uint64_t elapsed_us;
	struct sf_diag_finding *findings;
	size_t finding_count;
	struct sf_diag_metric *metrics;
	size_t metric_count;
	bool incomplete;
};

struct sf_diag_options {
	uint64_t lba;
	size_t blocks;      /* blocks per stability sample */
	size_t samples;     /* number of distinct LBAs to compare */
	unsigned delay_ms;  /* delay for dynamic-content check */
	bool quick;         /* fewer probes / smaller scans */
	bool assume_yes;    /* accepted by CLI before calling */
};

void sf_diag_report_init(struct sf_diag_report *r, enum sf_diag_id id,
			 const char *title);
void sf_diag_report_free(struct sf_diag_report *r);
void sf_diag_add_finding(struct sf_diag_report *r, const char *id,
			 enum sf_diag_severity sev, const char *summary,
			 const char *detail);
void sf_diag_add_metric(struct sf_diag_report *r, const char *key,
			const char *label, const char *value);
void sf_diag_report_print(const struct sf_diag_report *r, FILE *out);
void sf_diag_report_json(const struct sf_diag_report *r, struct sf_json *json);

int sf_diag_run(struct sf_transport *t, const struct sf_device *dev,
		const struct sf_sd_state *state, const struct sf_db *db,
		enum sf_diag_id id, const struct sf_diag_options *opts,
		struct sf_diag_report *report, char *err, size_t errlen);

const char *sf_diag_id_name(enum sf_diag_id id);
const char *sf_diag_severity_name(enum sf_diag_severity sev);

#endif /* SDFORGE_DIAGNOSTICS_H */
