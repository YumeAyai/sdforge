/*
 * SPDX-License-Identifier: GPL-2.0-only
 */
#include "sdforge/result.h"

#include <stdarg.h>
#include <stdio.h>

const char *sf_strerror(int code)
{
	switch (code) {
	case SF_OK:
		return "success";
	case SF_EINVAL:
		return "invalid argument";
	case SF_EIO:
		return "I/O error";
	case SF_ENOTSUP:
		return "not supported";
	case SF_EPERM:
		return "permission denied";
	case SF_ETIMEDOUT:
		return "timeout";
	case SF_ECRC:
		return "CRC mismatch";
	case SF_ENODEV:
		return "no such device";
	case SF_ERANGE:
		return "out of range";
	case SF_EBUSY:
		return "busy";
	case SF_ECANCELED:
		return "cancelled";
	case SF_ENOMEM:
		return "out of memory";
	case SF_ENOENT:
		return "not found";
	default:
		return "unknown error";
	}
}

void sf_set_error(char *buf, size_t len, const char *fmt, ...)
{
	va_list ap;

	if (!buf || len == 0)
		return;
	va_start(ap, fmt);
	vsnprintf(buf, len, fmt, ap);
	va_end(ap);
}
