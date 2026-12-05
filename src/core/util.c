/*
 * SPDX-License-Identifier: GPL-2.0-only
 */
#include "sdforge/util.h"

#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>
#include <unistd.h>

#include "sdforge/result.h"

int sf_parse_u64(const char *s, uint64_t *out)
{
	char *end = NULL;
	unsigned long long v;

	if (!s || !*s || !out)
		return SF_EINVAL;
	if (*s == '-' || *s == '+')
		return SF_EINVAL;
	errno = 0;
	v = strtoull(s, &end, 0);
	if (errno != 0 || end == s || !end || *end != '\0')
		return SF_EINVAL;
	*out = (uint64_t)v;
	return SF_OK;
}

int sf_parse_u32(const char *s, uint32_t *out)
{
	uint64_t v;
	int rc = sf_parse_u64(s, &v);

	if (rc != SF_OK)
		return rc;
	if (v > UINT32_MAX)
		return SF_ERANGE;
	*out = (uint32_t)v;
	return SF_OK;
}

int sf_parse_size(const char *s, uint64_t *out)
{
	char *end = NULL;
	unsigned long long v;
	uint64_t mult = 1;
	char suffix[8];
	size_t n;

	if (!s || !*s || !out || *s == '-' || *s == '+')
		return SF_EINVAL;
	errno = 0;
	v = strtoull(s, &end, 0);
	if (errno || end == s)
		return SF_EINVAL;
	if (*end) {
		sf_strlcpy(suffix, end, sizeof(suffix));
		for (char *p = suffix; *p; p++)
			*p = (char)tolower((unsigned char)*p);
		n = strlen(suffix);
		if (n >= 2 && suffix[n - 2] == 'i' && suffix[n - 1] == 'b')
			suffix[n - 2] = '\0';
		else if (n >= 1 && suffix[n - 1] == 'b')
			suffix[n - 1] = '\0';
		switch (suffix[0]) {
		case '\0':
			mult = 1;
			break;
		case 'k':
			mult = UINT64_C(1024);
			break;
		case 'm':
			mult = UINT64_C(1024) * 1024;
			break;
		case 'g':
			mult = UINT64_C(1024) * 1024 * 1024;
			break;
		case 't':
			mult = UINT64_C(1024) * 1024 * 1024 * 1024;
			break;
		default:
			return SF_EINVAL;
		}
		if (suffix[0] != '\0' && strlen(suffix) > 1)
			return SF_EINVAL;
	}
	if ((uint64_t)v > UINT64_MAX / mult)
		return SF_ERANGE;
	*out = (uint64_t)v * mult;
	return SF_OK;
}

int sf_parse_bool(const char *s, bool *out)
{
	if (!s || !out)
		return SF_EINVAL;
	if (sf_equals_ci(s, "1") || sf_equals_ci(s, "yes") ||
	    sf_equals_ci(s, "true") || sf_equals_ci(s, "on")) {
		*out = true;
		return SF_OK;
	}
	if (sf_equals_ci(s, "0") || sf_equals_ci(s, "no") ||
	    sf_equals_ci(s, "false") || sf_equals_ci(s, "off")) {
		*out = false;
		return SF_OK;
	}
	return SF_EINVAL;
}

uint64_t sf_now_us(void)
{
	struct timespec ts;

	if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0)
		return 0;
	return (uint64_t)ts.tv_sec * 1000000u + (uint64_t)ts.tv_nsec / 1000u;
}

void sf_sleep_ms(unsigned ms)
{
	struct timespec ts;
	struct timespec rem;

	if (ms == 0)
		return;
	ts.tv_sec = (time_t)(ms / 1000u);
	ts.tv_nsec = (long)(ms % 1000u) * 1000000L;
	while (nanosleep(&ts, &rem) != 0 && errno == EINTR)
		ts = rem;
}

