/*
 * SPDX-License-Identifier: GPL-2.0-only
 */
#include "sdforge/json.h"

#include <math.h>
#include <string.h>

static void indent(struct sf_json *j)
{
	int i;

	if (!j->pretty)
		return;
	fputc('\n', j->fp);
	for (i = 0; i < j->level; i++)
		fputs("  ", j->fp);
}

static void fail(struct sf_json *j)
{
	j->failed = true;
}

static bool enter_value(struct sf_json *j)
{
	if (j->failed || j->level < 0 || j->level >= SF_JSON_MAX_DEPTH) {
		fail(j);
		return false;
	}
	if (j->after_key) {
		j->after_key = false;
		return true;
	}
	if (j->level > 0) {
		if (!j->first[j->level])
			fputc(',', j->fp);
		j->first[j->level] = false;
		indent(j);
	}
	return true;
}

static void write_string(struct sf_json *j, const char *s)
{
	const unsigned char *p = (const unsigned char *)(s ? s : "");

	fputc('"', j->fp);
	for (; *p; p++) {
		switch (*p) {
		case '"':
			fputs("\\\"", j->fp);
			break;
		case '\\':
			fputs("\\\\", j->fp);
			break;
		case '\b':
			fputs("\\b", j->fp);
			break;
		case '\f':
			fputs("\\f", j->fp);
			break;
		case '\n':
			fputs("\\n", j->fp);
			break;
		case '\r':
			fputs("\\r", j->fp);
			break;
		case '\t':
			fputs("\\t", j->fp);
			break;
		default:
			if (*p < 0x20)
				fprintf(j->fp, "\\u%04x", *p);
			else
				fputc(*p, j->fp);
		}
	}
	fputc('"', j->fp);
}

void sf_json_init(struct sf_json *j, FILE *fp, bool pretty)
{
	memset(j, 0, sizeof(*j));
	j->fp = fp;
	j->pretty = pretty;
	j->level = 0;
	j->first[0] = true;
}

bool sf_json_ok(const struct sf_json *j)
{
	return j && !j->failed && j->level == 0;
}

void sf_json_object_begin(struct sf_json *j)
{
	if (!enter_value(j))
		return;
	fputc('{', j->fp);
	if (j->level + 1 >= SF_JSON_MAX_DEPTH) {
		fail(j);
		return;
	}
	j->level++;
	j->first[j->level] = true;
}

void sf_json_object_end(struct sf_json *j)
{
	if (j->level <= 0) {
		fail(j);
		return;
	}
	if (j->after_key) {
		fail(j);
		return;
	}
	if (j->pretty && !j->first[j->level])
		indent(j);
	j->level--;
	fputc('}', j->fp);
	j->after_key = false;
}

void sf_json_array_begin(struct sf_json *j)
{
	if (!enter_value(j))
		return;
	fputc('[', j->fp);
	if (j->level + 1 >= SF_JSON_MAX_DEPTH) {
		fail(j);
		return;
	}
	j->level++;
	j->first[j->level] = true;
}

void sf_json_array_end(struct sf_json *j)
{
	if (j->level <= 0) {
		fail(j);
		return;
	}
	if (j->after_key) {
		fail(j);
		return;
	}
	if (j->pretty && !j->first[j->level])
		indent(j);
	j->level--;
	fputc(']', j->fp);
	j->after_key = false;
}

void sf_json_key(struct sf_json *j, const char *key)
{
	if (j->failed || j->level <= 0 || j->after_key) {
		fail(j);
		return;
	}
	if (!j->first[j->level])
		fputc(',', j->fp);
	j->first[j->level] = false;
	indent(j);
	write_string(j, key);
	fputc(':', j->fp);
	if (j->pretty)
		fputc(' ', j->fp);
	j->after_key = true;
}

void sf_json_string(struct sf_json *j, const char *s)
{
	if (!enter_value(j))
		return;
	write_string(j, s);
}

void sf_json_uint(struct sf_json *j, uint64_t v)
{
	if (!enter_value(j))
		return;
	fprintf(j->fp, "%llu", (unsigned long long)v);
}

void sf_json_int(struct sf_json *j, int64_t v)
{
	if (!enter_value(j))
		return;
	fprintf(j->fp, "%lld", (long long)v);
}

void sf_json_bool(struct sf_json *j, bool v)
{
	if (!enter_value(j))
		return;
	fputs(v ? "true" : "false", j->fp);
}

void sf_json_null(struct sf_json *j)
{
	if (!enter_value(j))
		return;
	fputs("null", j->fp);
}

void sf_json_hex(struct sf_json *j, const uint8_t *data, size_t len)
{
	static const char hex[] = "0123456789abcdef";
	size_t i;

	if (!enter_value(j))
		return;
	fputc('"', j->fp);
	for (i = 0; i < len; i++) {
		fputc(hex[data[i] >> 4], j->fp);
		fputc(hex[data[i] & 0x0f], j->fp);
	}
	fputc('"', j->fp);
}

void sf_json_double(struct sf_json *j, double v, unsigned precision)
{
	if (!enter_value(j))
		return;
	if (!isfinite(v))
		fputs("null", j->fp);
	else
		fprintf(j->fp, "%.*f", (int)precision, v);
}

void sf_json_kv_string(struct sf_json *j, const char *key, const char *v)
{
	sf_json_key(j, key);
	sf_json_string(j, v);
}

void sf_json_kv_uint(struct sf_json *j, const char *key, uint64_t v)
{
	sf_json_key(j, key);
	sf_json_uint(j, v);
}

void sf_json_kv_int(struct sf_json *j, const char *key, int64_t v)
{
	sf_json_key(j, key);
	sf_json_int(j, v);
}

void sf_json_kv_bool(struct sf_json *j, const char *key, bool v)
{
	sf_json_key(j, key);
	sf_json_bool(j, v);
}

void sf_json_kv_null(struct sf_json *j, const char *key)
{
	sf_json_key(j, key);
	sf_json_null(j);
}

void sf_json_kv_hex(struct sf_json *j, const char *key, const uint8_t *data,
		    size_t len)
{
	sf_json_key(j, key);
	sf_json_hex(j, data, len);
}

void sf_json_kv_size(struct sf_json *j, const char *key, uint64_t bytes)
{
	sf_json_key(j, key);
	sf_json_uint(j, bytes);
}

void sf_json_raw(struct sf_json *j, const char *raw)
{
	if (!enter_value(j))
		return;
	if (!raw || !*raw) {
		fail(j);
		return;
	}
	fputs(raw, j->fp);
}
