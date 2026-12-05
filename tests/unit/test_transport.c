/* SPDX-License-Identifier: GPL-2.0-only */
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

#include "test.h"

#include "sdforge/json.h"
#include "sdforge/result.h"
#include "sdforge/transport.h"

void test_transport(void)
{
	char path[] = "/tmp/sdforge-block-XXXXXX";
	int fd = mkstemp(path);
	struct sf_transport *t = NULL;
	uint8_t pattern[1024];
	uint8_t out[1024];
	char err[256];
	struct sf_json j;
	FILE *fp;
	char buf[512];
	size_t n;

	TEST_ASSERT(fd >= 0);
	for (size_t i = 0; i < sizeof(pattern); i++)
		pattern[i] = (uint8_t)(i & 0xff);
	TEST_ASSERT(write(fd, pattern, sizeof(pattern)) ==
		    (ssize_t)sizeof(pattern));
	close(fd);

	TEST_ASSERT(sf_transport_open_block(&t, path, false, err, sizeof(err)) ==
		    SF_OK);
	TEST_ASSERT(t != NULL);
	TEST_ASSERT(sf_transport_caps(t) & SF_TR_CAP_BLOCK_READ);
	TEST_ASSERT(!sf_transport_is_spi(t));
	TEST_ASSERT(sf_transport_read_blocks(t, 0, out, 2, 512) == SF_OK);
	TEST_ASSERT(memcmp(out, pattern, sizeof(pattern)) == 0);
	TEST_ASSERT(sf_transport_read_blocks(t, 1, out, 1, 512) == SF_OK);
	TEST_ASSERT(memcmp(out, pattern + 512, 512) == 0);

	fp = tmpfile();
	TEST_ASSERT(fp != NULL);
	sf_json_init(&j, fp, false);
	sf_transport_describe(t, &j);
	TEST_ASSERT(sf_json_ok(&j));
	fflush(fp);
	rewind(fp);
	n = fread(buf, 1, sizeof(buf) - 1, fp);
	buf[n] = '\0';
	fclose(fp);
	TEST_ASSERT(strstr(buf, "\"kind\":\"block\""));
	TEST_ASSERT(strstr(buf, "\"direct_io\":false"));
	sf_transport_close(t);

	TEST_ASSERT(sf_transport_open_sysfs(&t, "/sys", err, sizeof(err)) ==
		    SF_OK);
	TEST_ASSERT(sf_transport_caps(t) == SF_TR_CAP_SYSFS);
	TEST_ASSERT(sf_transport_read_blocks(t, 0, out, 1, 512) ==
		    SF_ENOTSUP);
	sf_transport_close(t);
	unlink(path);
}
