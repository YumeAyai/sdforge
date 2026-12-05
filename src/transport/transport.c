/*
 * Common transport dispatch and block-device backend.
 * SPDX-License-Identifier: GPL-2.0-only
 */
#include "sdforge/transport.h"

#include <errno.h>
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "sdforge/json.h"
#include "sdforge/log.h"
#include "sdforge/protocol.h"
#include "sdforge/result.h"
#include "sdforge/trace.h"
#include "sdforge/util.h"

/* ------------------------------------------------------------------ */
/* Block device backend                                               */
/* ------------------------------------------------------------------ */

struct block_priv {
	int fd;
	char path[PATH_MAX];
	bool direct;
};

static int block_exec(struct sf_transport *t, const struct sf_cmd *cmd,
		      struct sf_response *resp)
{
	SF_UNUSED(t);
	SF_UNUSED(cmd);
	SF_UNUSED(resp);
	return SF_ENOTSUP;
}

static int block_read_blocks(struct sf_transport *t, uint64_t lba, void *buf,
			     size_t count, size_t block_size)
{
	struct block_priv *p = t->priv;
	off_t offset;
	size_t total;

	if (block_size == 0 || count == 0 ||
	    count > SIZE_MAX / block_size)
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

static int block_describe(struct sf_transport *t, struct sf_json *json)
{
	struct block_priv *p = t->priv;

	sf_json_kv_string(json, "device", p->path);
	sf_json_kv_bool(json, "direct_io", p->direct);
	return SF_OK;
}

static void block_close(struct sf_transport *t)
{
	struct block_priv *p = t->priv;

	if (p) {
		if (p->fd >= 0)
			close(p->fd);
		free(p);
	}
}

static const struct sf_transport_ops block_ops = {
	.name = "block",
	.caps = SF_TR_CAP_BLOCK_READ,
	.exec = block_exec,
	.read_blocks = block_read_blocks,
	.describe = block_describe,
	.close = block_close,
};

int sf_transport_open_block(struct sf_transport **out, const char *blockdev,
			    bool direct_io, char *err, size_t errlen)
{
	struct sf_transport *t;
	struct block_priv *p;
	int flags = O_RDONLY | O_CLOEXEC;

	if (!out || !blockdev) {
		sf_set_error(err, errlen, "missing block device");
		return SF_EINVAL;
	}
	t = calloc(1, sizeof(*t));
	p = calloc(1, sizeof(*p));
	if (!t || !p) {
		free(t);
		free(p);
		sf_set_error(err, errlen, "out of memory");
		return SF_ENOMEM;
	}
	if (direct_io)
		flags |= O_DIRECT;
	p->fd = open(blockdev, flags);
	if (p->fd < 0 && direct_io) {
		flags &= ~O_DIRECT;
		p->fd = open(blockdev, flags);
	}
	if (p->fd < 0) {
		sf_set_error(err, errlen, "cannot open %s: %s", blockdev,
			     strerror(errno));
		free(t);
		free(p);
		return SF_EIO;
	}
	p->direct = (flags & O_DIRECT) != 0;
	sf_strlcpy(p->path, blockdev, sizeof(p->path));
	t->ops = &block_ops;
	t->kind = SF_TRANSPORT_BLOCK;
	t->priv = p;
	sf_strlcpy(t->name, "block", sizeof(t->name));
	*out = t;
	return SF_OK;
}

/* ------------------------------------------------------------------ */
/* Sysfs-only backend                                                 */
/* ------------------------------------------------------------------ */

struct sysfs_priv {
	char path[PATH_MAX];
};

static int sysfs_exec(struct sf_transport *t, const struct sf_cmd *cmd,
		      struct sf_response *resp)
{
	SF_UNUSED(t);
	SF_UNUSED(cmd);
	SF_UNUSED(resp);
	return SF_ENOTSUP;
}

static int sysfs_describe(struct sf_transport *t, struct sf_json *json)
{
	struct sysfs_priv *p = t->priv;

	sf_json_kv_string(json, "sysfs", p->path);
	return SF_OK;
}

static void sysfs_close(struct sf_transport *t)
{
	free(t->priv);
}

static const struct sf_transport_ops sysfs_ops = {
	.name = "sysfs",
	.caps = SF_TR_CAP_SYSFS,
	.exec = sysfs_exec,
	.describe = sysfs_describe,
	.close = sysfs_close,
};

int sf_transport_open_sysfs(struct sf_transport **out, const char *sysfs,
			    char *err, size_t errlen)
{
	struct sf_transport *t;
	struct sysfs_priv *p;

	if (!out || !sysfs) {
		sf_set_error(err, errlen, "missing sysfs path");
		return SF_EINVAL;
	}
	t = calloc(1, sizeof(*t));
	p = calloc(1, sizeof(*p));
	if (!t || !p) {
		free(t);
		free(p);
		sf_set_error(err, errlen, "out of memory");
		return SF_ENOMEM;
	}
	sf_strlcpy(p->path, sysfs, sizeof(p->path));
	t->ops = &sysfs_ops;
	t->kind = SF_TRANSPORT_SYSFS;
	t->priv = p;
	sf_strlcpy(t->name, "sysfs", sizeof(t->name));
	*out = t;
	return SF_OK;
}

/* ------------------------------------------------------------------ */
/* Public dispatch                                                    */
/* ------------------------------------------------------------------ */

unsigned sf_transport_caps(const struct sf_transport *t)
{
	return t && t->ops ? t->ops->caps : 0;
}

bool sf_transport_is_spi(const struct sf_transport *t)
{
	return t && (t->kind == SF_TRANSPORT_SPI_GPIO ||
		     t->kind == SF_TRANSPORT_SPI_MMIO);
}

const char *sf_transport_name(const struct sf_transport *t)
{
	if (!t)
		return "-";
	return t->name[0] ? t->name : (t->ops ? t->ops->name : "-");
}

int sf_transport_open(enum sf_transport_kind kind,
		      const struct sf_transport_config *cfg,
		      struct sf_transport **out, char *err, size_t errlen)
{
	if (!cfg || !out) {
		sf_set_error(err, errlen, "missing transport configuration");
		return SF_EINVAL;
	}
	switch (kind) {
	case SF_TRANSPORT_SYSFS:
		return sf_transport_open_sysfs(out, cfg->device, err, errlen);
	case SF_TRANSPORT_BLOCK:
		return sf_transport_open_block(out, cfg->device, cfg->direct_io,
					       err, errlen);
	case SF_TRANSPORT_MMC_IOCTL:
		return sf_transport_open_mmc_ioctl(out, cfg->device, cfg->rca,
						   err, errlen);
	case SF_TRANSPORT_SPI_GPIO:
		return sf_transport_open_spi_gpio(out, cfg, err, errlen);
	case SF_TRANSPORT_SPI_MMIO:
		return sf_transport_open_spi_mmio(out, cfg, err, errlen);
	default:
		sf_set_error(err, errlen, "transport kind %d is not available",
			     (int)kind);
		return SF_ENOTSUP;
	}
}

void sf_transport_close(struct sf_transport *t)
{
	if (!t)
		return;
	if (t->ops && t->ops->close)
		t->ops->close(t);
	free(t);
}

void sf_transport_set_trace(struct sf_transport *t, struct sf_trace *trace)
{
	if (!t)
		return;
	t->trace = trace;
	if (trace)
		sf_trace_event(trace, "transport", "%s", sf_transport_name(t));
}

int sf_transport_exec(struct sf_transport *t, const struct sf_cmd *cmd,
		      struct sf_response *resp)
{
	struct sf_response local;
	int rc;

	if (!t || !cmd) {
		if (resp)
			memset(resp, 0, sizeof(*resp));
		return SF_EINVAL;
	}
	if (!resp)
		resp = &local;
	memset(resp, 0, sizeof(*resp));
	if (!(sf_transport_caps(t) & SF_TR_CAP_EXEC) || !t->ops->exec) {
		sf_set_error(t->error, sizeof(t->error),
			     "transport %s cannot execute commands",
			     sf_transport_name(t));
		return SF_ENOTSUP;
	}
	rc = t->ops->exec(t, cmd, resp);
	if (resp->error == 0)
		resp->error = rc;
	if (sf_trace_enabled(t->trace))
		sf_trace_command(t->trace, cmd, resp,
				 cmd->dir == SF_DATA_READ ? cmd->data : NULL,
				 cmd->dir == SF_DATA_READ
					 ? cmd->block_size * cmd->block_count
					 : 0);
	return rc;
}

int sf_transport_read_blocks(struct sf_transport *t, uint64_t lba, void *buf,
			     size_t count, size_t block_size)
{
	if (!t || !buf) {
		if (t)
			sf_set_error(t->error, sizeof(t->error),
				     "invalid read arguments");
		return SF_EINVAL;
	}
	if (!(sf_transport_caps(t) & SF_TR_CAP_BLOCK_READ) ||
	    !t->ops->read_blocks) {
		sf_set_error(t->error, sizeof(t->error),
			     "transport %s cannot read blocks",
			     sf_transport_name(t));
		return SF_ENOTSUP;
	}
	return t->ops->read_blocks(t, lba, buf, count, block_size);
}

int sf_transport_describe(struct sf_transport *t, struct sf_json *json)
{
	const char *kind = "unknown";

	if (!t || !json)
		return SF_EINVAL;
	switch (t->kind) {
	case SF_TRANSPORT_SYSFS:
		kind = "sysfs";
		break;
	case SF_TRANSPORT_BLOCK:
		kind = "block";
		break;
	case SF_TRANSPORT_MMC_IOCTL:
		kind = "mmc_ioctl";
		break;
	case SF_TRANSPORT_SPI_GPIO:
		kind = "spi_gpio";
		break;
	case SF_TRANSPORT_SPI_MMIO:
		kind = "spi_mmio";
		break;
	case SF_TRANSPORT_FAKE:
		kind = "fake";
		break;
	}
	sf_json_object_begin(json);
	sf_json_kv_string(json, "kind", kind);
	sf_json_kv_string(json, "name", sf_transport_name(t));
	sf_json_kv_uint(json, "caps", sf_transport_caps(t));
	if (t->ops->describe)
		t->ops->describe(t, json);
	sf_json_object_end(json);
	return SF_OK;
}
