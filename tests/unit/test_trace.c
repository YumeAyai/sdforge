/* SPDX-License-Identifier: GPL-2.0-only */
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

#include "test.h"

#include "sdforge/json.h"
#include "sdforge/trace.h"
#include "sdforge/transport.h"

void test_trace(void)
{
	char path[] = "/tmp/sdforge-trace-XXXXXX";
	int fd = mkstemp(path);
	struct sf_trace *t;
	struct sf_cmd cmd;
	struct sf_response resp;
	char line[2048];
	FILE *fp;
	int lines = 0;
	bool saw_command = false;

	TEST_ASSERT(fd >= 0);
	close(fd);
	t = sf_trace_open(path, "fake", NULL, 0);
	TEST_ASSERT(t != NULL);
	memset(&cmd, 0, sizeof(cmd));
	cmd.index = 17;
	cmd.arg = 0x1234;
	cmd.resp = SF_RESP_R1;
	memset(&resp, 0, sizeof(resp));
	resp.r1 = 0;
	resp.crc_ok = true;
	sf_trace_command(t, &cmd, &resp, (const uint8_t *)"abc", 3);
	sf_trace_event(t, "note", "hello %s", "world");
	sf_trace_close(t);

	fp = fopen(path, "r");
	TEST_ASSERT(fp != NULL);
	while (fgets(line, sizeof(line), fp)) {
		lines++;
		if (strstr(line, "\"event\":\"command\"")) {
			saw_command = true;
			TEST_ASSERT(strstr(line, "\"cmd\":\"READ_SINGLE_BLOCK\""));
			TEST_ASSERT(strstr(line, "\"arg\":\"0x00001234\""));
			TEST_ASSERT(strstr(line, "\"data\":\"616263\""));
		}
	}
	fclose(fp);
	unlink(path);
	TEST_EQ_INT(lines, 4); /* start, command, event, end */
	TEST_ASSERT(saw_command);
}
