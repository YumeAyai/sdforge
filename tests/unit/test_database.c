/* SPDX-License-Identifier: GPL-2.0-only */
#include "test.h"

#include "sdforge/database.h"
#include "sdforge/util.h"

void test_database(void)
{
	struct sf_db *db = NULL;
	char err[256];
	unsigned errors = 0, warnings = 0;
	const struct sf_table *table;
	const struct sf_row *row;
	uint8_t cid[16];
	size_t cid_len = 0;

	TEST_ASSERT(sf_db_load("database", &db, err, sizeof(err)) == 0);
	TEST_ASSERT(sf_db_verify(db, NULL, &errors, &warnings) == 0);
	TEST_EQ_U64(errors, 0);
	TEST_EQ_U64(warnings, 0);

	row = sf_db_lookup_manufacturer(db, 0xfe, 0x3432);
	TEST_ASSERT(row != NULL);
	table = sf_db_table(db, "manufacturers");
	TEST_ASSERT(table != NULL);
	TEST_EQ_STR(sf_row_get(row, table, "vendor"), "Philips (brand only)");
	TEST_EQ_STR(sf_row_get(row, table, "confidence"), "low");
	TEST_ASSERT(sf_row_confidence(row, table) == SF_CONF_LOW);

	TEST_ASSERT(sf_parse_hex("fe3432534400000020000000e20182a7", cid, 16,
				 &cid_len) == 0 && cid_len == 16);
	row = sf_db_lookup_cid(db, cid);
	TEST_ASSERT(row != NULL);
	TEST_EQ_STR(sf_row_get(row, sf_db_table(db, "cards"), "confidence"),
		    "low");
	TEST_ASSERT(sf_db_lookup(db, "protocol", "CMD8") != NULL);
	TEST_ASSERT(sf_db_lookup(db, "protocol", "not-a-command") == NULL);
	sf_db_free(db);
}
