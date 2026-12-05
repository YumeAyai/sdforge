/*
 * Built-in command knowledge base.
 *
 * The details here are a curated subset of the public SD Physical Layer
 * Simplified Specification and JEDEC eMMC standard. They are intentionally
 * conservative: when behaviour is vendor-specific or version-dependent, the
 * side_effects field says so. This table is not a substitute for the specs.
 *
 * SPDX-License-Identifier: GPL-2.0-only
 */
#include "sdforge/protocol.h"

#include <strings.h>

#include "sdforge/util.h"

#define ARG_RCA "RCA in bits 31:16"
#define ARG_LBA "block/byte address"
#define RESP_R1 "R1"
#define RESP_R1B "R1b"
#define RESP_R2 "R2 (16 bytes)"
#define RESP_R3 "R3 (OCR)"
#define RESP_R7 "R7 (R1 + echo)"

static const struct sf_cmd_info commands[] = {
	{ 0, false, "GO_IDLE_STATE", "Reset the card to idle state.",
	  "0", "R1 (SPI), no response (native)", "-", "SD 1.0+, MMC",
	  "CMD0 with CS low enters SPI mode; CRC 0x95 is required.",
	  "idle", "Aborts the current operation and resets protocol state.",
	  SF_CMD_RISK_STATE },
	{ 1, false, "SEND_OP_COND", "MMC initialization / OCR exchange.",
	  "OCR bits; HCS in bit 30 for SD (ACMD41 instead)", "R3 (native)",
	  "-", "MMC", "SPI R1 only; loop until bit0 clear.",
	  "idle", "Starts or continues initialization.", SF_CMD_RISK_STATE },
	{ 2, false, "ALL_SEND_CID", "Ask all cards to send their CID.",
	  "0", "R2 (native), R1 + 16 bytes (SPI)", "16 bytes CID",
	  "SD 1.0+, MMC", "SPI returns CID after R1.", "ready",
	  "Card enters identification state.", SF_CMD_RISK_STATE },
	{ 3, false, "SEND_RELATIVE_ADDR", "Publish a new RCA.",
	  "0", "R6 (native), R1 (SPI)", "-", "SD 1.0+, MMC",
	  "SPI: response is R1; RCA is not used on a single-card bus.",
	  "identification", "Assigns RCA; selects the card in some sequences.",
	  SF_CMD_RISK_STATE },
	{ 4, false, "SET_DSR", "Program the driver stage register.",
	  "DSR value", "no response", "-", "MMC", "Not used in SPI.",
	  "stand-by", "Rarely used; some cards ignore it.", SF_CMD_RISK_STATE },
	{ 5, false, "IO_SEND_OP_COND", "SDIO initialization.",
	  "OCR/control", "R4", "-", "SDIO", "SPI mode not defined.",
	  "idle", "Only meaningful for SDIO functions.", SF_CMD_RISK_STATE },
	{ 6, false, "SWITCH_FUNC", "Read or set SD bus/timing configuration.",
	  "mode [31], function group and value", "R1", "64-byte status",
	  "SD 1.1+", "SPI supports it; check the returned 512-bit status.",
	  "transfer", "Mode 1 can change bus width, timing and drive strength.",
	  SF_CMD_RISK_WRITE },
	{ 7, false, "SELECT_CARD", "Select a card by RCA.",
	  ARG_RCA, "R1b (native), R1 (SPI)", "-", "SD 1.0+, MMC",
	  "SPI ignores RCA and uses CS.", "stand-by", "Changes card state.",
	  SF_CMD_RISK_STATE },
	{ 8, false, "SEND_IF_COND", "Voltage/interface condition check (SD).",
	  "VHS [11:8], check pattern [7:0], e.g. 0x1aa", RESP_R7,
	  "-", "SD 2.0+", "SPI R7; legacy cards answer with illegal-command.",
	  "idle", "No persistent change. On MMC this opcode reads EXT_CSD.",
	  SF_CMD_RISK_SAFE },
	{ 9, false, "SEND_CSD", "Read the card-specific data register.",
	  ARG_RCA, RESP_R1, "16 bytes CSD", "SD 1.0+, MMC",
	  "SPI: R1 + 16 bytes.", "stand-by/transfer", "Read-only.",
	  SF_CMD_RISK_SAFE },
	{ 10, false, "SEND_CID", "Read the card identification register.",
	  ARG_RCA, RESP_R1, "16 bytes CID", "SD 1.0+, MMC",
	  "SPI: R1 + 16 bytes.", "stand-by/transfer", "Read-only.",
	  SF_CMD_RISK_SAFE },
	{ 11, false, "READ_DAT_UNTIL_STOP", "Read until CMD12.",
	  ARG_LBA, RESP_R1, "stream", "SD 1.0-2.0 (removed later)",
	  "Not used by SDForge.", "transfer", "Rarely supported on modern cards.",
	  SF_CMD_RISK_SAFE },
	{ 12, false, "STOP_TRANSMISSION", "Stop an open-ended transfer.",
	  "0", RESP_R1B, "-", "SD 1.0+, MMC", "Also ends CMD18/CMD25.",
	  "data", "Aborts the current data transfer.", SF_CMD_RISK_STATE },
	{ 13, false, "SEND_STATUS", "Read the 32-bit card status.",
	  ARG_RCA, RESP_R1, "-", "SD 1.0+, MMC", "SPI: R2 (two bytes).",
	  "all", "Read-only; the usual health probe.", SF_CMD_RISK_SAFE },
	{ 14, false, "BUSTEST_R", "Read back the bus test pattern.",
	  "0", RESP_R1, "64 bytes", "MMC", "Not used in SPI.",
	  "transfer", "Test mode command; avoid on production cards.",
	  SF_CMD_RISK_STATE },
	{ 15, false, "GO_INACTIVE_STATE", "Put the card into inactive state.",
	  ARG_RCA, "no response", "-", "SD 1.0+, MMC", "No SPI response.",
	  "stand-by", "Card leaves the bus until power cycle.", SF_CMD_RISK_STATE },
	{ 16, false, "SET_BLOCKLEN", "Set the block length in bytes.",
	  "block length", RESP_R1, "-", "SDSC, MMC",
	  "Required for SDSC byte-addressed reads.", "transfer",
	  "Changes the block length used by later commands.", SF_CMD_RISK_STATE },
	{ 17, false, "READ_SINGLE_BLOCK", "Read one block.",
	  ARG_LBA, RESP_R1, "one block", "SD 1.0+, MMC",
	  "Address is bytes for SDSC and blocks for SDHC/SDXC.",
	  "transfer", "Read-only.", SF_CMD_RISK_SAFE },
	{ 18, false, "READ_MULTIPLE_BLOCK", "Read consecutive blocks.",
	  ARG_LBA, RESP_R1, "N blocks until CMD12", "SD 1.0+, MMC",
	  "SDForge reads one block at a time and does not leave CMD18 open.",
	  "transfer", "Read-only, but must be terminated correctly.",
	  SF_CMD_RISK_SAFE },
	{ 19, false, "BUSTEST_W", "Send a bus test pattern.",
	  "0", RESP_R1, "64 bytes", "MMC", "Not used in SPI.",
	  "transfer", "Test mode command; avoid on production cards.",
	  SF_CMD_RISK_STATE },
	{ 20, false, "WRITE_DAT_UNTIL_STOP", "Write until CMD12.",
	  ARG_LBA, RESP_R1, "stream", "SD 1.0-2.0 (removed later)",
	  "Not implemented by SDForge.", "transfer", "Writes card data.",
	  SF_CMD_RISK_WRITE },
	{ 23, false, "SET_BLOCK_COUNT", "Set the number of blocks for the next transfer.",
	  "block count", RESP_R1, "-", "SD 2.0+, MMC", "SPI supported.",
	  "transfer", "Changes transfer bookkeeping, not card data.",
	  SF_CMD_RISK_STATE },
	{ 24, false, "WRITE_BLOCK", "Write one block.",
	  ARG_LBA, RESP_R1, "one block", "SD 1.0+, MMC", "Not implemented.",
	  "transfer", "Writes card data permanently.", SF_CMD_RISK_WRITE },
	{ 25, false, "WRITE_MULTIPLE_BLOCK", "Write consecutive blocks.",
	  ARG_LBA, RESP_R1, "N blocks until CMD12", "SD 1.0+, MMC",
	  "Not implemented.", "transfer", "Writes card data permanently.",
	  SF_CMD_RISK_WRITE },
	{ 26, false, "PROGRAM_CID", "Program the CID (one-time).",
	  "CID data", RESP_R1, "one block", "MMC", "Not implemented.",
	  "transfer", "Irreversible on most cards.", SF_CMD_RISK_DESTRUCTIVE },
	{ 27, false, "PROGRAM_CSD", "Program writable CSD fields.",
	  "CSD data", RESP_R1, "one block", "SD 1.0+, MMC", "Not implemented.",
	  "transfer", "Can change permanent protection and format fields.",
	  SF_CMD_RISK_DESTRUCTIVE },
	{ 28, false, "SET_WRITE_PROT", "Set a write-protect group.",
	  "address", RESP_R1, "-", "SD 1.0+, MMC", "Not implemented.",
	  "transfer", "Changes write protection.", SF_CMD_RISK_WRITE },
	{ 29, false, "CLR_WRITE_PROT", "Clear a write-protect group.",
	  "address", RESP_R1, "-", "SD 1.0+, MMC", "Not implemented.",
	  "transfer", "Changes write protection.", SF_CMD_RISK_WRITE },
	{ 30, false, "SEND_WRITE_PROT", "Read a write-protect bit.",
	  "address", RESP_R1, "one byte", "SD 1.0+, MMC", "Not implemented.",
	  "transfer", "Read-only.", SF_CMD_RISK_SAFE },
	{ 32, false, "ERASE_WR_BLK_START", "First erase block (SDSC/byte-addressed).",
	  "address", RESP_R1, "-", "SD 1.0+, MMC", "Not implemented.",
	  "transfer", "Sets erase range; harmless alone but often misused.",
	  SF_CMD_RISK_WRITE },
	{ 33, false, "ERASE_WR_BLK_END", "Last erase block (SDSC/byte-addressed).",
	  "address", RESP_R1, "-", "SD 1.0+, MMC", "Not implemented.",
	  "transfer", "Sets erase range; harmless alone but often misused.",
	  SF_CMD_RISK_WRITE },
	{ 35, false, "ERASE_GROUP_START", "First erase group (high capacity).",
	  "address", RESP_R1, "-", "SD 2.0+, MMC", "Not implemented.",
	  "transfer", "Sets erase range; harmless alone but often misused.",
	  SF_CMD_RISK_WRITE },
	{ 36, false, "ERASE_GROUP_END", "Last erase group (high capacity).",
	  "address", RESP_R1, "-", "SD 2.0+, MMC", "Not implemented.",
	  "transfer", "Sets erase range; harmless alone but often misused.",
	  SF_CMD_RISK_WRITE },
	{ 38, false, "ERASE", "Erase the previously selected range.",
	  "0", RESP_R1B, "-", "SD 1.0+, MMC", "Not implemented.",
	  "transfer", "Destroys data in the selected range.", SF_CMD_RISK_DESTRUCTIVE },
	{ 39, false, "FAST_IO", "Fast IO / register access.",
	  "register and data", "R4", "-", "MMC", "Not used in SPI.",
	  "transfer", "Vendor-specific use; avoid.", SF_CMD_RISK_VENDOR },
	{ 40, false, "GO_IRQ_STATE", "Enter interrupt mode.",
	  "0", "R5", "-", "MMC", "Not used in SPI.", "stand-by",
	  "Rarely supported; changes bus mode.", SF_CMD_RISK_STATE },
	{ 42, false, "LOCK_UNLOCK", "Set/clear card password and lock.",
	  "password and mode", RESP_R1, "one block for lock/unlock",
	  "SD 1.0+, MMC", "Not implemented.", "transfer",
	  "Can lock the card permanently if the password is lost.",
	  SF_CMD_RISK_DESTRUCTIVE },
	{ 52, false, "IO_RW_DIRECT", "SDIO direct register access.",
	  "function, address, data", "R5", "-", "SDIO", "Not used in SPI.",
	  "transfer", "SDIO only; not a memory-card command.", SF_CMD_RISK_VENDOR },
	{ 53, false, "IO_RW_EXTENDED", "SDIO block register access.",
	  "function, address, length", "R5", "N bytes", "SDIO",
	  "Not used in SPI.", "transfer", "SDIO only.", SF_CMD_RISK_VENDOR },
	{ 55, false, "APP_CMD", "Prefix for application-specific commands.",
	  ARG_RCA, RESP_R1, "-", "SD 1.0+, MMC", "Required before every ACMD.",
	  "transfer", "Marks the next command as an ACMD.", SF_CMD_RISK_STATE },
	{ 56, false, "GEN_CMD", "Vendor-specific general command.",
	  "direction [0], vendor bits", RESP_R1, "vendor-defined",
	  "Vendor-specific", "Used by some vendors for diagnostics.",
	  "transfer", "Semantics unknown; may change state or hang the card.",
	  SF_CMD_RISK_VENDOR },
	{ 58, false, "READ_OCR", "Read the OCR register (SPI mode).",
	  "0", RESP_R3, "4 bytes OCR", "SD SPI only", "SPI-only command.",
	  "idle/ready", "Read-only; CCS bit selects block addressing.",
	  SF_CMD_RISK_SAFE },
	{ 59, false, "CRC_ON_OFF", "Enable/disable SPI CRC checking.",
	  "bit0", RESP_R1, "-", "SD SPI only", "CRC is on after reset.",
	  "idle/ready", "Changes CRC policy for later frames.",
	  SF_CMD_RISK_STATE },

	{ 6, true, "SET_BUS_WIDTH", "Select 1-bit or 4-bit SD bus width.",
	  "width in bits 1:0 (0=1-bit, 2=4-bit)", RESP_R1, "-", "SD 1.0+",
	  "SPI has no bus-width change.", "transfer",
	  "Changes bus width; the host must reconfigure first.",
	  SF_CMD_RISK_STATE },
	{ 13, true, "SD_STATUS", "Read the 512-bit SD status.",
	  "0", RESP_R1, "64 bytes", "SD 1.1+", "SPI R2 + 64 bytes.",
	  "transfer", "Read-only; bus width and speed class live here.",
	  SF_CMD_RISK_SAFE },
	{ 22, true, "SEND_NUM_WR_BLOCKS", "Number of well-written blocks.",
	  "0", RESP_R1, "4 bytes", "SD 1.1+", "Rarely used.",
	  "transfer", "Read-only.", SF_CMD_RISK_SAFE },
	{ 23, true, "SET_WR_BLK_ERASE_COUNT", "Blocks to pre-erase before a write.",
	  "count", RESP_R1, "-", "SD 2.0+", "Not implemented.",
	  "transfer", "Affects later write performance, not data.",
	  SF_CMD_RISK_STATE },
	{ 41, true, "SD_SEND_OP_COND", "SD initialization / OCR negotiation.",
	  "HCS [30], S18R [24], XPC [28], OCR", RESP_R3, "-", "SD 2.0+",
	  "SPI R1; poll until bit0 clears.", "idle",
	  "Starts or continues initialization; may change supported voltage.",
	  SF_CMD_RISK_STATE },
	{ 42, true, "SET_CLR_CARD_DETECT", "Enable/disable internal pull-up on CD.",
	  "0 or 1", RESP_R1, "-", "SD 1.0+", "SPI supported.",
	  "transfer", "Changes electrical configuration only.", SF_CMD_RISK_STATE },
	{ 51, true, "SEND_SCR", "Read the SD configuration register.",
	  "0", RESP_R1, "8 bytes SCR", "SD 1.0+", "SPI R1 + 8 bytes.",
	  "transfer", "Read-only.", SF_CMD_RISK_SAFE },
};