int sf_read_text(const char *path, char *buf, size_t cap)
{
	int fd;
	ssize_t n;
	size_t used = 0;

	if (!path || !buf || cap < 2)
		return SF_EINVAL;
	fd = open(path, O_RDONLY | O_CLOEXEC);
	if (fd < 0)
		return errno == ENOENT ? SF_ENOENT : SF_EIO;
	for (;;) {
		if (used + 1 >= cap) {
			close(fd);
			buf[cap - 1] = '\0';
			return SF_ERANGE;
		}
		n = read(fd, buf + used, cap - 1 - used);
		if (n < 0) {
			if (errno == EINTR)
				continue;
			close(fd);
			buf[used] = '\0';
			return SF_EIO;
		}
		if (n == 0)
			break;
		used += (size_t)n;
	}
	close(fd);
	buf[used] = '\0';
	while (used > 0 &&
	       (buf[used - 1] == '\n' || buf[used - 1] == '\r' ||
		buf[used - 1] == ' ' || buf[used - 1] == '\t'))
		buf[--used] = '\0';
	return SF_OK;
}

int sf_read_u64(const char *path, uint64_t *out)
{
	char buf[128];
	int rc = sf_read_text(path, buf, sizeof(buf));

	if (rc != SF_OK)
		return rc;
	return sf_parse_u64(buf, out);
}

int sf_parse_hex(const char *s, uint8_t *out, size_t cap, size_t *len)
{
	size_t digits = 0;
	unsigned acc = 0;
	bool high = true;
	size_t count = 0;

	if (!s || !out || !len)
		return SF_EINVAL;
	if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X'))
		s += 2;
	for (; *s; s++) {
		unsigned char c = (unsigned char)*s;

		if (isspace(c))
			continue;
		if (!isxdigit(c))
			return SF_EINVAL;
		{
			unsigned v = (unsigned)(isdigit(c) ? c - '0'
							  : tolower(c) - 'a' + 10);
			if (high) {
				acc = v << 4;
				high = false;
			} else {
				if (count >= cap)
					return SF_ERANGE;
				out[count++] = (uint8_t)(acc | v);
				high = true;
			}
		}
		digits++;
	}
	if (!high)
		return SF_EINVAL;
	*len = count;
	return SF_OK;
}

int sf_read_hex(const char *path, uint8_t *out, size_t cap, size_t *len)
{
	char *buf;
	size_t bufsz = cap * 4 + 64;
	int rc;

	if (bufsz < 256)
		bufsz = 256;
	buf = malloc(bufsz);
	if (!buf)
		return SF_ENOMEM;
	rc = sf_read_text(path, buf, bufsz);
	if (rc == SF_OK)
		rc = sf_parse_hex(buf, out, cap, len);
	free(buf);
	return rc;
}

void sf_hex_encode(const uint8_t *data, size_t len, char *out, size_t outcap)
{
	static const char hex[] = "0123456789abcdef";
	size_t i;
	size_t max = outcap ? (outcap - 1) / 2 : 0;

	if (!out || outcap == 0)
		return;
	if (!data) {
		out[0] = '\0';
		return;
	}
	for (i = 0; i < len && i < max; i++) {
		out[i * 2] = hex[data[i] >> 4];
		out[i * 2 + 1] = hex[data[i] & 0x0f];
	}
	out[i * 2] = '\0';
}

void sf_hex_dump_stream(FILE *fp, const void *data, size_t len, uint64_t base,
			bool ascii)
{
	const uint8_t *p = data;
	size_t off;

	for (off = 0; off < len; off += 16) {
		size_t i;

		fprintf(fp, "%08llx  ",
			(unsigned long long)(base + (uint64_t)off));
		for (i = 0; i < 16; i++) {
			if (off + i < len)
				fprintf(fp, "%02x ", p[off + i]);
			else
				fputs("   ", fp);
			if (i == 7)
				fputc(' ', fp);
		}
		if (ascii) {
			fputc(' ', fp);
			fputc('|', fp);
			for (i = 0; i < 16 && off + i < len; i++) {
				unsigned char c = p[off + i];
				fputc(isprint(c) ? c : '.', fp);
			}
			fputc('|', fp);
		}
		fputc('\n', fp);
	}
}

