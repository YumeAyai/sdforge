/*
 * Tiny dependency-free test harness.
 * SPDX-License-Identifier: GPL-2.0-only
 */
#ifndef SDFORGE_TEST_H
#define SDFORGE_TEST_H

#include <stdio.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

extern int test_failures;
extern int test_checks;

#define TEST_ASSERT(cond)                                                    \
	do {                                                                 \
		test_checks++;                                               \
		if (!(cond)) {                                               \
			fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__,         \
				__LINE__, #cond);                            \
			test_failures++;                                     \
		}                                                            \
	} while (0)

#define TEST_EQ_U64(a, b) TEST_ASSERT((uint64_t)(a) == (uint64_t)(b))
#define TEST_EQ_INT(a, b) TEST_ASSERT((long long)(a) == (long long)(b))
#define TEST_EQ_STR(a, b) TEST_ASSERT(strcmp((a), (b)) == 0)

void test_util(void);
void test_json(void);
void test_crc(void);
void test_decoder(void);
void test_database(void);
void test_protocol(void);
void test_trace(void);
void test_diagnostics(void);
void test_transport(void);

#endif /* SDFORGE_TEST_H */
