/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 Chris <goabonga@pm.me> */

#include "help.h"

#define COUNT(a) (sizeof(a) / sizeof((a)[0]))

static const ctui_help_entry devices[] = {
    {"Up / Down, k / j", "Select a device"},
    {"p", "Pair the selected device"},
    {"c", "Connect a paired device"},
    {"d", "Disconnect the selected device"},
    {"r", "Turn the automatic connection of an input device off or on"},
    {"x", "Forget the device and its pairing"},
    {"Tab", "Show all devices or the paired ones"},
};

static const ctui_help_entry adapter[] = {
    {"s", "Start or stop scanning"},
    {"v", "Make the adapter visible for two minutes, or hide it"},
    {"o", "Turn the adapter on or off"},
    {"a", "Switch to the next adapter"},
    {"Esc", "Cancel the pairing in progress"},
};

static const ctui_help_entry audio[] = {
    {"t", "Play a test tone on the selected audio device"},
    {"+ / -", "Raise or lower the volume by 5 %"},
    {"[ / ]", "Shorten or lengthen the playback lead by 10 ms"},
};

static const ctui_help_entry general[] = {
    {"F1 / ?", "Show the keyboard shortcuts"},
    {"Esc", "Close the shortcuts"},
    {"q", "Quit the interface"},
};

static const ctui_help_group groups[] = {
    {"Devices", devices, COUNT(devices)},
    {"Adapter", adapter, COUNT(adapter)},
    {"Audio", audio, COUNT(audio)},
    {"General", general, COUNT(general)},
};

void bgpd_help_open(struct bgpd_help *help)
{
	ctui_helpview_init(&help->view, groups, COUNT(groups));
	help->view.title = "Keyboard shortcuts";
	help->open = true;
}

void bgpd_help_key(struct bgpd_help *help, int key, int lines, int cols)
{
	if (!help->open)
		return;
	if (key == KEY_F(1) || ctui_helpview_key(&help->view, key, lines,
						 cols) != CTUI_DIALOG_OPEN)
		help->open = false;
}

void bgpd_help_mouse(struct bgpd_help *help, int y, int x, mmask_t bstate,
		     int lines, int cols)
{
	if (!help->open)
		return;
	if (bstate & (BUTTON1_PRESSED | BUTTON1_CLICKED)) {
		if (ctui_helpview_click(&help->view, lines, cols, y, x) !=
		    CTUI_DIALOG_OPEN)
			help->open = false;
	} else if (bstate & BUTTON4_PRESSED) {
		ctui_helpview_wheel(&help->view, lines, cols, -1);
	} else if (bstate & BUTTON5_PRESSED) {
		ctui_helpview_wheel(&help->view, lines, cols, 1);
	}
}

void bgpd_help_draw(const struct bgpd_help *help)
{
	if (help->open)
		ctui_helpview_draw(&help->view);
}
