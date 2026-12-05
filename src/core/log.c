/*
 * SPDX-License-Identifier: GPL-2.0-only
 */
#include "sdforge/log.h"

#include <stdarg.h>
#include <stdio.h>
#include <unistd.h>

static enum sf_log_level g_level = SF_LOG_WARN;
static bool g_color;

void sf_log_init(enum sf_log_level level, bool color)
{
	g_level = level;
	g_color = color && isatty(STDERR_FILENO);
}

enum sf_log_level sf_log_level_get(void)
{
	return g_level;
}

static const char *level_name(enum sf_log_level level)
{
	switch (level) {
	case SF_LOG_ERROR:
		return "error";
	case SF_LOG_WARN:
		return "warning";
	case SF_LOG_INFO:
		return "info";
	case SF_LOG_DEBUG:
		return "debug";
	default:
		return "";
	}
}

static const char *level_color(enum sf_log_level level)
{
	switch (level) {
	case SF_LOG_ERROR:
		return "\033[31m";
	case SF_LOG_WARN:
		return "\033[33m";
	case SF_LOG_DEBUG:
		return "\033[2m";
	default:
		return "";
	}
}

void sf_logf(enum sf_log_level level, const char *fmt, ...)
{
	va_list ap;

	if (level == SF_LOG_QUIET || level > g_level)
		return;

	flockfile(stderr);
	if (g_color && level_color(level)[0])
		fputs(level_color(level), stderr);
	fprintf(stderr, "sdforge: %s: ", level_name(level));
	if (g_color && level_color(level)[0])
		fputs("\033[0m", stderr);
	va_start(ap, fmt);
	vfprintf(stderr, fmt, ap);
	va_end(ap);
	fputc('\n', stderr);
	funlockfile(stderr);
}
