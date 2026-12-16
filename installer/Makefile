CC ?= cc
CFLAGS ?= -O2
CPPFLAGS ?=
CPPFLAGS += -Iinclude -I../build
RELEASE_CONF = ../config/release.conf
DISTRO_VERSION := $(shell sed -n 's/^DISTRO_VERSION="\([0-9][0-9.]*\)"$$/\1/p' $(RELEASE_CONF))
ifeq ($(DISTRO_VERSION),)
$(error DISTRO_VERSION is missing or invalid in $(RELEASE_CONF))
endif
CPPFLAGS += -DTT_VERSION=\"$(DISTRO_VERSION)\"
WARNINGS = -Wall -Wextra -Wpedantic -Werror -Wconversion -Wshadow -Wformat=2
TARGET = tt-installer
ROOT := $(abspath ..)
TMOS_DATA_ROOT ?= $(abspath $(ROOT)/../TMOS-data)
BUILD_DIR ?= $(TMOS_DATA_ROOT)/tools/installer
TARGET := $(BUILD_DIR)/$(TARGET)
SOURCES = src/main.c ../build/cli_core.c
TEST_TARGET = $(BUILD_DIR)/test-installer
TEST_SOURCES = tests/test_installer.c

.PHONY: all clean test

all: $(TARGET)

$(BUILD_DIR):
	mkdir -p $@

$(TARGET): $(SOURCES) ../build/cli_core.h include/installer.h $(RELEASE_CONF) | $(BUILD_DIR)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(WARNINGS) -std=c17 -D_POSIX_C_SOURCE=200809L -o $@ $(SOURCES)

$(TEST_TARGET): $(TEST_SOURCES) src/main.c ../build/cli_core.c ../build/cli_core.h include/installer.h $(RELEASE_CONF) | $(BUILD_DIR)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(WARNINGS) -std=c17 -D_POSIX_C_SOURCE=200809L -o $@ $(TEST_SOURCES) ../build/cli_core.c -lutil

test: $(TEST_TARGET)
	$(TEST_TARGET)
	bash ../tests/test-install-dnf-progress.sh

clean:
	rm -f $(TARGET) $(TEST_TARGET)
