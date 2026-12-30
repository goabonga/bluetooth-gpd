/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 Chris <goabonga@pm.me> */

#ifndef BGPD_STORE_H
#define BGPD_STORE_H

#include "device.h"

#define BGPD_MAX_KEYS 512
#define BGPD_KEY_DATA_SIZE 36
#define BGPD_STORE_FILE_SIZE 64

/* Kinds of keys, as loaded into the kernel by the management API. */
enum bgpd_key_kind {
	BGPD_KEY_LINK = 1, /* BR/EDR link key, 25 bytes */
	BGPD_KEY_LTK = 2,  /* LE long term key, 36 bytes */
	BGPD_KEY_IRK = 3,  /* LE identity resolving key, 23 bytes */
};

/* The data starts with the address (six bytes and the type). */
struct bgpd_key {
	uint8_t kind, length, data[BGPD_KEY_DATA_SIZE];
};

/* The daemon does not connect the device by itself. */
#define BGPD_SETTING_MANUAL 1U

/* What was chosen for a paired device; kept while a flag is set. */
struct bgpd_setting {
	uint8_t addr[BGPD_ADDR_SIZE], flags;
};

/* The name a paired device was last known by. */
struct bgpd_saved_name {
	uint8_t addr[BGPD_ADDR_SIZE];
	char name[BGPD_NAME_SIZE];
};

/*
 * Pairing keys of one controller, kept in a private directory (mode 0700,
 * owned by the user, locked while open) in a file named after the
 * controller. The settings of the paired devices are in a second file, the
 * name of the first one followed by ".settings", and their names in a
 * third one, followed by ".names", so that the file of the keys keeps the
 * format every version reads. Every function returns 0, or -1 with errno
 * set.
 */
struct bgpd_store {
	int dirfd, lockfd;
	char file[BGPD_STORE_FILE_SIZE];
	struct bgpd_key keys[BGPD_MAX_KEYS];
	size_t count;
	struct bgpd_setting settings[BGPD_MAX_KEYS];
	size_t setting_count;
	struct bgpd_saved_name names[BGPD_MAX_KEYS];
	size_t name_count;
};

/* $XDG_STATE_HOME/bluetooth, else ~/.local/state/bluetooth. */
int bgpd_store_default_dir(char *buffer, size_t size);

/* Initialises store, creates dir if needed and locks it. */
int bgpd_store_open(struct bgpd_store *store, const char *dir);

/*
 * Selects the key file and loads it; a missing file is an empty store. The
 * settings and the names are loaded with it: without their file, or when
 * it cannot be read, the keys are kept, every device has the default
 * settings and no device has a saved name.
 */
int bgpd_store_load(struct bgpd_store *store, const char *file);

/*
 * Flags the devices holding a link or long term key as paired and saved,
 * and gives its saved name to a device still named after its address.
 */
void bgpd_store_mark(const struct bgpd_store *store,
		     struct bgpd_devices *devices);

/* Adds or replaces a key and saves the file. EINVAL if it is malformed. */
int bgpd_store_add(struct bgpd_store *store, uint8_t kind, const uint8_t *data,
		   size_t length);

/* Drops every key of the device, its settings and its name, and saves the
 * files. */
int bgpd_store_forget(struct bgpd_store *store,
		      const uint8_t addr[BGPD_ADDR_SIZE]);

/*
 * True unless the automatic connection of the device was turned off: it is
 * on for a device that was never set, such as one paired by an older
 * version.
 */
bool bgpd_store_autoconnect(const struct bgpd_store *store,
			    const uint8_t addr[BGPD_ADDR_SIZE]);

/*
 * Turns the automatic connection of a paired device on or off and saves
 * the settings. ENOENT if the device has no link or long term key.
 */
int bgpd_store_set_autoconnect(struct bgpd_store *store,
			       const uint8_t addr[BGPD_ADDR_SIZE], bool on);

/* The saved name of the device, or NULL when it has none. */
const char *bgpd_store_name(const struct bgpd_store *store,
			    const uint8_t addr[BGPD_ADDR_SIZE]);

/*
 * Saves the name of a paired device, cut to what a device name holds; the
 * file is only written when the name changes. ENOENT if the device has no
 * link or long term key, EINVAL for an empty name.
 */
int bgpd_store_set_name(struct bgpd_store *store,
			const uint8_t addr[BGPD_ADDR_SIZE], const char *name);

void bgpd_store_close(struct bgpd_store *store);

#endif /* BGPD_STORE_H */
