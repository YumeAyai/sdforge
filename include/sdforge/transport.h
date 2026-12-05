/*
 * Transport abstraction: one interface for SPI bit-banging, native MMC
 * ioctls and plain block-device access.
 * SPDX-License-Identifier: GPL-2.0-only
 */
#ifndef SDFORGE_TRANSPORT_H
#define SDFORGE_TRANSPORT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "sdforge/sdforge.h"

struct sf_json;
struct sf_trace;
struct sf_transport;

enum sf_transport_kind {
	SF_TRANSPORT_SYSFS = 0,
	SF_TRANSPORT_BLOCK,
	SF_TRANSPORT_MMC_IOCTL,
	SF_TRANSPORT_SPI_GPIO,
	SF_TRANSPORT_SPI_MMIO,
	SF_TRANSPORT_FAKE,
};

enum sf_resp_type {
	SF_RESP_NONE = 0,
	SF_RESP_R1,
	SF_RESP_R1B,
	SF_RESP_R2,
	SF_RESP_R3,
	SF_RESP_R4,
	SF_RESP_R5,
	SF_RESP_R6,
	SF_RESP_R7,
};

enum sf_data_dir {
	SF_DATA_NONE = 0,
	SF_DATA_READ,
	SF_DATA_WRITE,
};

enum sf_transport_caps {
	SF_TR_CAP_EXEC = 1u << 0,
	SF_TR_CAP_BLOCK_READ = 1u << 1,
	SF_TR_CAP_SPI = 1u << 2,
	SF_TR_CAP_RAW_IOCTL = 1u << 3,
	SF_TR_CAP_SYSFS = 1u << 4,
	SF_TR_CAP_MMIO = 1u << 5,
};

struct sf_cmd {
	uint8_t index;
	bool app; /* ACMD; transports may handle the CMD55 prefix themselves. */
	uint32_t arg;
	enum sf_resp_type resp;
	enum sf_data_dir dir;
	size_t block_size;
	size_t block_count;
	uint8_t *data;
	unsigned timeout_ms; /* 0 = transport default */
};

struct sf_response {
	uint32_t r1;
	uint8_t raw[16]; /* R2 payload or extra response bytes (R3/R7) */
	uint8_t extra[4];
	bool crc_ok;       /* response/data CRC as applicable */
	bool timeout;
	bool busy_timeout;
	bool illegal_command;
	unsigned elapsed_us;
	unsigned retries;
	int error; /* first SF_* error observed, if any */
};

struct sf_transport_ops {
	const char *name;
	unsigned caps;
	int (*exec)(struct sf_transport *t, const struct sf_cmd *cmd,
		    struct sf_response *resp);
	int (*read_blocks)(struct sf_transport *t, uint64_t lba, void *buf,
			   size_t count, size_t block_size);
	int (*describe)(struct sf_transport *t, struct sf_json *json);
	void (*close)(struct sf_transport *t);
};

struct sf_transport {
	const struct sf_transport_ops *ops;
	enum sf_transport_kind kind;
	void *priv;
	struct sf_trace *trace;
	char name[64];
	char error[SF_ERRLEN];
};

struct sf_spi_gpio_config {
	int pin_clk;
	int pin_mosi;
	int pin_miso;
	int pin_cs;
	bool chardev;
	char chip[64];
	unsigned clk_delay_us;
};

struct sf_transport_config {
	const char *device; /* block device or sysfs directory */
	uint16_t rca;
	bool allow_unsafe;
	bool direct_io;
	unsigned timeout_ms;
	const char *platform;
	struct sf_spi_gpio_config spi;
};

unsigned sf_transport_caps(const struct sf_transport *t);
bool sf_transport_is_spi(const struct sf_transport *t);
const char *sf_transport_name(const struct sf_transport *t);

int sf_transport_open(enum sf_transport_kind kind,
		      const struct sf_transport_config *cfg,
		      struct sf_transport **out, char *err, size_t errlen);
void sf_transport_close(struct sf_transport *t);
void sf_transport_set_trace(struct sf_transport *t, struct sf_trace *trace);

int sf_transport_exec(struct sf_transport *t, const struct sf_cmd *cmd,
		      struct sf_response *resp);
int sf_transport_read_blocks(struct sf_transport *t, uint64_t lba, void *buf,
			     size_t count, size_t block_size);
int sf_transport_describe(struct sf_transport *t, struct sf_json *json);

/* SPI-only: switch between byte and block addressing for CMD17/18. */
int sf_transport_spi_set_addressing(struct sf_transport *t, bool block);
bool sf_transport_spi_addressing(const struct sf_transport *t);
/* SPI-only: number of clocks inserted after CS deassert (default 8). */
void sf_transport_spi_set_idle_clocks(struct sf_transport *t, unsigned clocks);
/* SPI-only: emit clocks with CS deasserted (card init needs >= 74). */
int sf_transport_spi_idle_clocks(struct sf_transport *t, unsigned clocks);

/* Backend constructors (implemented per transport file). */
int sf_transport_open_sysfs(struct sf_transport **out, const char *sysfs,
			    char *err, size_t errlen);
int sf_transport_open_block(struct sf_transport **out, const char *blockdev,
			    bool direct_io, char *err, size_t errlen);
int sf_transport_open_mmc_ioctl(struct sf_transport **out, const char *blockdev,
				uint16_t rca, char *err, size_t errlen);
int sf_transport_open_spi_gpio(struct sf_transport **out,
			       const struct sf_transport_config *cfg, char *err,
			       size_t errlen);
int sf_transport_open_spi_mmio(struct sf_transport **out,
			       const struct sf_transport_config *cfg, char *err,
			       size_t errlen);

#endif /* SDFORGE_TRANSPORT_H */
