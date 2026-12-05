# SDForge build system.
# Portable C11, no external runtime dependencies.
#
#   make                 build build/sdforge
#   make test            unit tests + CLI integration tests
#   make check           rebuild with ASan/UBSan and run tests
#   make static          clean static build
#   make install         install to $(DESTDIR)$(PREFIX)
#   make CROSS_COMPILE=arm-linux-gnueabihf-   cross build
#
# SPDX-License-Identifier: GPL-2.0-only

PREFIX ?= /usr/local
DESTDIR ?=
BUILD_DIR ?= build

ifeq ($(origin CC),default)
CC := $(CROSS_COMPILE)gcc
endif

OPT ?= -O2 -g
WARN := -Wall -Wextra -Wpedantic -Wshadow -Wformat=2 -Wstrict-prototypes \
        -Wmissing-prototypes -Wvla -Wpointer-arith -Wcast-qual \
        -Wno-unused-parameter
ALL_CFLAGS := $(OPT) $(WARN) $(CFLAGS) -std=c11 -D_GNU_SOURCE -Iinclude
CPPFLAGS += -MMD -MP
LDLIBS ?=

LIB_SRC := $(filter-out src/cli/%,$(wildcard src/*/*.c))
CLI_SRC := $(wildcard src/cli/*.c)
LIB_OBJ := $(LIB_SRC:%.c=$(BUILD_DIR)/obj/%.o)
CLI_OBJ := $(CLI_SRC:%.c=$(BUILD_DIR)/obj/%.o)
LIB := $(BUILD_DIR)/libsdforge.a
BIN := $(BUILD_DIR)/sdforge

UNIT_SRC := $(wildcard tests/unit/*.c)
UNIT_OBJ := $(UNIT_SRC:%.c=$(BUILD_DIR)/tests/%.o)
UNIT_BIN := $(BUILD_DIR)/tests/unit_tests

.PHONY: all clean test check install uninstall static help

all: $(BIN)

$(BIN): $(CLI_OBJ) $(LIB)
	@mkdir -p $(@D)
	$(CC) $(ALL_CFLAGS) $(LDFLAGS) -o $@ $(CLI_OBJ) $(LIB) $(LDLIBS)

$(LIB): $(LIB_OBJ)
	@mkdir -p $(@D)
	$(AR) rcs $@ $(LIB_OBJ)

$(BUILD_DIR)/obj/%.o: %.c
	@mkdir -p $(@D)
	$(CC) $(ALL_CFLAGS) $(CPPFLAGS) -c -o $@ $<

$(BUILD_DIR)/tests/%.o: %.c
	@mkdir -p $(@D)
	$(CC) $(ALL_CFLAGS) $(CPPFLAGS) -Itests -c -o $@ $<

$(UNIT_BIN): $(UNIT_OBJ) $(LIB)
	@mkdir -p $(@D)
	$(CC) $(ALL_CFLAGS) $(LDFLAGS) -o $@ $(UNIT_OBJ) $(LIB) $(LDLIBS)

test: $(BIN) $(UNIT_BIN)
	$(UNIT_BIN)
	SDFORGE_BIN=$(abspath $(BIN)) sh tests/cli.sh
	$(BIN) --selftest

check:
	rm -rf build/check
	$(MAKE) BUILD_DIR=build/check \
		OPT="-O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer" \
		LDFLAGS="-fsanitize=address,undefined" test

static:
	$(MAKE) clean
	$(MAKE) LDFLAGS="-static"

install: $(BIN)
	install -d $(DESTDIR)$(PREFIX)/bin
	install -m 0755 $(BIN) $(DESTDIR)$(PREFIX)/bin/sdforge
	install -d $(DESTDIR)$(PREFIX)/share/sdforge/database
	install -m 0644 database/*.tsv $(DESTDIR)$(PREFIX)/share/sdforge/database/

uninstall:
	rm -f $(DESTDIR)$(PREFIX)/bin/sdforge
	rm -rf $(DESTDIR)$(PREFIX)/share/sdforge

clean:
	rm -rf build

help:
	@sed -n '2,18p' Makefile

-include $(shell find $(BUILD_DIR)/obj $(BUILD_DIR)/tests -name '*.d' 2>/dev/null)
