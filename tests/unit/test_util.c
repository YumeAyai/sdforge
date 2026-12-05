/* SPDX-License-Identifier: GPL-2.0-only */
#include "test.h"

#include "sdforge/util.h"

void test_util(void)
{
	uint64_t v;
	uint8_t buf[8];
	size_t len;
	bool b;
	char text[16];

	TEST_ASSERT(sf_parse_u64("0x1aa", &v) == 0 && v == 0x1aa);
	TEST_ASSERT(sf_parse_u64("4660", &v) == 0 && v == 4660);
	TEST_ASSERT(sf_parse_u64("-1", &v) != 0);
	TEST_ASSERT(sf_parse_u64("12x", &v) != 0);
	TEST_ASSERT(sf_parse_u64("", &v) != 0);

	TEST_ASSERT(sf_parse_size("64G", &v) == 0 && v == 64ull * 1024 * 1024 * 1024);
	TEST_ASSERT(sf_parse_size("1MiB", &v) == 0 && v == 1024 * 1024);
	TEST_ASSERT(sf_parse_size("512", &v) == 0 && v == 512);
	TEST_ASSERT(sf_parse_size("12Q", &v) != 0);

	TEST_ASSERT(sf_parse_bool("yes", &b) == 0 && b);
	TEST_ASSERT(sf_parse_bool("0", &b) == 0 && !b);
	TEST_ASSERT(sf_parse_bool("maybe", &b) != 0);

	TEST_ASSERT(sf_parse_hex("0x9001", buf, sizeof(buf), &len) == 0 &&
		    len == 2 && buf[0] == 0x90 && buf[1] == 0x01);
	TEST_ASSERT(sf_parse_hex("900", buf, sizeof(buf), &len) != 0);
	TEST_ASSERT(sf_parse_hex("zz", buf, sizeof(buf), &len) != 0);

	TEST_ASSERT(sf_contains_ci("Erase the range", "erase"));
	TEST_ASSERT(!sf_contains_ci("Erase", "write"));
	TEST_ASSERT(sf_starts_ci("CMD56", "cmd"));
	TEST_ASSERT(sf_equals_ci("SD", "sd"));

	sf_strlcpy(text, "  hello  ", sizeof(text));
	sf_trim(text);
	TEST_EQ_STR(text, "hello");

	TEST_ASSERT(sf_size_human(1024 * 1024, text, sizeof(text)) == text);
	TEST_EQ_STR(text, "1.00 MiB");
}
