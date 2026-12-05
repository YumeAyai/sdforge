/*
 * SPDX-License-Identifier: GPL-2.0-only
 */
#include "sdforge/trace.h"

#include <errno.h>
#include <stdlib.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include "sdforge/json.h"
#include "sdforge/protocol.h"
#include "sdforge/result.h"
#include "sdforge/util.h"

struct sf_trace {
	FILE *fp;
	char path[PATH_MAX];
	char transport[64];
	uint64_t commands;
	uint64_t errors;
	uint64_t started_us;
	bool broken;
};

static void write_header(struct sf_trace *t)
{
	struct sf_json j;
	char now[64];

	sf_wallclock_iso(now, sizeof(now));
	sf_json_init(&j, t->fp, false);
	sf_json_object_begin(&j);
	sf_json_kv_string(&j, "event", "session_start");
	sf_json_kv_string(&j, "tool", "sdforge");
	sf_json_kv_string(&j, "version", SF_VERSION);
	sf_json_kv_uint(&j, "schema", SF_SCHEMA_VERSION);
	sf_json_kv_string(&j, "wall_time", now);
	sf_json_kv_int(&j, "pid", (int64_t)getpid());
	sf_json_kv_string(&j, "transport", t->transport);
	sf_json_object_end(&j);
	fputc('\n', t->fp);
	fflush(t->fp);
	if (!sf_json_ok(&j))
		t->broken = true;
}

struct sf_trace *sf_trace_open(const char *path, const char *transport_name,
			       char *err, size_t errlen)
{
	struct sf_trace *t;

	if (!path || !*path) {
		sf_set_error(err, errlen, "empty trace path");
		return NULL;
	}
	t = calloc(1, sizeof(*t));
	if (!t) {
		sf_set_error(err, errlen, "out of memory");
		return NULL;
	}
	t->fp = fopen(path, "a");
	if (!t->fp) {
		sf_set_error(err, errlen, "cannot open trace %s: %s", path,
			     strerror(errno));
		free(t);
		return NULL;
	}
	sf_strlcpy(t->path, path, sizeof(t->path));
	sf_strlcpy(t->transport,
		   transport_name && *transport_name ? transport_name : "-",
		   sizeof(t->transport));
	t->started_us = sf_now_us();
	write_header(t);
	return t;
}

void sf_trace_close(struct sf_trace *t)
{
	struct sf_json j;
	char now[64];

	if (!t)
		return;
	if (t->fp) {
		sf_wallclock_iso(now, sizeof(now));
		sf_json_init(&j, t->fp, false);
		sf_json_object_begin(&j);
		sf_json_kv_string(&j, "event", "session_end");
		sf_json_kv_string(&j, "wall_time", now);
		sf_json_kv_uint(&j, "commands", t->commands);
		sf_json_kv_uint(&j, "command_errors", t->errors);
		sf_json_kv_uint(&j, "elapsed_us",
				sf_now_us() - t->started_us);
		sf_json_object_end(&j);
		fputc('\n', t->fp);
		fclose(t->fp);
	}
	free(t);
}

bool sf_trace_enabled(const struct sf_trace *t)
{
	return t && t->fp && !t->broken;
}

void sf_trace_command(struct sf_trace *t, const struct sf_cmd *cmd,
		      const struct sf_response *resp, const uint8_t *data,
		      size_t data_len)
{
	struct sf_json j;
	char arg[16];
	char r1[16];

	if (!sf_trace_enabled(t))
		return;
	t->commands++;
	if (!resp || resp->error != SF_OK || resp->timeout || resp->crc_ok == false)
		t->errors++;
	snprintf(arg, sizeof(arg), "0x%08x", cmd->arg);
	snprintf(r1, sizeof(r1), "0x%08x", resp ? resp->r1 : 0);
	sf_json_init(&j, t->fp, false);
	sf_json_object_begin(&j);
	sf_json_kv_string(&j, "event", "command");
	sf_json_kv_uint(&j, "t_us", sf_now_us() - t->started_us);
	sf_json_kv_string(&j, "cmd", sf_cmd_name(cmd->index, cmd->app));
	sf_json_kv_uint(&j, "index", cmd->index);
	sf_json_kv_bool(&j, "app", cmd->app);
	sf_json_kv_string(&j, "arg", arg);
	sf_json_kv_string(&j, "r1", r1);
	if (resp) {
		sf_json_kv_hex(&j, "response", resp->raw,
			       cmd->resp == SF_RESP_R2 ? 16 : 4);
		sf_json_kv_bool(&j, "crc_ok", resp->crc_ok);
		sf_json_kv_bool(&j, "timeout", resp->timeout);
		sf_json_kv_bool(&j, "illegal_command", resp->illegal_command);
		sf_json_kv_uint(&j, "elapsed_us", resp->elapsed_us);
		sf_json_kv_uint(&j, "retries", resp->retries);
		if (resp->error != SF_OK)
			sf_json_kv_string(&j, "error",
					  sf_strerror(resp->error));
		else
			sf_json_kv_null(&j, "error");
	}
	if (data && data_len)
		sf_json_kv_hex(&j, "data", data, data_len);
	sf_json_object_end(&j);
	fputc('\n', t->fp);
	fflush(t->fp);
	if (!sf_json_ok(&j))
		t->broken = true;
}

void sf_trace_event(struct sf_trace *t, const char *type, const char *fmt, ...)
{
	struct sf_json j;
	va_list ap;
	char detail[512];

	if (!sf_trace_enabled(t))
		return;
	detail[0] = '\0';
	if (fmt) {
		va_start(ap, fmt);
		vsnprintf(detail, sizeof(detail), fmt, ap);
		va_end(ap);
	}
	sf_json_init(&j, t->fp, false);
	sf_json_object_begin(&j);
	sf_json_kv_string(&j, "event", type ? type : "event");
	sf_json_kv_uint(&j, "t_us", sf_now_us() - t->started_us);
	if (detail[0])
		sf_json_kv_string(&j, "detail", detail);
	sf_json_object_end(&j);
	fputc('\n', t->fp);
	fflush(t->fp);
	if (!sf_json_ok(&j))
		t->broken = true;
}
