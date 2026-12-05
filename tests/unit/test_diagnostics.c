/* SPDX-License-Identifier: GPL-2.0-only */
#include <stdio.h>

#include "test.h"

#include "sdforge/diagnostics.h"
#include "sdforge/json.h"

void test_diagnostics(void)
{
	struct sf_diag_report r;
	struct sf_json j;
	FILE *fp = tmpfile();
	char buf[2048];
	size_t n;

	TEST_ASSERT(fp != NULL);
	sf_diag_report_init(&r, SF_DIAG_CAPACITY, "capacity");
	sf_diag_add_metric(&r, "csd_capacity", "CSD capacity", "1.00 GiB");
	sf_diag_add_finding(&r, "test", SF_SEV_WARNING, "a warning", "detail");
	r.elapsed_us = 42;
	TEST_EQ_U64(r.metric_count, 1);
	TEST_EQ_U64(r.finding_count, 1);

	sf_json_init(&j, fp, false);
	sf_diag_report_json(&r, &j);
	TEST_ASSERT(sf_json_ok(&j));
	fflush(fp);
	rewind(fp);
	n = fread(buf, 1, sizeof(buf) - 1, fp);
	buf[n] = '\0';
	fclose(fp);
	TEST_ASSERT(strstr(buf, "\"id\":\"capacity\""));
	TEST_ASSERT(strstr(buf, "\"severity\":\"warning\""));
	TEST_ASSERT(strstr(buf, "\"elapsed_us\":42"));
	sf_diag_report_free(&r);
}