const struct sf_cmd_info *sf_cmd_lookup(uint8_t index, bool app)
{
	size_t i;

	for (i = 0; i < SF_ARRAY_SIZE(commands); i++)
		if (commands[i].index == index && commands[i].app == app)
			return &commands[i];
	return NULL;
}

const struct sf_cmd_info *sf_cmd_lookup_name(const char *name)
{
	size_t i;

	if (!name)
		return NULL;
	for (i = 0; i < SF_ARRAY_SIZE(commands); i++)
		if (sf_equals_ci(commands[i].name, name))
			return &commands[i];
	return NULL;
}

const struct sf_cmd_info *sf_cmd_table(size_t *count)
{
	if (count)
		*count = SF_ARRAY_SIZE(commands);
	return commands;
}

const char *sf_cmd_name(uint8_t index, bool app)
{
	static _Thread_local char buf[16];
	const struct sf_cmd_info *info = sf_cmd_lookup(index, app);

	if (info)
		return info->name;
	snprintf(buf, sizeof(buf), "%s%u", app ? "ACMD" : "CMD", index);
	return buf;
}

const char *sf_cmd_risk_name(enum sf_cmd_risk risk)
{
	switch (risk) {
	case SF_CMD_RISK_SAFE:
		return "read-only";
	case SF_CMD_RISK_STATE:
		return "state-changing";
	case SF_CMD_RISK_WRITE:
		return "write";
	case SF_CMD_RISK_VENDOR:
		return "vendor";
	case SF_CMD_RISK_DESTRUCTIVE:
		return "destructive";
	default:
		return "unknown";
	}
}

bool sf_cmd_is_read_only(const struct sf_cmd_info *info)
{
	return info && info->risk == SF_CMD_RISK_SAFE;
}

int sf_cmd_search_kb(const char *query,
		  void (*cb)(const struct sf_cmd_info *info, void *user),
		  void *user)
{
	size_t i;
	int found = 0;

	if (!query || !*query || !cb)
		return 0;
	for (i = 0; i < SF_ARRAY_SIZE(commands); i++) {
		const struct sf_cmd_info *c = &commands[i];

		if (sf_contains_ci(c->name, query) ||
		    sf_contains_ci(c->summary, query) ||
		    sf_contains_ci(c->argument, query) ||
		    sf_contains_ci(c->side_effects, query) ||
		    sf_contains_ci(c->spi_note, query) ||
		    sf_contains_ci(c->state_note, query)) {
			cb(c, user);
			found++;
		}
	}
	return found;
}
