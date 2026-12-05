/*
 * JSONL protocol trace. One record per command plus session/event records.
 * SPDX-License-Identifier: GPL-2.0-only
 */
#ifndef SDFORGE_TRACE_H
#define SDFORGE_TRACE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "sdforge/sdforge.h"

struct sf_trace;
struct sf_cmd;
struct sf_response;

/* Open a trace file (append). transport_name may be NULL. */
struct sf_trace *sf_trace_open(const char *path, const char *transport_name,
			       char *err, size_t errlen);
void sf_trace_close(struct sf_trace *trace);
bool sf_trace_enabled(const struct sf_trace *trace);

void sf_trace_command(struct sf_trace *trace, const struct sf_cmd *cmd,
		      const struct sf_response *resp, const uint8_t *data,
		      size_t data_len);
void sf_trace_event(struct sf_trace *trace, const char *type,
		    const char *fmt, ...) SF_PRINTF(3, 4);

#endif /* SDFORGE_TRACE_H */
