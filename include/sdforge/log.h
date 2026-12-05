/*
 * Diagnostics logging. All logs go to stderr so stdout stays machine-readable.
 * SPDX-License-Identifier: GPL-2.0-only
 */
#ifndef SDFORGE_LOG_H
#define SDFORGE_LOG_H

#include "sdforge/sdforge.h"

enum sf_log_level {
	SF_LOG_QUIET = 0,
	SF_LOG_ERROR = 1,
	SF_LOG_WARN = 2,
	SF_LOG_INFO = 3,
	SF_LOG_DEBUG = 4,
};

void sf_log_init(enum sf_log_level level, bool color);
enum sf_log_level sf_log_level_get(void);
void sf_logf(enum sf_log_level level, const char *fmt, ...) SF_PRINTF(2, 3);

#define SF_LOGE(...) sf_logf(SF_LOG_ERROR, __VA_ARGS__)
#define SF_LOGW(...) sf_logf(SF_LOG_WARN, __VA_ARGS__)
#define SF_LOGI(...) sf_logf(SF_LOG_INFO, __VA_ARGS__)
#define SF_LOGD(...) sf_logf(SF_LOG_DEBUG, __VA_ARGS__)

#endif /* SDFORGE_LOG_H */
