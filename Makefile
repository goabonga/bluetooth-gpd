#SPDX - License - Identifier : MIT
#Copyright(c) 2026 Chris < goabonga @pm.me>

CC      ?= cc
CFLAGS  ?= -O2
# Pass WERROR= to build with warnings only (what a package build does).
WERROR  ?= -Werror
CFLAGS  += -std=c11 -Wall -Wextra -Wpedantic $(WERROR) -D_GNU_SOURCE -Iinclude
PREFIX  ?= /usr/local
SYSCONFDIR ?= /etc
PKG_CONFIG ?= pkg-config
#libsbc encodes the audio sent to Bluetooth headsets and speakers.
SBC_CFLAGS := $(shell $(PKG_CONFIG) --cflags sbc)
SBC_LIBS   := $(shell $(PKG_CONFIG) --libs sbc) -lm
CFLAGS     += $(SBC_CFLAGS)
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
SOURCES := $(wildcard src/*.c alsa/*.c include/*.h tests/*.c)
BUILD   := build

CORE    := device store mgmt hog sdp hfp sco streams voice avdtp avrcp audio ipc ipc_server ipc_client daemon
CORE_C  := $(CORE:%=src/%.c)
LIB_OBJ := $(CORE:%=$(BUILD)/%.o)
LIB     := $(BUILD)/libbgpd.a
TESTS   := $(patsubst tests/%.c,$(BUILD)/%,$(wildcard tests/test_*.c))

.PHONY: help all test format format-check lint clean install uninstall

.DEFAULT_GOAL := all

help: ## List the make targets
	@awk -F':.*## ' '/^[a-z][a-z-]*:.*## /{printf "  %-20s %s\n", $$1, $$2}' $(MAKEFILE_LIST)

all: $(BUILD)/bluetooth $(BUILD)/bluetooth-daemon $(BUILD)/$(PLUGIN) ## Build everything

# The core modules form a static library, shared by every executable.
$(LIB): $(LIB_OBJ)
	rm -f $@
	$(AR) rcs $@ $^

$(BUILD)/bluetooth: $(BUILD)/main.o $(BUILD)/ui.o $(LIB) $(CTUI_DEP)
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ $(BUILD)/main.o $(BUILD)/ui.o $(LIB) $(CTUI_LIBS)

$(BUILD)/bluetooth-daemon: $(BUILD)/daemon_main.o $(LIB)
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ $(BUILD)/daemon_main.o $(LIB) -lutil $(SBC_LIBS)

$(BUILD)/$(PLUGIN): alsa/pcm_bluetooth.c | $(BUILD)
	$(CC) $(CFLAGS) $(ALSA_CFLAGS) -fPIC -DPIC -shared $(LDFLAGS) -o $@ $< $(ALSA_LIBS)

$(BUILD)/%.o: src/%.c $(wildcard include/*.h) | $(BUILD)
	$(CC) $(CFLAGS) $(CTUI_CFLAGS) -c -o $@ $<

$(BUILD):
	mkdir -p $@

$(CTUI_DIR)/build/libctui.a:
	$(MAKE) -C $(CTUI_DIR) build/libctui.a

# Unit tests, built with the address and undefined behaviour sanitizers.
# -fno-pie -no-pie: on linux-hardened a PIE lands inside the ASan shadow
# range. Disable the sanitizers with `make test SANITIZE=` where the
# platform rejects them.
test: all $(TESTS) ## Build and run the unit tests
	@for t in $(TESTS); do echo $$t; $$t $(BUILD)/bluetooth || exit 1; done

$(BUILD)/test_%: tests/test_%.c $(CORE_C) $(wildcard include/*.h) | $(BUILD)
	$(CC) $(CFLAGS) -g -fno-pie -no-pie $(if $(SANITIZE),-fsanitize=$(SANITIZE) -fno-sanitize-recover=all) \
		$(LDFLAGS) -o $@ $< $(CORE_C) -lutil $(SBC_LIBS)

# The plugin test loads the plugin in another process, through ALSA.
$(BUILD)/test_alsa: tests/test_alsa.c $(CORE_C) $(wildcard include/*.h) $(BUILD)/$(PLUGIN) | $(BUILD)
	$(CC) $(CFLAGS) $(ALSA_CFLAGS) -g -fno-pie -no-pie $(if $(SANITIZE),-fsanitize=$(SANITIZE) -fno-sanitize-recover=all) \
		$(LDFLAGS) -o $@ $< $(CORE_C) $(ALSA_LIBS) -lutil $(SBC_LIBS)

# The interface test links the interface and ctui, and draws on /dev/null.
$(BUILD)/test_ui_client: tests/test_ui_client.c src/ui.c $(CORE_C) $(wildcard include/*.h) $(CTUI_DEP) | $(BUILD)
	$(CC) $(CFLAGS) $(CTUI_CFLAGS) -g -fno-pie -no-pie $(if $(SANITIZE),-fsanitize=$(SANITIZE) -fno-sanitize-recover=all) \
		$(LDFLAGS) -o $@ $< src/ui.c $(CORE_C) $(CTUI_LIBS) -lutil $(SBC_LIBS)

format: ## Format the sources with clang-format
	clang-format -i $(SOURCES)

format-check: ## Fail when a source is not formatted
	clang-format --dry-run -Werror $(SOURCES)

lint: $(CTUI_DEP) ## Run clang-tidy on the sources
	clang-tidy --quiet $(filter %.c,$(SOURCES)) -- -std=c11 -D_GNU_SOURCE -Iinclude $(SBC_CFLAGS) $(ALSA_CFLAGS) $(CTUI_CFLAGS)

install: all ## Install under PREFIX, honouring DESTDIR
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

uninstall: ## Remove the files installed under PREFIX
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
ifeq ($(DESTDIR),)
	-udevadm control --reload
	-systemctl daemon-reload
endif

clean: ## Remove the build directory
	rm -rf $(BUILD)
