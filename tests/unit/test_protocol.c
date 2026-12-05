/* SPDX-License-Identifier: GPL-2.0-only */
#include <string.h>

#include "test.h"

#include "sdforge/crc.h"
#include "sdforge/protocol.h"
#include "sdforge/result.h"
#include "sdforge/spi.h"

struct fake_card {
	bool cs;
	uint8_t cmd[6];
	size_t cmd_len;
	uint8_t out[600];
	size_t out_len;
	size_t out_pos;
	bool app;
	bool frame_crc_ok;
	bool corrupt_crc;
	uint8_t block[512];
};

static void fake_prepare(struct fake_card *f)
{
	uint8_t index = (uint8_t)(f->cmd[0] & 0x3f);
	f->frame_crc_ok = (((sf_crc7(f->cmd, 5) << 1) | 1) == f->cmd[5]);
	f->out_len = 0;
	f->out_pos = 0;
	switch (index) {
	case 0:
		f->out[f->out_len++] = 0x01;
		break;
	case 8:
		f->out[f->out_len++] = 0x01;
		f->out[f->out_len++] = 0x00;
		f->out[f->out_len++] = 0x00;
		f->out[f->out_len++] = 0x01;
		f->out[f->out_len++] = 0xaa;
		break;
	case 55:
		f->out[f->out_len++] = 0x00;
		f->app = true;
		break;
	case 41:
		f->out[f->out_len++] = 0x00;
		break;
	case 58:
		f->out[f->out_len++] = 0x00;
		f->out[f->out_len++] = 0x40; /* CCS */
		f->out[f->out_len++] = 0xff;
		f->out[f->out_len++] = 0x80;
		f->out[f->out_len++] = 0x00;
		break;
	case 9:
	case 10:
		f->out[f->out_len++] = 0x00;
		for (int i = 0; i < 16; i++)
			f->out[f->out_len++] = (uint8_t)(0x10 + i);
		break;
	case 13:
		f->out[f->out_len++] = 0x00;
		f->out[f->out_len++] = 0x00;
		break;
	case 17: {
		uint16_t crc;

		f->out[f->out_len++] = 0x00;
		f->out[f->out_len++] = 0xfe;
		memcpy(f->out + f->out_len, f->block, sizeof(f->block));
		f->out_len += sizeof(f->block);
		crc = sf_crc16(f->block, sizeof(f->block));
		if (f->corrupt_crc)
			crc ^= 0x0001;
		f->out[f->out_len++] = (uint8_t)(crc >> 8);
		f->out[f->out_len++] = (uint8_t)crc;
		break;
	}
	default:
		f->out[f->out_len++] = 0x05; /* illegal command */
		break;
	}
}

static int fake_xfer(void *ctx, uint8_t *buf, size_t len)
{
	struct fake_card *f = ctx;

	for (size_t i = 0; i < len; i++) {
		if (!f->cs) {
			buf[i] = 0xff;
			continue;
		}
		if (f->out_pos < f->out_len) {
			buf[i] = f->out[f->out_pos++];
			continue;
		}
		f->cmd[f->cmd_len++] = buf[i];
		buf[i] = 0xff;
		if (f->cmd_len == 6) {
			f->cmd_len = 0;
			fake_prepare(f);
		}
	}
	return 0;
}

static int fake_cs(void *ctx, bool asserted)
{
	struct fake_card *f = ctx;

	f->cs = asserted;
	if (asserted) {
		f->cmd_len = 0;
		f->out_len = 0;
		f->out_pos = 0;
	}
	return 0;
}

void test_protocol(void)
{
	struct fake_card f;
	struct sf_spi_io io;
	struct sf_cmd cmd;
	struct sf_response resp;
	uint8_t block[512];

	memset(&f, 0, sizeof(f));
	for (size_t i = 0; i < sizeof(f.block); i++)
		f.block[i] = (uint8_t)(i & 0xff);
	io.ctx = &f;
	io.xfer = fake_xfer;
	io.cs = fake_cs;

	memset(&cmd, 0, sizeof(cmd));
	cmd.index = 0;
	cmd.resp = SF_RESP_R1;
	cmd.timeout_ms = 100;
	TEST_ASSERT(sf_spi_command(&io, &cmd, &resp) == 0);
	TEST_EQ_U64(resp.r1, 1);
	TEST_ASSERT(f.frame_crc_ok);

	cmd.index = 8;
	cmd.arg = 0x1aa;
	cmd.resp = SF_RESP_R7;
	TEST_ASSERT(sf_spi_command(&io, &cmd, &resp) == 0);
	TEST_EQ_U64(resp.r1, 1);
	TEST_EQ_U64(resp.extra[2], 1);
	TEST_EQ_U64(resp.extra[3], 0xaa);

	cmd.index = 13;
	cmd.arg = 0;
	cmd.resp = SF_RESP_R2;
	cmd.dir = SF_DATA_NONE;
	cmd.data = NULL;
	TEST_ASSERT(sf_spi_command(&io, &cmd, &resp) == 0);
	TEST_EQ_U64(resp.r1, 0);
	TEST_EQ_U64(resp.raw[0], 0);

	cmd.index = 17;
	cmd.arg = 0;
	cmd.resp = SF_RESP_R1;
	cmd.dir = SF_DATA_READ;
	cmd.block_size = 512;
	cmd.block_count = 1;
	cmd.data = block;
	TEST_ASSERT(sf_spi_command(&io, &cmd, &resp) == 0);
	TEST_ASSERT(resp.crc_ok);
	TEST_EQ_U64(block[0], 0);
	TEST_EQ_U64(block[511], 0xff);

	/* Corrupt data CRC must be reported. */
	memset(&f, 0, sizeof(f));
	f.corrupt_crc = true;
	for (size_t i = 0; i < sizeof(f.block); i++)
		f.block[i] = (uint8_t)i;
	io.ctx = &f;
	cmd.index = 17;
	cmd.data = block;
	TEST_ASSERT(sf_spi_command(&io, &cmd, &resp) == SF_ECRC);
	TEST_ASSERT(!resp.crc_ok && resp.error == SF_ECRC);

	{
		struct sf_r1_status st;

		sf_r1_decode(0x00000900u, &st);
		TEST_EQ_U64(st.state, 4);
		TEST_ASSERT(st.ready_for_data);
		TEST_ASSERT(!st.error);
		sf_r1_decode(0x00800000u, &st);
		TEST_ASSERT(st.error);
	}

	TEST_ASSERT(sf_cmd_lookup(56, false) != NULL);
	TEST_ASSERT(sf_cmd_lookup(41, true) != NULL);
	TEST_EQ_STR(sf_cmd_name(56, false), "GEN_CMD");
	TEST_ASSERT(sf_cmd_lookup(56, false)->risk == SF_CMD_RISK_VENDOR);
	TEST_ASSERT(sf_cmd_lookup(17, false)->risk == SF_CMD_RISK_SAFE);
}
