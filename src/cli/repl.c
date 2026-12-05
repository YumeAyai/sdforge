/*
 * Interactive rescue shell.
 *
 * This is a small line editor with history and tab completion, deliberately
 * dependency-free. It is only used after an explicit "rescue" command.
 *
 * SPDX-License-Identifier: GPL-2.0-only
 */
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <termios.h>
#include <unistd.h>

#include "sdforge/cli.h"
#include "sdforge/decoder.h"
#include "sdforge/diagnostics.h"
#include "sdforge/json.h"
#include "sdforge/log.h"
#include "sdforge/platform.h"
#include "sdforge/protocol.h"
#include "sdforge/result.h"
#include "sdforge/spi.h"
#include "sdforge/trace.h"
#include "sdforge/util.h"

#define HISTORY_MAX 200

struct repl {
	struct sf_cli *cli;
	struct sf_transport *t;
	struct sf_sd_state state;
	struct sf_device dev;
	struct termios saved_tty;
	bool raw_mode;
	char **history;
	size_t history_count;
	char history_path[PATH_MAX];
};

static const char *const repl_commands[] = {
	"help",	"init",	     "identify", "info",	  "get",
	"read",	"dump",	     "diag",	 "trace",	  "pinmux",
	"raw",	"history",   "quit",	 "exit",
};

static const char *const repl_registers[] = {
	"cid", "csd", "scr", "ocr", "status", "sd-status", "ssr", "ext-csd",
};

/* ------------------------------------------------------------------ */
/* History                                                            */
/* ------------------------------------------------------------------ */

static void history_add(struct repl *r, const char *line)
{
	char *copy;

	if (!*line)
		return;
	if (r->history_count &&
	    strcmp(r->history[r->history_count - 1], line) == 0)
		return;
	if (r->history_count == HISTORY_MAX) {
		free(r->history[0]);
		memmove(r->history, r->history + 1,
			(HISTORY_MAX - 1) * sizeof(*r->history));
		r->history_count--;
	}
	copy = strdup(line);
	if (!copy)
		return;
	if (r->history_count == HISTORY_MAX) {
		free(r->history[r->history_count - 1]);
		r->history_count--;
	}
	r->history[r->history_count++] = copy;
}

static void history_load(struct repl *r)
{
	FILE *fp;
	char *line = NULL;
	size_t cap = 0;
	ssize_t n;

	fp = fopen(r->history_path, "r");
	if (!fp)
		return;
	while ((n = getline(&line, &cap, fp)) >= 0) {
		if (n > 0 && line[n - 1] == '\n')
			line[n - 1] = '\0';
		if (line[0])
			history_add(r, line);
	}
	free(line);
	fclose(fp);
}

static void history_save(struct repl *r)
{
	FILE *fp;

	if (!r->history_path[0])
		return;
	fp = fopen(r->history_path, "w");
	if (!fp)
		return;
	for (size_t i = 0; i < r->history_count; i++)
		fprintf(fp, "%s\n", r->history[i]);
	fclose(fp);
}

/* ------------------------------------------------------------------ */
/* Line editor                                                        */
/* ------------------------------------------------------------------ */

static void tty_enter(struct repl *r)
{
	struct termios t;

	if (!isatty(STDIN_FILENO) || !isatty(STDOUT_FILENO))
		return;
	if (tcgetattr(STDIN_FILENO, &r->saved_tty) != 0)
		return;
	t = r->saved_tty;
	cfmakeraw(&t);
	t.c_lflag &= (tcflag_t)~(ICANON | ECHO | ISIG);
	t.c_cc[VMIN] = 1;
	t.c_cc[VTIME] = 0;
	if (tcsetattr(STDIN_FILENO, TCSAFLUSH, &t) == 0)
		r->raw_mode = true;
}

static void tty_leave(struct repl *r)
{
	if (r->raw_mode)
		tcsetattr(STDIN_FILENO, TCSAFLUSH, &r->saved_tty);
	r->raw_mode = false;
}

