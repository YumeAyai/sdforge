/*
 * Error codes shared by all SDForge modules.
 * SPDX-License-Identifier: GPL-2.0-only
 */
#ifndef SDFORGE_RESULT_H
#define SDFORGE_RESULT_H

#include "sdforge/sdforge.h"

enum sf_result {
	SF_OK = 0,
	SF_EINVAL = -1,
	SF_EIO = -2,
	SF_ENOTSUP = -3,
	SF_EPERM = -4,
	SF_ETIMEDOUT = -5,
	SF_ECRC = -6,
	SF_ENODEV = -7,
	SF_ERANGE = -8,
	SF_EBUSY = -9,
	SF_ECANCELED = -10,
	SF_ENOMEM = -11,
	SF_ENOENT = -12,
};

/* Human-readable name for a negative SF_* code. */
const char *sf_strerror(int code);

/* printf-style error buffer helper; always NUL-terminates when len > 0. */
void sf_set_error(char *buf, size_t len, const char *fmt, ...)
	SF_PRINTF(3, 4);

#endif /* SDFORGE_RESULT_H */
