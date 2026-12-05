/*
 * Evidence-based TSV database.
 *
 * Every table starts with a comment block and a tab-separated header. The
 * first column is the key. Rows may carry `source` and `confidence`
 * columns; the verifier warns when they are missing.
 *
 * SPDX-License-Identifier: GPL-2.0-only
 */
#include "sdforge/database.h"

#include <ctype.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "sdforge/log.h"
#include "sdforge/result.h"
#include "sdforge/util.h"

#ifndef SF_DEFAULT_DB_DIR
#define SF_DEFAULT_DB_DIR "/usr/local/share/sdforge/database"
#endif

static const char *const table_names[] = {
	"manufacturers", "cards", "controllers", "fingerprints",
	"platforms",	   "quirks", "protocol",    "protocol_notes",
};

const char *sf_confidence_name(enum sf_confidence confidence)
{
	switch (confidence) {
	case SF_CONF_HIGH:
		return "high";
	case SF_CONF_MEDIUM:
		return "medium";
	case SF_CONF_LOW:
		return "low";
	default:
		return "unknown";
	}
}

enum sf_confidence sf_confidence_parse(const char *s)
{
	if (!s)
		return SF_CONF_UNKNOWN;
	if (sf_equals_ci(s, "high"))
		return SF_CONF_HIGH;
	if (sf_equals_ci(s, "medium") || sf_equals_ci(s, "med"))
		return SF_CONF_MEDIUM;
	if (sf_equals_ci(s, "low"))
		return SF_CONF_LOW;
	return SF_CONF_UNKNOWN;
}

static void free_table(struct sf_table *table)
{
	size_t i;

	for (i = 0; i < table->row_count; i++) {
		size_t k;

		for (k = 0; k < table->rows[i].value_count; k++)
			free(table->rows[i].values[k]);
		free(table->rows[i].values);
	}
	free(table->rows);
	for (i = 0; i < table->column_count; i++)
		free(table->columns[i]);
	free(table->columns);
	memset(table, 0, sizeof(*table));
}

void sf_db_free(struct sf_db *db)
{
	size_t i;

	if (!db)
		return;
	for (i = 0; i < db->table_count; i++)
		free_table(&db->tables[i]);
	free(db->tables);
	free(db);
}

static size_t split_tabs(char *line, char **fields, size_t max)
{
	size_t count = 0;
	char *p = line;

	while (count < max) {
		char *tab = strchr(p, '\t');

		fields[count++] = p;
		if (!tab)
			break;
		*tab = '\0';
		p = tab + 1;
	}
	return count;
}

static int parse_header(char *line, struct sf_table *table, const char *path,
			unsigned lineno, char *err, size_t errlen)
{
	char *fields[64];
	size_t n;
	size_t i;

	n = split_tabs(line, fields, SF_ARRAY_SIZE(fields));
	if (n < 2) {
		sf_set_error(err, errlen, "%s:%u: header needs at least two columns",
			     path, lineno);
		return SF_EINVAL;
	}
	table->columns = calloc(n, sizeof(*table->columns));
	if (!table->columns) {
		sf_set_error(err, errlen, "out of memory");
		return SF_ENOMEM;
	}
	for (i = 0; i < n; i++) {
		sf_trim(fields[i]);
		if (!fields[i][0]) {
			table->column_count = i;
			sf_set_error(err, errlen, "%s:%u: empty column name", path,
				     lineno);
			return SF_EINVAL;
		}
		table->columns[i] = strdup(fields[i]);
		if (!table->columns[i]) {
			table->column_count = i;
			sf_set_error(err, errlen, "out of memory");
			return SF_ENOMEM;
		}
	}
	table->column_count = n;
	return SF_OK;
}