static void redraw(const char *prompt, const char *buf, size_t len,
		   size_t pos)
{
	printf("\r\x1b[K%s%s", prompt, buf);
	if (pos < len)
		printf("\x1b[%zuD", len - pos);
	fflush(stdout);
}

static void complete(char *buf, size_t cap, size_t *len, size_t *pos)
{
	const char *space = strchr(buf, ' ');
	const char *candidates[32];
	size_t count = 0;
	char prefix[64];
	size_t plen;
	const char *common = NULL;
	size_t common_len = 0;

	if (!space) {
		for (size_t i = 0; i < SF_ARRAY_SIZE(repl_commands); i++)
			candidates[count++] = repl_commands[i];
		plen = *len;
		if (plen >= sizeof(prefix))
			return;
		memcpy(prefix, buf, plen);
		prefix[plen] = '\0';
	} else {
		size_t off = (size_t)(space - buf) + 1;

		for (size_t i = 0; i < SF_ARRAY_SIZE(repl_registers); i++)
			candidates[count++] = repl_registers[i];
		plen = *len - off;
		if (plen >= sizeof(prefix))
			return;
		memcpy(prefix, buf + off, plen);
		prefix[plen] = '\0';
	}
	for (size_t i = 0; i < count; i++) {
		if (strncmp(candidates[i], prefix, plen) != 0)
			continue;
		if (!common) {
			common = candidates[i];
			common_len = strlen(candidates[i]);
		} else {
			size_t j = plen;

			while (j < common_len && candidates[i][j] &&
			       common[j] == candidates[i][j])
				j++;
			common_len = j;
		}
	}
	if (!common || common_len <= plen)
		return;
	if (*len + (common_len - plen) >= cap)
		return;
	if (space) {
		size_t off = (size_t)(space - buf) + 1;

		memmove(buf + off + (common_len - plen), buf + *len,
			*len - off + 1);
		memcpy(buf + off, common + plen, common_len - plen);
	} else {
		memcpy(buf + *len, common + plen, common_len - plen);
	}
	*len += common_len - plen;
	*pos = *len;
	buf[*len] = '\0';
	if (!strchr(buf, ' ') && common_len < cap - 1) {
		buf[(*len)++] = ' ';
		buf[*len] = '\0';
	}
}

/* Returns 1 on a complete line, 0 on EOF, -1 on Ctrl-C. */
static int read_line(struct repl *r, const char *prompt, char *out,
		     size_t cap)
{
	char buf[1024];
	size_t len = 0, pos = 0;
	long hist = (long)r->history_count;

	if (!r->raw_mode) {
		if (!fgets(out, (int)cap, stdin))
			return 0;
		{
			size_t n = strlen(out);

			if (n && out[n - 1] == '\n')
				out[--n] = '\0';
		}
		return 1;
	}
	buf[0] = '\0';
	redraw(prompt, buf, len, pos);
	for (;;) {
		unsigned char c;
		ssize_t n = read(STDIN_FILENO, &c, 1);

		if (n <= 0)
			return 0;
		if (c == '\r' || c == '\n') {
			fputc('\n', stdout);
			flockfile(stdout);
			memcpy(out, buf, len + 1);
			funlockfile(stdout);
			return 1;
		}
		if (c == 3) { /* Ctrl-C */
			printf("^C\n");
			return -1;
		}
		if (c == 4) { /* Ctrl-D */
			if (len == 0) {
				fputc('\n', stdout);
				return 0;
			}
			continue;
		}
		if (c == 127 || c == 8) {
			if (pos > 0) {
				memmove(buf + pos - 1, buf + pos, len - pos + 1);
				pos--;
				len--;
			}
			redraw(prompt, buf, len, pos);
			continue;
		}
		if (c == 1) { /* Ctrl-A */
			pos = 0;
			redraw(prompt, buf, len, pos);
			continue;
		}
		if (c == 5) { /* Ctrl-E */
			pos = len;
			redraw(prompt, buf, len, pos);
			continue;
		}
		if (c == 21) { /* Ctrl-U */
			buf[0] = '\0';
			len = pos = 0;
			redraw(prompt, buf, len, pos);
			continue;
		}
		if (c == 9) { /* Tab */
			complete(buf, sizeof(buf), &len, &pos);
			redraw(prompt, buf, len, pos);
			continue;
		}
		if (c == 27) {
			unsigned char seq[2];

			if (read(STDIN_FILENO, &seq[0], 1) != 1)
				continue;
			if (read(STDIN_FILENO, &seq[1], 1) != 1)
				continue;
			if (seq[0] == '[' && seq[1] == 'A') {
				if (hist > 0) {
					hist--;
					sf_strlcpy(buf,
						   r->history[hist],
						   sizeof(buf));
					len = pos = strlen(buf);
					redraw(prompt, buf, len, pos);
				}
			} else if (seq[0] == '[' && seq[1] == 'B') {
				if (hist < (long)r->history_count - 1) {
					hist++;
					sf_strlcpy(buf,
						   r->history[hist],
						   sizeof(buf));
				} else {
					buf[0] = '\0';
					hist = (long)r->history_count;
				}
				len = pos = strlen(buf);
				redraw(prompt, buf, len, pos);
			} else if (seq[0] == '[' && seq[1] == 'C') {
				if (pos < len)
					pos++;
				redraw(prompt, buf, len, pos);
			} else if (seq[0] == '[' && seq[1] == 'D') {
				if (pos > 0)
					pos--;
				redraw(prompt, buf, len, pos);
			}
			continue;
		}
		if (c >= 0x20 && c < 0x7f && len + 1 < sizeof(buf)) {
			memmove(buf + pos + 1, buf + pos, len - pos + 1);
			buf[pos++] = (char)c;
			len++;
			redraw(prompt, buf, len, pos);
		}
	}
}

