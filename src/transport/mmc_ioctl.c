/*
 * Native MMC command backend using MMC_IOC_CMD / MMC_IOC_MULTI_CMD.
 *
 * This mirrors the interface used by mmc-utils. Data writes are refused at
 * this layer; command-level policy lives in the CLI and protocol modules.
 *
 * SPDX-License-Identifier: GPL-2.0-only
 */
#include "sdforge/transport.h"

#include <errno.h>
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

#include <linux/mmc/ioctl.h>

#include "sdforge/json.h"
#include "sdforge/result.h"
#include "sdforge/util.h"

/*
 * These response-type flags are part of the MMC ioctl ABI (the values are
 * stable and used by mmc-utils), but the UAPI header only declares the
 * ioctl structures. Define the values here instead of pulling in a kernel
 * internal header.
 */
#define MMC_RSP_PRESENT (1u << 0)
#define MMC_RSP_136 (1u << 1)
#define MMC_RSP_CRC (1u << 2)
#define MMC_RSP_BUSY (1u << 3)
#define MMC_RSP_OPCODE (1u << 4)
#define MMC_CMD_ADTC (1u << 5)
#define MMC_RSP_R1 (MMC_RSP_PRESENT | MMC_RSP_CRC | MMC_RSP_OPCODE)
#define MMC_RSP_R1B (MMC_RSP_R1 | MMC_RSP_BUSY)
#define MMC_RSP_R2 (MMC_RSP_PRESENT | MMC_RSP_136 | MMC_RSP_CRC)
#define MMC_RSP_R3 (MMC_RSP_PRESENT)
#define MMC_RSP_R4 (MMC_RSP_PRESENT)
#define MMC_RSP_R5 (MMC_RSP_PRESENT | MMC_RSP_CRC | MMC_RSP_OPCODE)
#define MMC_RSP_R6 (MMC_RSP_PRESENT | MMC_RSP_CRC | MMC_RSP_OPCODE)
#define MMC_RSP_R7 (MMC_RSP_PRESENT | MMC_RSP_CRC | MMC_RSP_OPCODE)

struct mmc_priv {
	int fd;
	char path[PATH_MAX];
	uint16_t rca;
};

static unsigned resp_flags(enum sf_resp_type type)
{
	switch (type) {
	case SF_RESP_NONE:
		return 0;
	case SF_RESP_R1:
		return MMC_RSP_R1;
	case SF_RESP_R1B:
		return MMC_RSP_R1B;
	case SF_RESP_R2:
		return MMC_RSP_R2;
	case SF_RESP_R3:
		return MMC_RSP_R3;
	case SF_RESP_R4:
		return MMC_RSP_R4;
	case SF_RESP_R5:
		return MMC_RSP_R5;
	case SF_RESP_R6:
		return MMC_RSP_R6;
	case SF_RESP_R7:
		return MMC_RSP_R7;
	default:
		return MMC_RSP_R1;
	}
}

static void fill_extra(struct sf_response *resp, uint32_t value)
{
	resp->extra[0] = (uint8_t)(value >> 24);
	resp->extra[1] = (uint8_t)(value >> 16);
	resp->extra[2] = (uint8_t)(value >> 8);
	resp->extra[3] = (uint8_t)value;
	memcpy(resp->raw, resp->extra, 4);
}

static int mmc_exec(struct sf_transport *t, const struct sf_cmd *cmd,
		    struct sf_response *resp)
{
	struct mmc_priv *p = t->priv;
	struct mmc_ioc_cmd ic;
	uint64_t started = sf_now_us();
	int rc;

