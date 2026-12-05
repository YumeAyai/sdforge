/*
 * SDForge - SD/MMC inspection, diagnostics and protocol exploration.
 * SPDX-License-Identifier: GPL-2.0-only
 */
#ifndef SDFORGE_SDFORGE_H
#define SDFORGE_SDFORGE_H

#include <limits.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifndef PATH_MAX
#define PATH_MAX 4096
#endif

#define SF_VERSION "0.5.0"
#define SF_SCHEMA_VERSION 1

#define SF_ARRAY_SIZE(a) (sizeof(a) / sizeof((a)[0]))

#if defined(__GNUC__) || defined(__clang__)
#define SF_PRINTF(fmt_idx, arg_idx) __attribute__((format(printf, fmt_idx, arg_idx)))
#define SF_NONNULL(...) __attribute__((nonnull(__VA_ARGS__)))
#define SF_WARN_UNUSED __attribute__((warn_unused_result))
#define SF_UNUSED(x) ((void)(x))
#else
#define SF_PRINTF(fmt_idx, arg_idx)
#define SF_NONNULL(...)
#define SF_WARN_UNUSED
#define SF_UNUSED(x) ((void)(x))
#endif

#define SF_ERRLEN 256

#endif /* SDFORGE_SDFORGE_H */
