/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 Chris <goabonga@pm.me> */

#ifndef BGPD_CONFIG_H
#define BGPD_CONFIG_H

#include <ctui/theme.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>

#define BGPD_BINDING_KEYS 4

/* What a key can do; the keys that select a device are fixed. */
typedef enum bgpd_action {
	BGPD_ACT_HELP,
	BGPD_ACT_QUIT,
	BGPD_ACT_SCAN,
	BGPD_ACT_VISIBLE,
	BGPD_ACT_PAIR,
	BGPD_ACT_CONNECT,
	BGPD_ACT_TONE,
	BGPD_ACT_VOLUME_UP,
	BGPD_ACT_VOLUME_DOWN,
	BGPD_ACT_LEAD_UP,
	BGPD_ACT_LEAD_DOWN,
	BGPD_ACT_DISCONNECT,
	BGPD_ACT_AUTOCONNECT,
	BGPD_ACT_FORGET,
	BGPD_ACT_POWER,
	BGPD_ACT_ADAPTER,
	BGPD_ACT_FILTER,
	BGPD_ACT_CANCEL,
	BGPD_ACT_COUNT
} bgpd_action;

typedef struct bgpd_binding {
	int keys[BGPD_BINDING_KEYS];
	size_t count;
	char label[128]; /* "F1 / ?", or "Disabled" */
} bgpd_binding;

typedef struct bgpd_config {
	bgpd_binding bindings[BGPD_ACT_COUNT];
	ctui_palette palette;
	ctui_style style;
	int foreground, background;
	char path[4096]; /* the file that was read, empty for the defaults */
} bgpd_config;

void bgpd_config_default(bgpd_config *config);

/*
 * The defaults, overridden by $XDG_CONFIG_HOME/bluetooth-gpd/config.toml (or
 * ~/.config/bluetooth-gpd/config.toml) when it exists. False with a message in
 * error when the file cannot be read or is invalid.
 */
bool bgpd_config_load(bgpd_config *config, char *error, size_t cap);

/* The action bound to key, or BGPD_ACT_COUNT. */
bgpd_action bgpd_config_action(const bgpd_config *config, int key);

/* The name of the action, as the file spells it ("volume_up"). */
const char *bgpd_config_action_name(bgpd_action action);

/* The key code of a shortcut name ("Ctrl+Q", "F1", "PageUp", "q"), or -1. */
int bgpd_config_key(const char *name);

/* Installs the palette and the colours; call after newterm(). */
void bgpd_config_apply(bgpd_config *config);

/* Writes the default configuration as TOML. */
void bgpd_config_dump(FILE *out);

#endif /* BGPD_CONFIG_H */
