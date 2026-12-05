/*
 * Minimal streaming JSON writer. Never allocates; depth is bounded.
 * SPDX-License-Identifier: GPL-2.0-only
 */
#ifndef SDFORGE_JSON_H
#define SDFORGE_JSON_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#include "sdforge/sdforge.h"

#define SF_JSON_MAX_DEPTH 24

struct sf_json {
	FILE *fp;
	int level;
	bool pretty;
	bool failed;
	bool first[SF_JSON_MAX_DEPTH];
	bool after_key;
};

void sf_json_init(struct sf_json *j, FILE *fp, bool pretty);
bool sf_json_ok(const struct sf_json *j);

void sf_json_object_begin(struct sf_json *j);
void sf_json_object_end(struct sf_json *j);
void sf_json_array_begin(struct sf_json *j);
void sf_json_array_end(struct sf_json *j);
void sf_json_key(struct sf_json *j, const char *key);

void sf_json_string(struct sf_json *j, const char *s);
void sf_json_uint(struct sf_json *j, uint64_t v);
void sf_json_int(struct sf_json *j, int64_t v);
void sf_json_bool(struct sf_json *j, bool v);
void sf_json_null(struct sf_json *j);
void sf_json_hex(struct sf_json *j, const uint8_t *data, size_t len);
void sf_json_double(struct sf_json *j, double v, unsigned precision);

void sf_json_kv_string(struct sf_json *j, const char *key, const char *v);
void sf_json_kv_uint(struct sf_json *j, const char *key, uint64_t v);
void sf_json_kv_int(struct sf_json *j, const char *key, int64_t v);
void sf_json_kv_bool(struct sf_json *j, const char *key, bool v);
void sf_json_kv_null(struct sf_json *j, const char *key);
void sf_json_kv_hex(struct sf_json *j, const char *key, const uint8_t *data,
		    size_t len);
void sf_json_kv_size(struct sf_json *j, const char *key, uint64_t bytes);

/* Emit a raw JSON value; caller is responsible for validity. */
void sf_json_raw(struct sf_json *j, const char *raw);

#endif /* SDFORGE_JSON_H */
