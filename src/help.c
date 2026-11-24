/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 Chris <goabonga@pm.me> */

#include "help.h"

#define COUNT(a) (sizeof(a) / sizeof((a)[0]))

static const struct bgpd_config *bound;
static struct bgpd_config defaults;
static ctui_help_entry devices[7], adapter[5], audio[5], general[4];
static const ctui_help_group groups[] = {
    {"Devices", devices, COUNT(devices)},
    {"Adapter", adapter, COUNT(adapter)},
    {"Audio", audio, COUNT(audio)},
    {"General", general, COUNT(general)},
};

/* The bound configuration, or the defaults. */
static const struct bgpd_config *config(void)
{
	if (bound != NULL)
		return bound;
	if (defaults.bindings[BGPD_ACT_QUIT].count == 0)
		bgpd_config_default(&defaults);
	return &defaults;
}

void bgpd_help_bind(const struct bgpd_config *c)
{
	bound = c;
}

void bgpd_help_open(struct bgpd_help *help)
{
	const struct bgpd_config *c = config();

#define LABEL(action) c->bindings[action].label
	devices[0] = (ctui_help_entry){"Up / Down, k / j", "Select a device"};
	devices[1] =
	    (ctui_help_entry){LABEL(BGPD_ACT_PAIR), "Pair the selected device"};
	devices[2] = (ctui_help_entry){LABEL(BGPD_ACT_CONNECT),
				       "Connect a paired device"};
	devices[3] = (ctui_help_entry){LABEL(BGPD_ACT_DISCONNECT),
				       "Disconnect the selected device"};
	devices[4] = (ctui_help_entry){
	    LABEL(BGPD_ACT_AUTOCONNECT),
	    "Turn the automatic connection of an input device off or on"};
	devices[5] = (ctui_help_entry){LABEL(BGPD_ACT_FORGET),
				       "Forget the device and its pairing"};
	devices[6] = (ctui_help_entry){LABEL(BGPD_ACT_FILTER),
				       "Show all devices or the paired ones"};
	adapter[0] =
	    (ctui_help_entry){LABEL(BGPD_ACT_SCAN), "Start or stop scanning"};
	adapter[1] = (ctui_help_entry){
	    LABEL(BGPD_ACT_VISIBLE),
	    "Make the adapter visible for two minutes, or hide it"};
	adapter[2] = (ctui_help_entry){LABEL(BGPD_ACT_POWER),
				       "Turn the adapter on or off"};
	adapter[3] = (ctui_help_entry){LABEL(BGPD_ACT_ADAPTER),
				       "Switch to the next adapter"};
	adapter[4] = (ctui_help_entry){LABEL(BGPD_ACT_CANCEL),
				       "Cancel the pairing in progress"};
	audio[0] =
	    (ctui_help_entry){LABEL(BGPD_ACT_TONE),
			      "Play a test tone on the selected audio device"};
	audio[1] = (ctui_help_entry){LABEL(BGPD_ACT_VOLUME_UP),
				     "Raise the volume by 5 %"};
	audio[2] = (ctui_help_entry){LABEL(BGPD_ACT_VOLUME_DOWN),
				     "Lower the volume by 5 %"};
	audio[3] = (ctui_help_entry){LABEL(BGPD_ACT_LEAD_UP),
				     "Lengthen the playback lead by 10 ms"};
	audio[4] = (ctui_help_entry){LABEL(BGPD_ACT_LEAD_DOWN),
				     "Shorten the playback lead by 10 ms"};
	general[0] = (ctui_help_entry){LABEL(BGPD_ACT_HELP),
				       "Show the keyboard shortcuts"};
	general[1] = (ctui_help_entry){"Esc", "Close the shortcuts"};
	general[2] =
	    (ctui_help_entry){LABEL(BGPD_ACT_QUIT), "Quit the interface"};
	general[3] = (ctui_help_entry){"Mouse wheel", "Scroll the shortcuts"};
#undef LABEL
	ctui_helpview_init(&help->view, groups, COUNT(groups));
	help->view.title = "Keyboard shortcuts";
	help->open = true;
}

void bgpd_help_key(struct bgpd_help *help, int key, int lines, int cols)
{
	if (!help->open)
		return;
	if (bgpd_config_action(config(), key) == BGPD_ACT_HELP ||
	    ctui_helpview_key(&help->view, key, lines, cols) !=
		CTUI_DIALOG_OPEN)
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