static int append_row(struct sf_table *table, char **fields, size_t n,
		      unsigned lineno, const char *path, char *err,
		      size_t errlen)
{
	struct sf_row row;
	struct sf_row *tmp;
	size_t i;

	if (n != table->column_count) {
		sf_set_error(err, errlen,
			     "%s:%u: expected %zu columns, found %zu", path,
			     lineno, table->column_count, n);
		return SF_EINVAL;
	}
	memset(&row, 0, sizeof(row));
	sf_trim(fields[0]);
	if (!fields[0][0]) {
		sf_set_error(err, errlen, "%s:%u: empty key", path, lineno);
		return SF_EINVAL;
	}
	for (i = 0; i < strlen(fields[0]); i++)
		fields[0][i] = (char)toupper((unsigned char)fields[0][i]);
	sf_strlcpy(row.key, fields[0], sizeof(row.key));
	row.line = lineno;
	row.value_count = n - 1;
	if (row.value_count > 0) {
		row.values = calloc(row.value_count, sizeof(*row.values));
		if (!row.values) {
			sf_set_error(err, errlen, "out of memory");
			return SF_ENOMEM;
		}
		for (i = 1; i < n; i++) {
			sf_trim(fields[i]);
			row.values[i - 1] = strdup(fields[i]);
			if (!row.values[i - 1]) {
				sf_set_error(err, errlen, "out of memory");
				return SF_ENOMEM;
			}
		}
	}
	/* Duplicate keys are a data bug; report the file and line. */
	for (i = 0; i < table->row_count; i++) {
		if (strcmp(table->rows[i].key, row.key) == 0) {
			sf_set_error(err, errlen,
				     "%s:%u: duplicate key '%s' (first at line %u)",
				     path, lineno, row.key, table->rows[i].line);
			for (size_t k = 0; k < row.value_count; k++)
				free(row.values[k]);
			free(row.values);
			return SF_EINVAL;
		}
	}
	tmp = realloc(table->rows, (table->row_count + 1) * sizeof(*tmp));
	if (!tmp) {
		for (i = 0; i < row.value_count; i++)
			free(row.values[i]);
		free(row.values);
		sf_set_error(err, errlen, "out of memory");
		return SF_ENOMEM;
	}
	table->rows = tmp;
	table->rows[table->row_count++] = row;
	return SF_OK;
}

static int load_table(const char *dir, const char *name, struct sf_table *table,
		      char *err, size_t errlen)
{
	char path[PATH_MAX];
	FILE *fp;
	char *line = NULL;
	size_t cap = 0;
	ssize_t n;
	unsigned lineno = 0;
	int rc = SF_OK;
	bool header_done = false;

	if (sf_path_join(path, sizeof(path), dir, name) != SF_OK) {
		sf_set_error(err, errlen, "database path too long");
		return SF_ERANGE;
	}
	{
		char file[PATH_MAX + 16];

		snprintf(file, sizeof(file), "%s.tsv", path);
		sf_strlcpy(path, file, sizeof(path));
	}
	fp = fopen(path, "r");
	if (!fp) {
		if (errno == ENOENT)
			return SF_ENOENT;
		sf_set_error(err, errlen, "cannot open %s: %s", path,
			     strerror(errno));
		return SF_EIO;
	}
	sf_strlcpy(table->name, name, sizeof(table->name));
	while ((n = getline(&line, &cap, fp)) >= 0) {
		char *fields[64];
		size_t count;

		lineno++;
		if (n > 0 && line[n - 1] == '\n')
			line[n - 1] = '\0';
		if (line[0] == '#' || line[0] == '\0')
			continue;
		if (!header_done) {
			rc = parse_header(line, table, path, lineno, err, errlen);
			if (rc != SF_OK)
				break;
			header_done = true;
			continue;
		}
		count = split_tabs(line, fields, SF_ARRAY_SIZE(fields));
		rc = append_row(table, fields, count, lineno, path, err, errlen);
		if (rc != SF_OK)
			break;
	}
	free(line);
	fclose(fp);
	if (rc == SF_OK && !header_done) {
		sf_set_error(err, errlen, "%s: empty table (no header)", path);
		rc = SF_EINVAL;
	}
	return rc;
}