void sf_hex_dump(FILE *fp, const void *data, size_t len, uint64_t base)
{
	sf_hex_dump_stream(fp, data, len, base, true);
}

const char *sf_basename(const char *path)
{
	const char *p;

	if (!path)
		return "";
	p = strrchr(path, '/');
	return p ? p + 1 : path;
}

int sf_path_join(char *dst, size_t cap, const char *a, const char *b)
{
	int n;

	if (!dst || cap == 0 || !a || !b)
		return SF_EINVAL;
	n = snprintf(dst, cap, "%s%s%s", a, (a[0] && a[strlen(a) - 1] == '/') ? "" : "/", b);
	if (n < 0 || (size_t)n >= cap)
		return SF_ERANGE;
	return SF_OK;
}

const char *sf_path_or_dash(const char *path)
{
	return (path && *path) ? path : "-";
}

bool sf_contains_ci(const char *haystack, const char *needle)
{
	size_t n;

	if (!haystack || !needle)
		return false;
	n = strlen(needle);
	if (n == 0)
		return true;
	for (; *haystack; haystack++)
		if (strncasecmp(haystack, needle, n) == 0)
			return true;
	return false;
}

bool sf_starts_ci(const char *s, const char *prefix)
{
	if (!s || !prefix)
		return false;
	return strncasecmp(s, prefix, strlen(prefix)) == 0;
}

bool sf_equals_ci(const char *a, const char *b)
{
	if (!a || !b)
		return false;
	return strcasecmp(a, b) == 0;
}

void sf_trim(char *s)
{
	char *start;
	size_t len;

	if (!s)
		return;
	start = s;
	while (*start && isspace((unsigned char)*start))
		start++;
	if (start != s)
		memmove(s, start, strlen(start) + 1);
	len = strlen(s);
	while (len > 0 && isspace((unsigned char)s[len - 1]))
		s[--len] = '\0';
}

void sf_strlcpy(char *dst, const char *src, size_t cap)
{
	size_t n;

	if (!dst || cap == 0)
		return;
	if (!src) {
		dst[0] = '\0';
		return;
	}
	n = strlen(src);
	if (n >= cap)
		n = cap - 1;
	memcpy(dst, src, n);
	dst[n] = '\0';
}

const char *sf_yes_no(bool value)
{
	return value ? "yes" : "no";
}

const char *sf_or_unknown(const char *s)
{
	return (s && *s) ? s : "unknown";
}

const char *sf_size_human(uint64_t bytes, char *buf, size_t cap)
{
	static const char *units[] = { "B", "KiB", "MiB", "GiB", "TiB", "PiB" };
	double v = (double)bytes;
	size_t u = 0;

	while (v >= 1024.0 && u + 1 < SF_ARRAY_SIZE(units)) {
		v /= 1024.0;
		u++;
	}
	if (u == 0)
		snprintf(buf, cap, "%llu B", (unsigned long long)bytes);
	else if (v < 10.0)
		snprintf(buf, cap, "%.2f %s", v, units[u]);
	else if (v < 100.0)
		snprintf(buf, cap, "%.1f %s", v, units[u]);
	else
		snprintf(buf, cap, "%.0f %s", v, units[u]);
	return buf;
}

void sf_wallclock_iso(char *buf, size_t cap)
{
	struct timespec ts;
	struct tm tm;
	char base[32];

	if (clock_gettime(CLOCK_REALTIME, &ts) != 0 ||
	    !localtime_r(&ts.tv_sec, &tm)) {
		sf_strlcpy(buf, "unknown", cap);
		return;
	}
	strftime(base, sizeof(base), "%Y-%m-%dT%H:%M:%S", &tm);
	snprintf(buf, cap, "%s.%03ld%+03ld:%02ld", base,
		 ts.tv_nsec / 1000000L, tm.tm_gmtoff / 3600L,
		 labs(tm.tm_gmtoff % 3600L) / 60L);
}
