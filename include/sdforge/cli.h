/*
 * Shared CLI context and helpers.
 * SPDX-License-Identifier: GPL-2.0-only
 */
#ifndef SDFORGE_CLI_H
#define SDFORGE_CLI_H

#include <stdbool.h>
#include <stdio.h>

#include "sdforge/database.h"
#include "sdforge/transport.h"

struct sf_json;
struct sf_trace;
struct sf_sd_state;

enum sf_output_format {
	SF_FORMAT_TEXT = 0,
	SF_FORMAT_JSON,
};

struct sf_cli {
	enum sf_output_format format;
	bool verbose;
	bool allow_unsafe;
	bool yes;
	bool dry_run;
	bool no_color;
	bool spi;
	bool chardev;
	bool ioctl;
	const char *db_dir;
	const char *trace_path;
	struct sf_db *db;
	struct sf_trace *trace;
	int pin_clk;
	int pin_mosi;
	int pin_miso;
	int pin_cs;
	bool pins_set;
	char chip[64];
	unsigned timeout_ms;
	unsigned clk_delay_us;
};

int sf_cli_load_db(struct sf_cli *cli);
void sf_cli_close(struct sf_cli *cli);

/* Parse global options before the subcommand. Returns index of subcommand. */
int sf_cli_parse_globals(struct sf_cli *cli, int argc, char **argv, int *consumed);

int sf_cli_dispatch(struct sf_cli *cli, int argc, char **argv);
int sf_cmd_list(struct sf_cli *cli, int argc, char **argv);
int sf_cmd_identify(struct sf_cli *cli, int argc, char **argv);
int sf_cmd_info(struct sf_cli *cli, int argc, char **argv);
int sf_cmd_hosts(struct sf_cli *cli, int argc, char **argv);
int sf_cmd_native(struct sf_cli *cli, int argc, char **argv);
int sf_cmd_read(struct sf_cli *cli, int argc, char **argv);
int sf_cmd_get(struct sf_cli *cli, int argc, char **argv);
int sf_cmd_status(struct sf_cli *cli, int argc, char **argv);
int sf_cmd_rawcmd(struct sf_cli *cli, int argc, char **argv);
int sf_cmd_diag(struct sf_cli *cli, int argc, char **argv);
int sf_cmd_help(struct sf_cli *cli, int argc, char **argv);
int sf_cmd_search(struct sf_cli *cli, int argc, char **argv);
int sf_cmd_explain(struct sf_cli *cli, int argc, char **argv);
int sf_cmd_db(struct sf_cli *cli, int argc, char **argv);
int sf_cmd_platform(struct sf_cli *cli, int argc, char **argv);
int sf_cmd_version(struct sf_cli *cli, int argc, char **argv);
int sf_cmd_rescue(struct sf_cli *cli, int argc, char **argv);
int sf_cmd_selftest(struct sf_cli *cli, int argc, char **argv);

/* Command-specific options: parsed from an argv slice. */
struct sf_open_opts {
	const char *device;
	const char *sysfs;
	const char *rca;
	const char *lba;
	const char *count;
	const char *trace_path;
	bool spi;
	bool mmio;
	bool chardev;
	int pin_clk, pin_mosi, pin_miso, pin_cs;
	bool pins_set;
	unsigned timeout_ms;
	bool allow_unsafe;
};

int sf_open_transport(struct sf_cli *cli, const struct sf_open_opts *opts,
		      enum sf_transport_kind kind, struct sf_transport **out);
int sf_cli_resolve_pins(struct sf_cli *cli, struct sf_transport_config *cfg,
			char *err, size_t errlen);
int sf_cli_spi_initialize(struct sf_cli *cli, struct sf_transport *t,
			  struct sf_sd_state *state, char *err, size_t errlen);

/* Formatting helpers shared by commands and REPL. */
void sf_print_size(FILE *out, uint64_t bytes);
const char *sf_severity_marker(int severity);

#endif /* SDFORGE_CLI_H */