int sf_db_load(const char *dir, struct sf_db **out, char *err, size_t errlen)
{
	struct sf_db *db;
	size_t i;

	if (!dir || !out) {
		sf_set_error(err, errlen, "missing database directory");
		return SF_EINVAL;
	}
	db = calloc(1, sizeof(*db));
	if (!db) {
		sf_set_error(err, errlen, "out of memory");
		return SF_ENOMEM;
	}
	sf_strlcpy(db->path, dir, sizeof(db->path));
	db->tables = calloc(SF_ARRAY_SIZE(table_names), sizeof(*db->tables));
	if (!db->tables) {
		free(db);
		sf_set_error(err, errlen, "out of memory");
		return SF_ENOMEM;
	}
	for (i = 0; i < SF_ARRAY_SIZE(table_names); i++) {
		int rc = load_table(dir, table_names[i], &db->tables[i], err,
				    errlen);

		if (rc == SF_ENOENT)
			continue;
		if (rc != SF_OK) {
			sf_db_free(db);
			return rc;
		}
		db->table_count = i + 1;
	}
	*out = db;
	return SF_OK;
}

const struct sf_table *sf_db_table(const struct sf_db *db, const char *name)
{
	size_t i;

	if (!db || !name)
		return NULL;
	for (i = 0; i < db->table_count; i++)
		if (sf_equals_ci(db->tables[i].name, name))
			return &db->tables[i];
	return NULL;
}

const struct sf_row *sf_db_lookup(const struct sf_db *db, const char *table,
				  const char *key)
{
	const struct sf_table *t = sf_db_table(db, table);
	char upper[80];
	size_t i;

	if (!t || !key)
		return NULL;
	sf_strlcpy(upper, key, sizeof(upper));
	for (i = 0; i < strlen(upper); i++)
		upper[i] = (char)toupper((unsigned char)upper[i]);
	for (i = 0; i < t->row_count; i++)
		if (strcmp(t->rows[i].key, upper) == 0)
			return &t->rows[i];
	return NULL;
}

const struct sf_row *sf_db_lookup_manufacturer(const struct sf_db *db,
					       uint8_t mid, uint16_t oid)
{
	char key[16];

	snprintf(key, sizeof(key), "%02X:%04X", mid, oid);
	if (sf_db_lookup(db, "manufacturers", key))
		return sf_db_lookup(db, "manufacturers", key);
	snprintf(key, sizeof(key), "%02X:*", mid);
	return sf_db_lookup(db, "manufacturers", key);
}

const struct sf_row *sf_db_lookup_cid(const struct sf_db *db,
				      const uint8_t cid[16])
{
	char key[40];
	size_t i;

	if (!db || !cid)
		return NULL;
	for (i = 0; i < 16; i++) {
		static const char hex[] = "0123456789ABCDEF";

		key[i * 2] = hex[cid[i] >> 4];
		key[i * 2 + 1] = hex[cid[i] & 0x0f];
	}
	key[32] = '\0';
	return sf_db_lookup(db, "cards", key);
}

const char *sf_row_get(const struct sf_row *row, const struct sf_table *table,
		       const char *column)
{
	size_t i;

	if (!row || !table || !column)
		return NULL;
	if (sf_equals_ci(column, table->columns[0]))
		return row->key;
	for (i = 1; i < table->column_count; i++)
		if (sf_equals_ci(column, table->columns[i]))
			return (i - 1 < row->value_count) ? row->values[i - 1]
							  : NULL;
	return NULL;
}

enum sf_confidence sf_row_confidence(const struct sf_row *row,
				     const struct sf_table *table)
{
	if (!row || !table)
		return SF_CONF_UNKNOWN;
	return sf_confidence_parse(sf_row_get(row, table, "confidence"));
}