/* ------------------------------------------------------------------ */
/* Rescue device helpers                                              */
/* ------------------------------------------------------------------ */

static int refresh_device(struct repl *r)
{
	struct sf_transport *t = r->t;
	struct sf_device *dev = &r->dev;
	int rc;

	memset(dev, 0, sizeof(*dev));
	dev->type = r->state.mmc ? SF_CARD_MMC : SF_CARD_SD;
	dev->bus = SF_BUS_SPI;
	dev->rca = r->state.rca;
	dev->ocr_raw = r->state.ocr;
	dev->has_ocr = r->state.spi && !r->state.mmc;
	dev->size_bytes = r->state.capacity_bytes;
	dev->native = false;
	rc = sf_sd_read_register(t, &r->state, false, 10, 0, dev->cid, 16,
				 NULL, 0);
	if (rc == SF_OK)
		dev->has_cid = true;
	rc = sf_sd_read_register(t, &r->state, false, 9, 0, dev->csd, 16, NULL,
				 0);
	if (rc == SF_OK)
		dev->has_csd = true;
	if (!r->state.mmc) {
		rc = sf_sd_read_register(t, &r->state, true, 51, 0, dev->scr, 8,
					 NULL, 0);
		if (rc == SF_OK)
			dev->has_scr = true;
		rc = sf_sd_read_register(t, &r->state, true, 13, 0, dev->ssr, 64,
					 NULL, 0);
		if (rc == SF_OK)
			dev->has_ssr = true;
	}
	return SF_OK;
}

