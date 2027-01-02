# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Chris <goabonga@pm.me>

CC      ?= cc
ifeq ($(origin CXX),default)
CXX := $(if $(findstring clang,$(CC)),clang++,g++)
endif
PKG_CONFIG ?= pkg-config
# libsbc encodes the audio sent to Bluetooth headsets and speakers.
SBC_CFLAGS := $(shell $(PKG_CONFIG) --cflags sbc)
SBC_LIBS   := $(shell $(PKG_CONFIG) --libs sbc) -lm
CPPFLAGS += -D_GNU_SOURCE $(SBC_CFLAGS)
CFLAGS  ?= -O2
# Pass WERROR= to build with warnings only (what a package build does).
WERROR  ?= -Werror
CFLAGS  += -std=c11 -Wall -Wextra -Wpedantic $(WERROR) -Iinclude
CXXFLAGS ?= -O2
CXXFLAGS += -std=c++11 -Wall -Wextra -Wpedantic $(WERROR) -Iinclude
# json-c holds the parsed configuration, which toml11 reads through a small
# C++ bridge; CXXLIBS is the C++ runtime for the programs linked by $(CC).
JSON_CFLAGS := $(shell $(PKG_CONFIG) --cflags json-c)
JSON_LIBS   := $(shell $(PKG_CONFIG) --libs json-c)
CXXLIBS     ?= -lstdc++
PREFIX  ?= /usr/local
SYSCONFDIR ?= /etc
NCURSES_CFLAGS := $(shell $(PKG_CONFIG) --cflags ncursesw)
NCURSES_LIBS   := $(shell $(PKG_CONFIG) --libs ncursesw)