int sf_db_default_dir(char *buf, size_t cap)
{
	const char *env = getenv("SDFORGE_DB");
	char exe[PATH_MAX];
	char candidate[PATH_MAX + 64];
	ssize_t n;

	if (env && *env) {
		sf_strlcpy(buf, env, cap);
		return access(buf, R_OK) == 0 ? SF_OK : SF_ENOENT;
	}
	n = readlink("/proc/self/exe", exe, sizeof(exe) - 1);
	if (n > 0) {
		char *slash;

		exe[n] = '\0';
		slash = strrchr(exe, '/');
		if (slash) {
			*slash = '\0';
			snprintf(candidate, sizeof(candidate), "%s/database",
				 exe);
			if (access(candidate, R_OK) == 0) {
				sf_strlcpy(buf, candidate, cap);
				return SF_OK;
			}
			/* build/tree layout: <prefix>/share/sdforge/database */
			snprintf(candidate, sizeof(candidate),
				 "%s/../share/sdforge/database", exe);
			if (access(candidate, R_OK) == 0) {
				sf_strlcpy(buf, candidate, cap);
				return SF_OK;
			}
		}
	}
	if (access(SF_DEFAULT_DB_DIR, R_OK) == 0) {
		sf_strlcpy(buf, SF_DEFAULT_DB_DIR, cap);
		return SF_OK;
	}
	sf_strlcpy(buf, "database", cap);
	return access(buf, R_OK) == 0 ? SF_OK : SF_ENOENT;
}

static bool has_column(const struct sf_table *table, const char *name)
{
	size_t i;

	for (i = 0; i < table->column_count; i++)
		if (sf_equals_ci(table->columns[i], name))
			return true;
	return false;
}

int sf_db_verify(const struct sf_db *db, FILE *out, unsigned *errors,
		 unsigned *warnings)
{
	unsigned errs = 0;
	unsigned warns = 0;
	size_t i;

	if (!db) {
		if (out)
			fprintf(out, "no database loaded\n");
		if (errors)
			*errors = 1;
		return SF_EINVAL;
	}
	for (i = 0; i < db->table_count; i++) {
		const struct sf_table *t = &db->tables[i];
		size_t r;

		if (t->row_count == 0)
			continue;
		if (!has_column(t, "source")) {
			warns++;
			if (out)
				fprintf(out, "warn: %s: no 'source' column\n",
					t->name);
		}
		if (!has_column(t, "confidence")) {
			warns++;
			if (out)
				fprintf(out, "warn: %s: no 'confidence' column\n",
					t->name);
		}
		for (r = 0; r < t->row_count; r++) {
			const struct sf_row *row = &t->rows[r];
			const char *conf = sf_row_get(row, t, "confidence");
			const char *src = sf_row_get(row, t, "source");
			size_t k;

			for (k = 0; k < row->value_count; k++)
				if (!row->values[k]) {
					errs++;
					if (out)
						fprintf(out,
							"error: %s:%u: null field\n",
							t->name, row->line);
				}
			if (has_column(t, "confidence") && conf &&
			    sf_confidence_parse(conf) == SF_CONF_UNKNOWN) {
				warns++;
				if (out)
					fprintf(out,
						"warn: %s:%u: unknown confidence '%s'\n",
						t->name, row->line, conf);
			}
			if (has_column(t, "source") && (!src || !*src)) {
				warns++;
				if (out)
					fprintf(out,
						"warn: %s:%u: empty source\n",
						t->name, row->line);
			}
		}
	}
	if (out) {
		fprintf(out, "database: %s\n", db->path);
		fprintf(out, "tables: %zu, errors: %u, warnings: %u\n",
			db->table_count, errs, warns);
	}
	if (errors)
		*errors = errs;
	if (warnings)
		*warnings = warns;
	return errs ? SF_EINVAL : SF_OK;
}