static void rescue_identify(struct repl *r)
{
	struct sf_device *dev = &r->dev;
	char raw[64];

	if (!dev->has_cid && !dev->has_csd) {
		printf("No registers cached; run 'init' first.\n");
		return;
	}
	if (dev->has_cid) {
		struct sf_cid cid;

		sf_hex_encode(dev->cid, 16, raw, sizeof(raw));
		printf("CID: %s\n", raw);
		if (sf_decode_cid(dev->type, dev->cid, r->state.ext_csd_rev, &cid,
				  NULL, 0) == SF_OK)
			printf("  MID=0x%02X OID=0x%04X PNM=\"%s\" "
			       "PRV=%u.%u PSN=0x%08X MDT=%04u-%02u crc=%s\n",
			       cid.mid, cid.oid, cid.pnm, cid.prv_major,
			       cid.prv_minor, cid.psn, cid.mdt_year,
			       cid.mdt_month, cid.crc_ok ? "ok" : "BAD");
	}
	if (dev->has_csd) {
		struct sf_csd csd;
		char human[32];

		if (sf_decode_csd(dev->type, dev->csd, &csd, NULL, 0) == SF_OK)
			printf("CSD: capacity=%s structure=%u crc=%s\n",
			       sf_size_human(csd.capacity_bytes, human,
					     sizeof(human)),
			       csd.structure, csd.crc_ok ? "ok" : "BAD");
	}
	if (dev->has_scr) {
		struct sf_scr scr;

		if (sf_decode_scr(dev->scr, &scr, NULL, 0) == SF_OK)
			printf("SCR: spec=%s bus=0x%X\n",
			       sf_sd_spec_name(scr.spec), scr.bus_widths);
	}
}

static int rescue_get(struct repl *r, const char *name)
{
	struct sf_device *dev = &r->dev;
	uint8_t buf[512];
	uint32_t r1 = 0;
	const uint8_t *data = NULL;
	size_t data_len = 0;

	if (!strcmp(name, "cid") && dev->has_cid) {
		data = dev->cid;
		data_len = 16;
	} else if (!strcmp(name, "csd") && dev->has_csd) {
		data = dev->csd;
		data_len = 16;
	} else if (!strcmp(name, "scr") && dev->has_scr) {
		data = dev->scr;
		data_len = 8;
	} else if (!strcmp(name, "ssr") && dev->has_ssr) {
		data = dev->ssr;
		data_len = 64;
	} else if (!strcmp(name, "status")) {
		if (sf_sd_send_status(r->t, &r->state, &r1, NULL, 0) == SF_OK) {
			struct sf_r1_status st;

			sf_r1_decode(r1, &st);
			printf("R1=0x%08X state=%s ready=%u error=%u\n", r1,
			       sf_r1_state_name(st.state), st.ready_for_data,
			       st.error);
		} else {
			printf("CMD13 failed\n");
		}
		return SF_OK;
	} else if (!strcmp(name, "sd-status")) {
		if (sf_sd_read_register(r->t, &r->state, true, 13, 0, buf, 64,
					 NULL, 0) != SF_OK) {
			printf("ACMD13 failed\n");
			return SF_EIO;
		}
		data = buf;
		data_len = 64;
	} else if (!strcmp(name, "ocr")) {
		struct sf_cmd cmd;
		struct sf_response resp;

		memset(&cmd, 0, sizeof(cmd));
		cmd.index = 58;
		cmd.resp = SF_RESP_R3;
		if (sf_transport_exec(r->t, &cmd, &resp) != SF_OK) {
			printf("CMD58 failed\n");
			return SF_EIO;
		}
		memcpy(buf, resp.extra, 4);
		data = buf;
		data_len = 4;
	} else {
		printf("Register not cached or unknown: %s\n", name);
		return SF_EINVAL;
	}
	sf_hex_dump(stdout, data, data_len, 0);
	return SF_OK;
}

static int rescue_read(struct repl *r, uint64_t lba, uint64_t count)
{
	uint8_t *buf;
	size_t total;
	int rc;

	if (count == 0 || count > 4096) {
		printf("Count must be 1..4096\n");
		return SF_EINVAL;
	}
	if (count > SIZE_MAX / r->state.block_size)
		return SF_ERANGE;
	total = (size_t)count * r->state.block_size;
	buf = malloc(total);
	if (!buf)
		return SF_ENOMEM;
	rc = sf_card_read_blocks(r->t, &r->state, lba, buf, (size_t)count, NULL,
				 0);
	if (rc != SF_OK) {
		printf("Read failed at LBA %llu: %s\n",
		       (unsigned long long)lba, sf_strerror(rc));
		free(buf);
		return rc;
	}
	for (uint64_t i = 0; i < count; i++) {
		printf("LBA %llu\n", (unsigned long long)(lba + i));
		sf_hex_dump(stdout, buf + i * r->state.block_size,
			    r->state.block_size, lba + i);
	}
	free(buf);
	return SF_OK;
}

