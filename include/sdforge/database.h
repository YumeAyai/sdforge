/*
 * Evidence-based local database (TSV tables with provenance columns).
 * SPDX-License-Identifier: GPL-2.0-only
 */
#ifndef SDFORGE_DATABASE_H
#define SDFORGE_DATABASE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#include "sdforge/sdforge.h"

enum sf_confidence {
	SF_CONF_UNKNOWN = 0,
	SF_CONF_LOW = 1,
	SF_CONF_MEDIUM = 2,
	SF_CONF_HIGH = 3,
};

const char *sf_confidence_name(enum sf_confidence confidence);
enum sf_confidence sf_confidence_parse(const char *s);

struct sf_row {
	char key[80];
	char **values; /* one per column after the key column */
	size_t value_count;
	unsigned line;
};

struct sf_table {
	char name[40];
	char **columns; /* column names including the first (key) column */
	size_t column_count;
	struct sf_row *rows;
	size_t row_count;
};

struct sf_db {
	char path[PATH_MAX];
	struct sf_table *tables;
	size_t table_count;
};

/*
 * Load every known TSV table from `dir`. A missing optional table is not an
 * error; a malformed row is. `err` receives a specific message.
 */
int sf_db_load(const char *dir, struct sf_db **out, char *err, size_t errlen);
void sf_db_free(struct sf_db *db);

const struct sf_table *sf_db_table(const struct sf_db *db, const char *name);
const struct sf_row *sf_db_lookup(const struct sf_db *db, const char *table,
				  const char *key);
const struct sf_row *sf_db_lookup_manufacturer(const struct sf_db *db,
					       uint8_t mid, uint16_t oid);
const struct sf_row *sf_db_lookup_cid(const struct sf_db *db,
				      const uint8_t cid[16]);

const char *sf_row_get(const struct sf_row *row, const struct sf_table *table,
		       const char *column);
enum sf_confidence sf_row_confidence(const struct sf_row *row,
				     const struct sf_table *table);

/*
 * Resolve the database directory: SDFORGE_DB, or <exe-dir>/database,
 * or the compile-time default. Returns 0 and fills buf when found.
 */
int sf_db_default_dir(char *buf, size_t cap);

/* Validate schema, duplicate keys and provenance columns. */
int sf_db_verify(const struct sf_db *db, FILE *out, unsigned *errors,
		 unsigned *warnings);

#endif /* SDFORGE_DATABASE_H */
