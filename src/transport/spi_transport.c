/*
 * SPI transport wrapper: framing in protocol/spi_frame.c, pins in the
 * backend selected here.
 * SPDX-License-Identifier: GPL-2.0-only
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "sdforge/json.h"
#include "sdforge/protocol.h"
#include "sdforge/result.h"
#include "sdforge/spi.h"
#include "sdforge/trace.h"
#include "sdforge/util.h"
#include "spi_backend.h"

struct spi_priv {
	struct sf_spi_backend backend;
	bool block_addressed;
	unsigned idle_clocks;
};

static int spi_exec(struct sf_transport *t, const struct sf_cmd *cmd,
		    struct sf_response *resp)
{
	struct spi_priv *p = t->priv;

	return sf_spi_command(&p->backend.io, cmd, resp);
}

static int spi_read_blocks(struct sf_transport *t, uint64_t lba, void *buf,
			   size_t count, size_t block_size)
{
	struct spi_priv *p = t->priv;
	size_t i;

	if (block_size != 512) {
		sf_set_error(t->error, sizeof(t->error),
			     "SPI block reads require 512-byte blocks");
		return SF_ENOTSUP;
	}
	for (i = 0; i < count; i++) {
		struct sf_cmd cmd;
		struct sf_response resp;
		uint32_t arg;
		int rc;

		arg = (uint32_t)(p->block_addressed ? lba + i
						    : (lba + i) * 512u);
		memset(&cmd, 0, sizeof(cmd));
		cmd.index = 17;
		cmd.arg = arg;
		cmd.resp = SF_RESP_R1;
		cmd.dir = SF_DATA_READ;
		cmd.block_size = block_size;
		cmd.block_count = 1;
		cmd.data = (uint8_t *)buf + i * block_size;
		cmd.timeout_ms = 2000;
		rc = sf_transport_exec(t, &cmd, &resp);
		if (rc != SF_OK)
			return rc;
		if (resp.r1 & 0xfd) {
			sf_set_error(t->error, sizeof(t->error),
				     "CMD17 at LBA %llu returned R1=0x%02x",
				     (unsigned long long)(lba + i),
				     resp.r1 & 0xff);
			return SF_EIO;
		}
	}
	return SF_OK;
}

static int spi_describe(struct sf_transport *t, struct sf_json *json)
{
	struct spi_priv *p = t->priv;

	sf_json_kv_string(json, "backend", p->backend.detail);
	sf_json_kv_bool(json, "block_addressed", p->block_addressed);
	sf_json_kv_uint(json, "idle_clocks", p->idle_clocks);
	return SF_OK;
}

static void spi_close(struct sf_transport *t)
{
	struct spi_priv *p = t->priv;

	if (p) {
		if (p->backend.close)
			p->backend.close(p->backend.priv);
		free(p);
	}
}

static const struct sf_transport_ops spi_ops = {
	.name = "spi",
	.caps = SF_TR_CAP_EXEC | SF_TR_CAP_BLOCK_READ | SF_TR_CAP_SPI,
	.exec = spi_exec,
	.read_blocks = spi_read_blocks,
	.describe = spi_describe,
	.close = spi_close,
};

int sf_transport_spi_set_addressing(struct sf_transport *t, bool block)
{
	struct spi_priv *p;

	if (!t || !sf_transport_is_spi(t) || !t->priv)
		return SF_ENOTSUP;
	p = t->priv;
	p->block_addressed = block;
	return SF_OK;
}

bool sf_transport_spi_addressing(const struct sf_transport *t)
{
	const struct spi_priv *p;

	if (!t || !sf_transport_is_spi(t) || !t->priv)
		return false;
	p = t->priv;
	return p->block_addressed;
}

void sf_transport_spi_set_idle_clocks(struct sf_transport *t, unsigned clocks)
{
	struct spi_priv *p;

	if (!t || !sf_transport_is_spi(t) || !t->priv)
		return;
	p = t->priv;
	p->idle_clocks = clocks;
}

int sf_transport_spi_idle_clocks(struct sf_transport *t, unsigned clocks)
{
	struct spi_priv *p;
	int rc;

	if (!t || !sf_transport_is_spi(t) || !t->priv)
		return SF_ENOTSUP;
	p = t->priv;
	rc = sf_spi_select(&p->backend.io, false);
	if (rc != SF_OK)
		return rc;
	return sf_spi_idle_clocks(&p->backend.io, clocks);
}

int sf_spi_transport_create(const struct sf_transport_config *cfg,
			    struct sf_spi_backend *backend,
			    enum sf_transport_kind kind,
			    struct sf_transport **out, char *err, size_t errlen)
{
	struct sf_transport *t;
	struct spi_priv *p;

	SF_UNUSED(cfg);
	if (!backend || !out) {
		sf_set_error(err, errlen, "missing SPI backend");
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
	p->backend = *backend;
	p->idle_clocks = 8;
	t->ops = &spi_ops;
	t->kind = kind;
	t->priv = p;
	sf_strlcpy(t->name,
		   kind == SF_TRANSPORT_SPI_MMIO ? "spi_mmio" : "spi_gpio",
		   sizeof(t->name));
	*out = t;
	return SF_OK;
}