static void rescue_help(void)
{
	printf("\nRescue commands:\n"
	       "  help                 this help\n"
	       "  init [sd|mmc]        reinitialize the card\n"
	       "  identify | info      show cached CID/CSD/SCR\n"
	       "  get REG              cid, csd, scr, ocr, status, sd-status, ssr\n"
	       "  read LBA [COUNT]     read blocks and hex-dump\n"
	       "  diag [CHECK] [--quick] [--delay MS]\n"
	       "  trace FILE | off     JSONL protocol trace\n"
	       "  pinmux show|apply|restore\n"
	       "  raw CMD ARG [LEN]    send one command (asks YES); CMD56 read + 512\n"
	       "  history              show command history\n"
	       "  quit | exit\n"
	       "\nAll rescue operations are read-only. There is no write path.\n");
}

static int rescue_init(struct repl *r, bool mmc)
{
	struct sf_init_options opts;
	char err[SF_ERRLEN] = "";
	int rc;

	memset(&opts, 0, sizeof(opts));
	opts.read_cid_csd = true;
	opts.init_timeout_ms = 5000;
	opts.mmc = mmc;
	rc = mmc ? sf_mmc_spi_init(r->t, &opts, &r->state, err, sizeof(err))
		 : sf_sd_spi_init(r->t, &opts, &r->state, err, sizeof(err));
	if (rc != SF_OK) {
		printf("Initialization failed: %s\n",
		       err[0] ? err : sf_strerror(rc));
		return rc;
	}
	printf("Card initialized (%s, %s addressing, %llu bytes).\n",
	       r->state.mmc ? "MMC" : "SD",
	       r->state.block_addressed ? "block" : "byte",
	       (unsigned long long)r->state.capacity_bytes);
	refresh_device(r);
	return SF_OK;
}

static void rescue_pinmux(struct repl *r, const struct sf_platform_profile *p,
			  const char *arg)
{
	bool restore = sf_equals_ci(arg, "restore");
	bool apply = sf_equals_ci(arg, "apply");
	char err[SF_ERRLEN] = "";
	int rc;

	if (!p) {
		printf("No platform profile detected.\n");
		return;
	}
	if ((apply || restore) && !r->cli->yes) {
		printf("Pinmux writes need --yes at startup. Use "
		       "'sdforge --yes --spi rescue'.\n");
		return;
	}
	if (!apply && !restore) {
		printf("Pinmux values for %s (dry run):\n", p->id);
		for (size_t i = 0; i < 2 && p->pinmux_known; i++)
			printf("  [%zu] 0x%08lx <- 0x%08x (restore 0x%08x)\n",
			       i, p->pinmux_addr[i], p->pinmux_set[i],
			       p->pinmux_restore[i]);
	} else {
		printf("Writing pinmux for %s. Make sure the target is not "
		       "mounted or carrying root.\n", p->id);
	}
	rc = sf_platform_pinmux_apply(p, restore, apply, true, err, sizeof(err));
	if (rc != SF_OK)
		printf("pinmux: %s\n", err[0] ? err : sf_strerror(rc));
}

