/* SPDX-License-Identifier: GPL-2.0-only */
#include <stdio.h>

#include "test.h"

#include "sdforge/json.h"

void test_json(void)
{
	struct sf_json j;
	FILE *fp = tmpfile();
	char buf[512];
	size_t n;

	TEST_ASSERT(fp != NULL);
	sf_json_init(&j, fp, false);
	sf_json_object_begin(&j);
	sf_json_kv_uint(&j, "a", 1);
	sf_json_key(&j, "b");
	sf_json_array_begin(&j);
	sf_json_bool(&j, true);
	sf_json_null(&j);
	sf_json_string(&j, "x\"y");
	sf_json_array_end(&j);
	sf_json_key(&j, "c");
	sf_json_object_begin(&j);
	sf_json_kv_int(&j, "d", 0);
	sf_json_object_end(&j);
	sf_json_object_end(&j);
	TEST_ASSERT(sf_json_ok(&j));
	fflush(fp);
	rewind(fp);
	n = fread(buf, 1, sizeof(buf) - 1, fp);
	buf[n] = '\0';
	fclose(fp);
	TEST_EQ_STR(buf,
		    "{\"a\":1,\"b\":[true,null,\"x\\\"y\"],\"c\":{\"d\":0}}");

	/* Unbalanced output must be rejected. */
	fp = tmpfile();
	sf_json_init(&j, fp, false);
	sf_json_object_begin(&j);
	TEST_ASSERT(!sf_json_ok(&j));
	fclose(fp);
}