# ctui provides the interface components. CTUI_DIR=path (command line or
# environment) selects that checkout, built on demand, to develop against a
# local ctui; otherwise an installed ctui.pc is used, else the sibling
# checkout ../ctui.
CTUI_DIR ?= ../ctui
ifneq ($(origin CTUI_DIR),file)
CTUI_LOCAL := yes
else ifneq ($(shell $(PKG_CONFIG) --exists ctui && echo yes),yes)
CTUI_LOCAL := yes
endif
ifdef CTUI_LOCAL
CTUI_CFLAGS := -I$(CTUI_DIR)/include $(NCURSES_CFLAGS)
CTUI_LIBS   := $(CTUI_DIR)/build/libctui.a -lm $(NCURSES_LIBS)
CTUI_DEP    := $(CTUI_DIR)/build/libctui.a
else
CTUI_CFLAGS := $(shell $(PKG_CONFIG) --cflags ctui) $(NCURSES_CFLAGS)
CTUI_LIBS   := $(shell $(PKG_CONFIG) --libs ctui) $(NCURSES_LIBS)
CTUI_DEP    :=
endif
# The ALSA plugin that plays through the daemon.
ALSA_CFLAGS := $(shell $(PKG_CONFIG) --cflags alsa)
ALSA_LIBS   := $(shell $(PKG_CONFIG) --libs alsa)
PLUGIN      := libasound_module_pcm_bluetooth.so
ALSA_PLUGIN_DIR ?= $(PREFIX)/lib/alsa-lib
# Configuration for sound servers, installed for the user to copy.
DATADIR ?= $(PREFIX)/share/bluetooth-gpd
SANITIZE ?= address,undefined
SOURCES := $(wildcard src/*.c src/*.cpp alsa/*.c include/*.h tests/*.c)
HEADERS := $(wildcard include/*.h)
BUILD   := build

CORE    := device store mgmt hog sdp hfp sco streams voice avdtp avrcp audio ipc ipc_server ipc_client daemon
CORE_C  := $(CORE:%=src/%.c)
LIB_OBJ := $(CORE:%=$(BUILD)/%.o)
LIB     := $(BUILD)/libbgpd.a
TESTS   := $(patsubst tests/%.c,$(BUILD)/%,$(wildcard tests/test_*.c))

.PHONY: all help test format format-check lint clean install uninstall

all: $(BUILD)/bluetooth $(BUILD)/bluetooth-daemon $(BUILD)/$(PLUGIN) ## Build the interface, the daemon and the ALSA plugin (default target).

# The core modules form a static library, shared by every executable.
$(LIB): $(LIB_OBJ)
	rm -f $@
	$(AR) rcs $@ $^

UI_OBJ := $(BUILD)/ui.o $(BUILD)/help.o $(BUILD)/config.o $(BUILD)/toml_bridge.o

$(BUILD)/bluetooth: $(BUILD)/main.o $(UI_OBJ) $(LIB) $(CTUI_DEP)
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ $(BUILD)/main.o $(UI_OBJ) $(LIB) $(CTUI_LIBS) $(JSON_LIBS) $(CXXLIBS)

$(BUILD)/bluetooth-daemon: $(BUILD)/daemon_main.o $(LIB)
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ $(BUILD)/daemon_main.o $(LIB) -lutil $(SBC_LIBS)

$(BUILD)/$(PLUGIN): alsa/pcm_bluetooth.c | $(BUILD)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(ALSA_CFLAGS) -fPIC -DPIC -shared $(LDFLAGS) -o $@ $< $(ALSA_LIBS)

$(BUILD)/%.o: src/%.c $(HEADERS) | $(BUILD)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(CTUI_CFLAGS) $(JSON_CFLAGS) -c -o $@ $<

$(BUILD)/toml_bridge.o: src/toml_bridge.cpp include/toml_bridge.h | $(BUILD)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) $(JSON_CFLAGS) -c -o $@ $<

$(BUILD):
	mkdir -p $@

$(CTUI_DIR)/build/libctui.a:
	$(MAKE) -C $(CTUI_DIR) build/libctui.a

# Unit tests, built with the address and undefined behaviour sanitizers.
# -fno-pie -no-pie: on linux-hardened a PIE lands inside the ASan shadow
# range. Disable the sanitizers with `make test SANITIZE=` where the
# platform rejects them.
test: all $(TESTS) ## Build and run the unit tests.
	@for t in $(TESTS); do echo $$t; $$t $(BUILD)/bluetooth || exit 1; done
	sh tests/test-install.sh

$(BUILD)/test_%: tests/test_%.c $(CORE_C) $(HEADERS) | $(BUILD)
	$(CC) $(CPPFLAGS) $(CFLAGS) -g -fno-pie -no-pie $(if $(SANITIZE),-fsanitize=$(SANITIZE) -fno-sanitize-recover=all) \
		$(LDFLAGS) -o $@ $< $(CORE_C) -lutil $(SBC_LIBS)

# The plugin test loads the plugin in another process, through ALSA.
$(BUILD)/test_alsa: tests/test_alsa.c $(CORE_C) $(HEADERS) $(BUILD)/$(PLUGIN) | $(BUILD)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(ALSA_CFLAGS) -g -fno-pie -no-pie $(if $(SANITIZE),-fsanitize=$(SANITIZE) -fno-sanitize-recover=all) \
		$(LDFLAGS) -o $@ $< $(CORE_C) $(ALSA_LIBS) -lutil $(SBC_LIBS)

# The configuration test links the parser and its toml11 bridge.
$(BUILD)/test_config: tests/test_config.c src/config.c $(BUILD)/toml_bridge.o $(HEADERS) $(CTUI_DEP) | $(BUILD)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(CTUI_CFLAGS) $(JSON_CFLAGS) -g -fno-pie -no-pie $(if $(SANITIZE),-fsanitize=$(SANITIZE) -fno-sanitize-recover=all) \
		$(LDFLAGS) -o $@ $< src/config.c $(BUILD)/toml_bridge.o $(CTUI_LIBS) $(JSON_LIBS) $(CXXLIBS)

# The shortcuts dialog test links the dialog and ctui.
$(BUILD)/test_help: tests/test_help.c src/help.c src/config.c $(BUILD)/toml_bridge.o $(HEADERS) $(CTUI_DEP) | $(BUILD)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(CTUI_CFLAGS) $(JSON_CFLAGS) -g -fno-pie -no-pie $(if $(SANITIZE),-fsanitize=$(SANITIZE) -fno-sanitize-recover=all) \
		$(LDFLAGS) -o $@ $< src/help.c src/config.c $(BUILD)/toml_bridge.o $(CTUI_LIBS) $(JSON_LIBS) $(CXXLIBS)

# The interface test links the interface and ctui, and draws on /dev/null.
$(BUILD)/test_ui_client: tests/test_ui_client.c src/ui.c src/help.c src/config.c $(BUILD)/toml_bridge.o $(CORE_C) $(HEADERS) $(CTUI_DEP) | $(BUILD)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(CTUI_CFLAGS) $(JSON_CFLAGS) -g -fno-pie -no-pie $(if $(SANITIZE),-fsanitize=$(SANITIZE) -fno-sanitize-recover=all) \
		$(LDFLAGS) -o $@ $< src/ui.c src/help.c src/config.c $(BUILD)/toml_bridge.o $(CORE_C) $(CTUI_LIBS) $(JSON_LIBS) $(CXXLIBS) -lutil $(SBC_LIBS)

format: ## Format the sources with clang-format.
	clang-format -i $(SOURCES)

format-check: ## Check the formatting without modifying files.
	clang-format --dry-run -Werror $(SOURCES)

lint: $(CTUI_DEP) ## Analyse the sources with clang-tidy.
	clang-tidy --quiet $(filter %.c,$(SOURCES)) -- -std=c11 -Iinclude $(CPPFLAGS) $(ALSA_CFLAGS) $(CTUI_CFLAGS) $(JSON_CFLAGS)
	clang-tidy --quiet $(filter %.cpp,$(SOURCES)) -- -std=c++11 -Iinclude $(CPPFLAGS) $(JSON_CFLAGS)

install: all ## Install under PREFIX, honouring DESTDIR.
	install -Dm755 $(BUILD)/bluetooth $(DESTDIR)$(PREFIX)/bin/bluetooth
	install -Dm755 $(BUILD)/bluetooth-daemon $(DESTDIR)$(PREFIX)/bin/bluetooth-daemon
	install -Dm755 $(BUILD)/$(PLUGIN) $(DESTDIR)$(ALSA_PLUGIN_DIR)/$(PLUGIN)
	install -Dm644 alsa/99-bluetooth.conf $(DESTDIR)$(SYSCONFDIR)/alsa/conf.d/99-bluetooth.conf
	install -Dm644 pipewire/50-bluetooth.conf $(DESTDIR)$(DATADIR)/pipewire/50-bluetooth.conf
	install -Dm644 pulse/bluetooth.pa $(DESTDIR)$(DATADIR)/pulse/bluetooth.pa
	sed 's|@BINDIR@|$(PREFIX)/bin|' systemd/bluetooth-daemon.service.in > $(BUILD)/bluetooth-daemon.service
	install -Dm644 $(BUILD)/bluetooth-daemon.service $(DESTDIR)$(PREFIX)/lib/systemd/system/bluetooth-daemon.service
	install -Dm644 udev/71-bluetooth-uhid.rules $(DESTDIR)$(PREFIX)/lib/udev/rules.d/71-bluetooth-uhid.rules
	install -Dm644 sysusers/bluetooth-daemon.conf $(DESTDIR)$(PREFIX)/lib/sysusers.d/bluetooth-daemon.conf
	install -Dm644 modules-load/bluetooth-daemon.conf $(DESTDIR)$(PREFIX)/lib/modules-load.d/bluetooth-daemon.conf
	install -Dm644 doc/bluetooth.1 $(DESTDIR)$(PREFIX)/share/man/man1/bluetooth.1
	install -Dm644 doc/bluetooth-daemon.8 $(DESTDIR)$(PREFIX)/share/man/man8/bluetooth-daemon.8
ifeq ($(DESTDIR),)
	# Create the user, load uhid and apply the udev rule at once; a failure
	# (no systemd, not root) only means these steps are left to the user.
	-systemd-sysusers
	-modprobe uhid
	-udevadm control --reload
	-setfacl -b /dev/uhid
	-udevadm trigger /dev/uhid
	-systemctl daemon-reload
endif

uninstall: ## Remove the files installed under PREFIX.
	rm -f $(DESTDIR)$(PREFIX)/bin/bluetooth $(DESTDIR)$(PREFIX)/bin/bluetooth-daemon
	rm -f $(DESTDIR)$(ALSA_PLUGIN_DIR)/$(PLUGIN)
	rm -f $(DESTDIR)$(SYSCONFDIR)/alsa/conf.d/99-bluetooth.conf
	rm -f $(DESTDIR)$(DATADIR)/pipewire/50-bluetooth.conf
	rm -f $(DESTDIR)$(DATADIR)/pulse/bluetooth.pa
	-rmdir $(DESTDIR)$(DATADIR)/pipewire $(DESTDIR)$(DATADIR)/pulse $(DESTDIR)$(DATADIR) 2>/dev/null
	rm -f $(DESTDIR)$(PREFIX)/lib/systemd/system/bluetooth-daemon.service
	rm -f $(DESTDIR)$(PREFIX)/lib/udev/rules.d/71-bluetooth-uhid.rules
	rm -f $(DESTDIR)$(PREFIX)/lib/sysusers.d/bluetooth-daemon.conf
	rm -f $(DESTDIR)$(PREFIX)/lib/modules-load.d/bluetooth-daemon.conf
	rm -f $(DESTDIR)$(PREFIX)/share/man/man1/bluetooth.1
	rm -f $(DESTDIR)$(PREFIX)/share/man/man8/bluetooth-daemon.8
ifeq ($(DESTDIR),)
	-udevadm control --reload
	-systemctl daemon-reload
endif

clean: ## Remove build artifacts.
	rm -rf $(BUILD)

help: ## Show the targets and the build options.
	@printf 'Usage: make [target] [VARIABLE=value ...]\n\nTargets:\n'
	@awk 'BEGIN {FS = ":.*## "} /^[a-zA-Z_-]+:.*## / {printf "  %-16s %s\n", $$1, $$2}' $(MAKEFILE_LIST)
	@printf '\nOptions:\n'
	@printf '  %-16s %s\n' \
		'CC' 'C compiler (default: cc).' \
		'CXX' 'C++ compiler of the toml11 bridge (g++, or clang++ with CC=clang).' \
		'CFLAGS' 'C compiler flags (default: -O2 plus the required C11 flags).' \
		'CXXFLAGS' 'C++ compiler flags (default: -O2 plus the required C++11 flags).' \
		'CPPFLAGS' 'Preprocessor flags; the libsbc flags are added.' \
		'LDFLAGS' 'Linker flags.' \
		'CXXLIBS' 'C++ runtime linked into the interface (default: -lstdc++).' \
		'WERROR' 'Flag turning warnings into errors (default: -Werror; empty keeps them warnings).' \
		'PKG_CONFIG' 'pkg-config executable (default: pkg-config).' \
		'CTUI_DIR' 'ctui checkout to build against (default: the installed ctui, else ../ctui).' \
		'PREFIX' 'Installation prefix (default: /usr/local).' \
		'SYSCONFDIR' 'Configuration directory of the ALSA definitions (default: /etc).' \
		'ALSA_PLUGIN_DIR' 'Directory of the ALSA plugin (default: PREFIX/lib/alsa-lib).' \
		'DESTDIR' 'Installation staging directory.' \
		'SANITIZE' 'Test sanitizers (default: address,undefined; empty disables them).'