static int rescue_command(struct repl *r, char *line)
{
	char *argv[8];
	int argc = 0;
	char *save = NULL;
	char *tok;

	for (tok = strtok_r(line, " \t", &save); tok && argc < 8;
	     tok = strtok_r(NULL, " \t", &save))
		argv[argc++] = tok;
	if (argc == 0)
		return 0;
	if (!strcmp(argv[0], "quit") || !strcmp(argv[0], "exit"))
		return 1;
	if (!strcmp(argv[0], "help")) {
		rescue_help();
		return 0;
	}
	if (!strcmp(argv[0], "history")) {
		for (size_t i = 0; i < r->history_count; i++)
			printf("%4zu  %s\n", i + 1, r->history[i]);
		return 0;
	}
	if (!strcmp(argv[0], "init")) {
		rescue_init(r, argc > 1 && sf_equals_ci(argv[1], "mmc"));
		return 0;
	}
	if (!strcmp(argv[0], "identify") || !strcmp(argv[0], "info")) {
		rescue_identify(r);
		return 0;
	}
	if (!strcmp(argv[0], "get")) {
		if (argc < 2) {
			printf("usage: get REG\n");
			return 0;
		}
		rescue_get(r, argv[1]);
		return 0;
	}
	if (!strcmp(argv[0], "read") || !strcmp(argv[0], "dump")) {
		uint64_t lba, count = 1;

		if (argc < 2 || sf_parse_u64(argv[1], &lba) != SF_OK) {
			printf("usage: read LBA [COUNT]\n");
			return 0;
		}
		if (argc > 2 && sf_parse_u64(argv[2], &count) != SF_OK)
			count = 1;
		rescue_read(r, lba, count);
		return 0;
	}
	if (!strcmp(argv[0], "diag")) {
		struct sf_diag_options opts;
		struct sf_diag_report report;
		enum sf_diag_id id = SF_DIAG_ALL;
		char err[SF_ERRLEN] = "";

		memset(&opts, 0, sizeof(opts));
		opts.samples = 8;
		for (int i = 1; i < argc; i++) {
			if (!strcmp(argv[i], "--quick"))
				opts.quick = true;
			else if (!strcmp(argv[i], "--delay") && i + 1 < argc) {
				uint64_t v;

				if (sf_parse_u64(argv[++i], &v) == SF_OK)
					opts.delay_ms = (unsigned)v;
			} else if (sf_equals_ci(argv[i], "capacity"))
				id = SF_DIAG_CAPACITY;
			else if (sf_equals_ci(argv[i], "registers"))
				id = SF_DIAG_REGISTERS;
			else if (sf_equals_ci(argv[i], "stability"))
				id = SF_DIAG_STABILITY;
			else if (sf_equals_ci(argv[i], "latency"))
				id = SF_DIAG_LATENCY;
			else if (sf_equals_ci(argv[i], "fingerprint"))
				id = SF_DIAG_FINGERPRINT;
		}
		refresh_device(r);
		sf_diag_report_init(&report, id, sf_diag_id_name(id));
		sf_diag_run(r->t, &r->dev, &r->state, r->cli->db, id, &opts,
			    &report, err, sizeof(err));
		sf_diag_report_print(&report, stdout);
		sf_diag_report_free(&report);
		return 0;
	}
	if (!strcmp(argv[0], "trace")) {
		char err[SF_ERRLEN] = "";

		if (argc < 2) {
			printf("usage: trace FILE | trace off\n");
			return 0;
		}
		if (r->cli->trace) {
			sf_trace_close(r->cli->trace);
			r->cli->trace = NULL;
		}
		sf_transport_set_trace(r->t, NULL);
		if (sf_equals_ci(argv[1], "off")) {
			printf("trace disabled\n");
			return 0;
		}
		r->cli->trace = sf_trace_open(argv[1], sf_transport_name(r->t),
					      err, sizeof(err));
		if (!r->cli->trace) {
			printf("%s\n", err);
			return 0;
		}
		sf_transport_set_trace(r->t, r->cli->trace);
		printf("tracing to %s\n", argv[1]);
		return 0;
	}
	if (!strcmp(argv[0], "pinmux")) {
		const struct sf_platform_profile *p = sf_platform_detect();

		rescue_pinmux(r, p, argc > 1 ? argv[1] : "show");
		return 0;
	}
	if (!strcmp(argv[0], "raw")) {
		struct sf_cmd cmd;
		struct sf_response resp;
		uint64_t index, arg = 0, len = 0;
		uint8_t *data = NULL;

		if (argc < 2 || sf_parse_u64(argv[1], &index) != SF_OK ||
		    index > 63) {
			printf("usage: raw CMD [ARG] [LEN]\n");
			return 0;
		}
		if (argc > 2 && sf_parse_u64(argv[2], &arg) != SF_OK) {
			printf("invalid argument\n");
			return 0;
		}
		if (argc > 3 && sf_parse_u64(argv[3], &len) != SF_OK) {
			printf("invalid length\n");
			return 0;
		}
		if (len && (index != 56 || !(arg & 1) || len != 512)) {
			printf("raw data reads are limited to CMD56 read "
			       "direction with length 512\n");
			return 0;
		}
		{
			char answer[16];

			if (read_line(r, "Raw command may change card state. "
					 "Type YES: ", answer,
				      sizeof(answer)) != 1 ||
			    strcmp(answer, "YES") != 0) {
				printf("cancelled\n");
				return 0;
			}
		}
		memset(&cmd, 0, sizeof(cmd));
		cmd.index = (uint8_t)index;
		cmd.arg = (uint32_t)arg;
		cmd.resp = (index == 13) ? SF_RESP_R2 : SF_RESP_R1;
		if (len) {
			data = malloc(512);
			if (!data)
				return 0;
			cmd.dir = SF_DATA_READ;
			cmd.block_size = 512;
			cmd.block_count = 1;
			cmd.data = data;
		}
		if (sf_transport_exec(r->t, &cmd, &resp) != SF_OK) {
			printf("command failed\n");
		} else {
			struct sf_r1_status st;

			sf_r1_decode(resp.r1, &st);
			printf("R1=0x%08X state=%s\n", resp.r1,
			       sf_r1_state_name(st.state));
			if (data)
				sf_hex_dump(stdout, data, 512, 0);
		}
		free(data);
		return 0;
	}
	printf("Unknown command '%s'. Type 'help'.\n", argv[0]);
	return 0;
}

