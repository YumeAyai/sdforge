/*
 * SDForge CLI entry point and global option parsing.
 * SPDX-License-Identifier: GPL-2.0-only
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "sdforge/cli.h"
#include "sdforge/database.h"
#include "sdforge/json.h"
#include "sdforge/log.h"
#include "sdforge/result.h"
#include "sdforge/trace.h"
#include "sdforge/util.h"

static void usage(FILE *out)
{
	fprintf(out,
		"SDForge %s - SD/MMC inspection, diagnostics and protocol exploration\n"
		"\n"
		"Usage: sdforge [GLOBAL OPTIONS] COMMAND [OPTIONS]\n"
		"\n"
		"Discovery and inspection (read-only):\n"
		"  list                     enumerate native MMC cards\n"
		"  identify [PATH]          decode all cards, or one sysfs card\n"
		"  info PATH                detailed card/block information\n"
		"  hosts                    MMC hosts, drivers and bus state\n"
		"  help [QUERY]             command and protocol knowledge\n"
		"  search QUERY             search commands and notes\n"
		"  explain TOPIC            cid, csd, scr, ocr, ssr, ext_csd, spi\n"
		"\n"
		"Protocol access:\n"
		"  get PATH REG             read cid/csd/scr/ocr/status/sd-status/ssr\n"
		"  status PATH [RCA]        native CMD13 card status\n"
		"  read PATH LBA [COUNT]    read blocks (block device or SPI)\n"
		"  rawcmd PATH CMD [ARG]    send one command (needs --unsafe --yes)\n"
		"\n"
		"Diagnostics:\n"
		"  diag PATH [CHECK]        capacity, registers, stability, latency,\n"
		"                           fingerprint, or all\n"
		"\n"
		"Database and platform:\n"
		"  db [verify|list|show|path]\n"
		"  platform [info|pinmux]   board profile and rescue pinmux state\n"
		"  rescue                   interactive SPI rescue shell\n"
		"  selftest                 offline CRC/decoder checks\n"
		"  version                  version and build information\n"
		"\n"
		"Global options:\n"
		"  --json                   machine-readable output\n"
		"  --db DIR                 database directory (or SDFORGE_DB)\n"
		"  --trace FILE             append JSONL protocol trace\n"
		"  --verbose, -v            informational logging (-vv for debug)\n"
		"  --unsafe                 allow state-changing/unknown commands\n"
		"  --yes                    do not ask for confirmation\n"
		"  --dry-run                describe destructive plans only\n"
		"  --spi                    use the GPIO SPI rescue transport\n"
		"  --ioctl                  use native MMC_IOC_CMD for protocol access\n"
		"  --pin-clk N --pin-mosi N --pin-miso N --pin-cs N\n"
		"  --chardev --chip gpiochipN --clk-delay US\n"
		"  --help                   this help\n"
		"\n"
		"Exit status: 0 success, 1 error, 2 usage error.\n",
		SF_VERSION);
}

int sf_cli_parse_globals(struct sf_cli *cli, int argc, char **argv,
			 int *consumed)
{
	int i = 1;
	int verbosity = 0;

	memset(cli, 0, sizeof(*cli));
	cli->pin_clk = cli->pin_mosi = cli->pin_miso = cli->pin_cs = -1;
	cli->format = SF_FORMAT_TEXT;
	cli->timeout_ms = 2000;
	while (i < argc) {
		const char *a = argv[i];

		if (!strcmp(a, "--json")) {
			cli->format = SF_FORMAT_JSON;
			i++;
		} else if (!strcmp(a, "--format") && i + 1 < argc) {
			if (sf_equals_ci(argv[++i], "json"))
				cli->format = SF_FORMAT_JSON;
			else if (sf_equals_ci(argv[i], "text"))
				cli->format = SF_FORMAT_TEXT;
			else
				return SF_EINVAL;
			i++;
		} else if (!strcmp(a, "--db") && i + 1 < argc) {
			cli->db_dir = argv[++i];
			i++;
		} else if (!strcmp(a, "--trace") && i + 1 < argc) {
			cli->trace_path = argv[++i];
			i++;
		} else if (!strcmp(a, "--verbose") || !strcmp(a, "-v")) {
			verbosity++;
			cli->verbose = true;
			i++;
		} else if (!strcmp(a, "-vv")) {
			verbosity += 2;
			cli->verbose = true;
			i++;
		} else if (!strcmp(a, "--unsafe")) {
			cli->allow_unsafe = true;
			i++;
		} else if (!strcmp(a, "--yes")) {
			cli->yes = true;
			i++;
		} else if (!strcmp(a, "--dry-run")) {
			cli->dry_run = true;
			i++;
		} else if (!strcmp(a, "--no-color")) {
			cli->no_color = true;
			i++;
		} else if (!strcmp(a, "--spi")) {
			cli->spi = true;
			i++;
		} else if (!strcmp(a, "--ioctl")) {
			cli->ioctl = true;
			i++;
		} else if (!strcmp(a, "--chardev")) {
			cli->chardev = true;
			i++;
		} else if (!strcmp(a, "--chip") && i + 1 < argc) {
			sf_strlcpy(cli->chip, argv[++i], sizeof(cli->chip));
			i++;
		} else if (!strcmp(a, "--pin-clk") && i + 1 < argc) {
			uint64_t v;

			if (sf_parse_u64(argv[++i], &v) != SF_OK || v > 1024)
				return SF_EINVAL;
			cli->pin_clk = (int)v;
			cli->pins_set = true;
			i++;
		} else if (!strcmp(a, "--pin-mosi") && i + 1 < argc) {
			uint64_t v;

			if (sf_parse_u64(argv[++i], &v) != SF_OK || v > 1024)
				return SF_EINVAL;
			cli->pin_mosi = (int)v;
			cli->pins_set = true;
			i++;
		} else if (!strcmp(a, "--pin-miso") && i + 1 < argc) {
			uint64_t v;

			if (sf_parse_u64(argv[++i], &v) != SF_OK || v > 1024)
				return SF_EINVAL;
			cli->pin_miso = (int)v;
			cli->pins_set = true;
			i++;
		} else if (!strcmp(a, "--pin-cs") && i + 1 < argc) {
			uint64_t v;

			if (sf_parse_u64(argv[++i], &v) != SF_OK || v > 1024)
				return SF_EINVAL;
			cli->pin_cs = (int)v;
			cli->pins_set = true;
			i++;
		} else if (!strcmp(a, "--clk-delay") && i + 1 < argc) {
			uint64_t v;

			if (sf_parse_u64(argv[++i], &v) != SF_OK || v > 10000)
				return SF_EINVAL;
			cli->clk_delay_us = (unsigned)v;
			i++;
		} else if (!strcmp(a, "--timeout") && i + 1 < argc) {
			uint64_t v;

			if (sf_parse_u64(argv[++i], &v) != SF_OK || v == 0 ||
			    v > 600000)
				return SF_EINVAL;
			cli->timeout_ms = (unsigned)v;
			i++;
		} else if (!strcmp(a, "--")) {
			i++;
			break;
		} else if (!strcmp(a, "--help") || !strcmp(a, "-h") ||
			   !strcmp(a, "--version") || !strcmp(a, "--selftest")) {
			break;
		} else if (a[0] == '-' && a[1] != '\0') {
			return SF_EINVAL;
		} else {
			break;
		}
	}
	sf_log_init(verbosity >= 2 ? SF_LOG_DEBUG
				   : verbosity == 1 ? SF_LOG_INFO
						    : SF_LOG_WARN,
		    !cli->no_color);
	*consumed = i;
	return SF_OK;
}

int sf_cli_load_db(struct sf_cli *cli)
{
	char dir[PATH_MAX];
	char err[SF_ERRLEN];
	int rc;

	if (cli->db)
		return SF_OK;
	if (cli->db_dir)
		sf_strlcpy(dir, cli->db_dir, sizeof(dir));
	else if (sf_db_default_dir(dir, sizeof(dir)) != SF_OK) {
		SF_LOGW("database directory not found; identification will be "
			"limited to built-in knowledge");
		return SF_ENOENT;
	}
	rc = sf_db_load(dir, &cli->db, err, sizeof(err));
	if (rc != SF_OK) {
		SF_LOGW("database load failed: %s", err);
		cli->db = NULL;
	}
	return rc;
}

void sf_cli_close(struct sf_cli *cli)
{
	if (!cli)
		return;
	if (cli->trace) {
		sf_trace_close(cli->trace);
		cli->trace = NULL;
	}
	sf_db_free(cli->db);
	cli->db = NULL;
}

int main(int argc, char **argv)
{
	struct sf_cli cli;
	int consumed = 0;
	int rc;

	rc = sf_cli_parse_globals(&cli, argc, argv, &consumed);
	if (rc != SF_OK) {
		fprintf(stderr, "sdforge: invalid global option\n");
		usage(stderr);
		return 2;
	}
	if (cli.trace_path) {
		char err[SF_ERRLEN];

		cli.trace = sf_trace_open(cli.trace_path, "-", err, sizeof(err));
		if (!cli.trace) {
			fprintf(stderr, "sdforge: %s\n", err);
			return 1;
		}
	}
	if (consumed >= argc) {
		rc = sf_cmd_list(&cli, 0, NULL);
		sf_cli_close(&cli);
		return rc == 0 ? 0 : 1;
	}
	rc = sf_cli_dispatch(&cli, argc - consumed, argv + consumed);
	sf_cli_close(&cli);
	return rc == 0 ? 0 : (rc == SF_EINVAL ? 2 : 1);
}

int sf_cli_dispatch(struct sf_cli *cli, int argc, char **argv)
{
	const char *cmd = argv[0];

	if (!cmd)
		return SF_EINVAL;
	if (sf_equals_ci(cmd, "list"))
		return sf_cmd_list(cli, argc, argv);
	if (sf_equals_ci(cmd, "identify"))
		return sf_cmd_identify(cli, argc, argv);
	if (sf_equals_ci(cmd, "info") || sf_equals_ci(cmd, "native"))
		return sf_cmd_info(cli, argc, argv);
	if (sf_equals_ci(cmd, "hosts"))
		return sf_cmd_hosts(cli, argc, argv);
	if (sf_equals_ci(cmd, "help"))
		return sf_cmd_help(cli, argc, argv);
	if (sf_equals_ci(cmd, "search"))
		return sf_cmd_search(cli, argc, argv);
	if (sf_equals_ci(cmd, "explain"))
		return sf_cmd_explain(cli, argc, argv);
	if (sf_equals_ci(cmd, "get"))
		return sf_cmd_get(cli, argc, argv);
	if (sf_equals_ci(cmd, "status"))
		return sf_cmd_status(cli, argc, argv);
	if (sf_equals_ci(cmd, "read"))
		return sf_cmd_read(cli, argc, argv);
	if (sf_equals_ci(cmd, "rawcmd") || sf_equals_ci(cmd, "raw"))
		return sf_cmd_rawcmd(cli, argc, argv);
	if (sf_equals_ci(cmd, "diag"))
		return sf_cmd_diag(cli, argc, argv);
	if (sf_equals_ci(cmd, "db"))
		return sf_cmd_db(cli, argc, argv);
	if (sf_equals_ci(cmd, "platform"))
		return sf_cmd_platform(cli, argc, argv);
	if (sf_equals_ci(cmd, "rescue"))
		return sf_cmd_rescue(cli, argc, argv);
	if (sf_equals_ci(cmd, "selftest") || sf_equals_ci(cmd, "--selftest"))
		return sf_cmd_selftest(cli, argc, argv);
	if (sf_equals_ci(cmd, "version") || sf_equals_ci(cmd, "--version")) {
		if (cli->format == SF_FORMAT_JSON) {
			struct sf_json j;

			sf_json_init(&j, stdout, false);
			sf_json_object_begin(&j);
			sf_json_kv_string(&j, "schema", "sdforge.version.v1");
			sf_json_kv_string(&j, "version", SF_VERSION);
			sf_json_object_end(&j);
			fputc('\n', stdout);
			return sf_json_ok(&j) ? SF_OK : SF_EIO;
		}
		printf("sdforge %s\n", SF_VERSION);
		return SF_OK;
	}
	if (sf_equals_ci(cmd, "--help") || sf_equals_ci(cmd, "-h")) {
		usage(stdout);
		return SF_OK;
	}
	fprintf(stderr, "sdforge: unknown command '%s'\n", cmd);
	usage(stderr);
	return SF_EINVAL;
}