	if (cmd->dir == SF_DATA_WRITE) {
		sf_set_error(t->error, sizeof(t->error),
			     "data writes are not implemented");
		resp->error = SF_EPERM;
		return SF_EPERM;
	}
	memset(&ic, 0, sizeof(ic));
	ic.opcode = cmd->index;
	ic.arg = cmd->arg;
	ic.flags = resp_flags(cmd->resp);
	ic.write_flag = 0;
	ic.is_acmd = cmd->app ? 1 : 0;
	if (cmd->dir == SF_DATA_READ) {
		if (!cmd->data || cmd->block_size == 0 ||
		    cmd->block_count == 0 ||
		    cmd->block_size * cmd->block_count > MMC_IOC_MAX_BYTES) {
			resp->error = SF_EINVAL;
			return SF_EINVAL;
		}
		ic.flags |= MMC_CMD_ADTC;
		ic.blksz = (unsigned int)cmd->block_size;
		ic.blocks = (unsigned int)cmd->block_count;
		mmc_ioc_cmd_set_data(ic, cmd->data);
	}
	if (cmd->timeout_ms)
		ic.cmd_timeout_ms = cmd->timeout_ms;
	rc = ioctl(p->fd, MMC_IOC_CMD, &ic);
	resp->elapsed_us = (unsigned)(sf_now_us() - started);
	if (rc < 0) {
		resp->error = (errno == EINVAL) ? SF_ENOTSUP : SF_EIO;
		if (errno == EACCES || errno == EPERM)
			resp->error = SF_EPERM;
		if (errno == ETIMEDOUT)
			resp->error = SF_ETIMEDOUT;
		sf_set_error(t->error, sizeof(t->error),
			     "MMC_IOC_CMD CMD%u on %s: %s", cmd->index,
			     p->path, strerror(errno));
		return resp->error;
	}
	resp->r1 = ic.response[0];
	resp->illegal_command = (resp->r1 & (1u << 22)) != 0;
	if (cmd->resp == SF_RESP_R2) {
		size_t i;

		for (i = 0; i < 4; i++) {
			resp->raw[i * 4 + 0] = (uint8_t)(ic.response[i] >> 24);
			resp->raw[i * 4 + 1] = (uint8_t)(ic.response[i] >> 16);
			resp->raw[i * 4 + 2] = (uint8_t)(ic.response[i] >> 8);
			resp->raw[i * 4 + 3] = (uint8_t)ic.response[i];
		}
	} else if (cmd->resp == SF_RESP_R3 || cmd->resp == SF_RESP_R7) {
		fill_extra(resp, ic.response[0]);
	}
	resp->crc_ok = true;
	return SF_OK;
}

static int mmc_read_blocks(struct sf_transport *t, uint64_t lba, void *buf,
			   size_t count, size_t block_size)
{
	struct mmc_priv *p = t->priv;
	off_t offset;
	size_t total;

	if (block_size == 0 || count == 0 || count > SIZE_MAX / block_size)
		return SF_EINVAL;
	total = count * block_size;
	offset = (off_t)(lba * block_size);
	while (total > 0) {
		ssize_t n = pread(p->fd, buf, total, offset);

		if (n < 0) {
			if (errno == EINTR)
				continue;
			sf_set_error(t->error, sizeof(t->error),
				     "pread(%s): %s", p->path, strerror(errno));
			return SF_EIO;
		}
		if (n == 0)
			return SF_EIO;
		buf = (uint8_t *)buf + n;
		offset += n;
		total -= (size_t)n;
	}
	return SF_OK;
}

static int mmc_describe(struct sf_transport *t, struct sf_json *json)
{
	struct mmc_priv *p = t->priv;

	sf_json_kv_string(json, "device", p->path);
	sf_json_kv_uint(json, "rca", p->rca);
	sf_json_kv_string(json, "interface", "MMC_IOC_CMD");
	return SF_OK;
}

static void mmc_close(struct sf_transport *t)
{
	struct mmc_priv *p = t->priv;

	if (p) {
		if (p->fd >= 0)
			close(p->fd);
		free(p);
	}
}

static const struct sf_transport_ops mmc_ops = {
	.name = "mmc_ioctl",
	.caps = SF_TR_CAP_EXEC | SF_TR_CAP_BLOCK_READ | SF_TR_CAP_RAW_IOCTL,
	.exec = mmc_exec,
	.read_blocks = mmc_read_blocks,
	.describe = mmc_describe,
	.close = mmc_close,
};

int sf_transport_open_mmc_ioctl(struct sf_transport **out, const char *blockdev,
				uint16_t rca, char *err, size_t errlen)
{
	struct sf_transport *t;
	struct mmc_priv *p;
	int fd;

	if (!out || !blockdev) {
		sf_set_error(err, errlen, "missing block device");
		return SF_EINVAL;
	}
	fd = open(blockdev, O_RDWR | O_CLOEXEC);
	if (fd < 0)
		fd = open(blockdev, O_RDONLY | O_CLOEXEC);
	if (fd < 0) {
		sf_set_error(err, errlen, "cannot open %s: %s\n"
			     "MMC_IOC_CMD needs a whole-device node and "
			     "CAP_SYS_RAWIO.", blockdev, strerror(errno));
		return (errno == EACCES || errno == EPERM) ? SF_EPERM : SF_EIO;
	}
	t = calloc(1, sizeof(*t));
	p = calloc(1, sizeof(*p));
	if (!t || !p) {
		close(fd);
		free(t);
		free(p);
		sf_set_error(err, errlen, "out of memory");
		return SF_ENOMEM;
	}
	p->fd = fd;
	p->rca = rca;
	sf_strlcpy(p->path, blockdev, sizeof(p->path));
	t->ops = &mmc_ops;
	t->kind = SF_TRANSPORT_MMC_IOCTL;
	t->priv = p;
	sf_strlcpy(t->name, "mmc_ioctl", sizeof(t->name));
	*out = t;
	return SF_OK;
}