int sf_cmd_rescue(struct sf_cli *cli, int argc, char **argv)
{
	struct repl r;
	char err[SF_ERRLEN] = "";
	struct sf_transport_config cfg;
	int rc;

	SF_UNUSED(argc);
	SF_UNUSED(argv);
	memset(&r, 0, sizeof(r));
	r.cli = cli;
	sf_cli_load_db(cli);
	cli->spi = true;
	memset(&cfg, 0, sizeof(cfg));
	cfg.device = "-";
	cfg.timeout_ms = cli->timeout_ms;
	cfg.spi.chardev = cli->chardev;
	cfg.spi.clk_delay_us = cli->clk_delay_us;
	sf_strlcpy(cfg.spi.chip, cli->chip, sizeof(cfg.spi.chip));
	rc = sf_cli_resolve_pins(cli, &cfg, err, sizeof(err));
	if (rc != SF_OK) {
		fprintf(stderr, "sdforge: %s\n", err);
		return rc;
	}
	rc = sf_transport_open(SF_TRANSPORT_SPI_GPIO, &cfg, &r.t, err,
			      sizeof(err));
	if (rc != SF_OK) {
		fprintf(stderr, "sdforge: %s\n", err);
		return rc;
	}
	sf_transport_set_trace(r.t, cli->trace);
	if (sf_cli_spi_initialize(cli, r.t, &r.state, err, sizeof(err)) != SF_OK) {
		fprintf(stderr, "sdforge: initialization failed: %s\n", err);
		sf_transport_close(r.t);
		return SF_EIO;
	}
	refresh_device(&r);
	printf("SDForge %s rescue shell (%s, %s)\n", SF_VERSION,
	       sf_transport_name(r.t), r.state.mmc ? "MMC" : "SD");
	printf("Read-only. Type 'help' for commands, 'quit' to exit.\n");
	{
		const char *home = getenv("HOME");

		if (home)
			snprintf(r.history_path, sizeof(r.history_path),
				 "%s/.sdforge_history", home);
	}
	history_load(&r);
	tty_enter(&r);
	for (;;) {
		char line[1024];
		int got = read_line(&r, "sdforge> ", line, sizeof(line));

		if (got <= 0) {
			if (got < 0)
				continue;
			break;
		}
		history_add(&r, line);
		if (rescue_command(&r, line))
			break;
	}
	tty_leave(&r);
	history_save(&r);
	for (size_t i = 0; i < r.history_count; i++)
		free(r.history[i]);
	free(r.history);
	sf_transport_close(r.t);
	return SF_OK;
}
