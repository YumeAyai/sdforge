/* SPDX-License-Identifier: GPL-2.0-only */
#include "test.h"

int test_failures;
int test_checks;

int main(void)
{
	test_util();
	test_json();
	test_crc();
	test_decoder();
	test_database();
	test_protocol();
	test_trace();
	test_diagnostics();
	test_transport();
	printf("\n%u checks, %d failures\n", (unsigned)test_checks,
	       test_failures);
	return test_failures ? 1 : 0;
}
