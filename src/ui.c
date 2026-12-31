/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 Chris <goabonga@pm.me> */

#include "ui.h"
#include "bgpd.h"

#include <ctui/statusbar.h>
#include <ctui/tabbar.h>
#include <ctui/text.h>
#include <ctui/theme.h>
#include <curses.h>
#include <stdio.h>
#include <string.h>

enum column { COL_NAME, COL_ADDRESS, COL_TYPE, COL_FLAGS, COL_RSSI, COLS_ };

static const ctui_table_column columns[COLS_] = {
    [COL_NAME] = {.title = "Name", .width = 0, .flex = 1},
    [COL_ADDRESS] = {.title = "Address", .width = 17},
    [COL_TYPE] = {.title = "Type", .width = 4},
    [COL_FLAGS] = {.title = "P C S A", .width = 7},
    [COL_RSSI] = {.title = "RSSI", .width = 4, .align = CTUI_TABLE_RIGHT},
};

static void say(struct bgpd_mgmt *m, const char *text)
{
	snprintf(m->status, sizeof(m->status), "%s", text);
}

/* Sends an operation to the daemon. */
static void send_command(struct bgpd_ui *ui, enum bgpd_ipc_kind kind,
			 const struct bgpd_device *d)
{
	struct bgpd_ipc_command command = {.kind = kind};

	if (d != NULL)
		memcpy(command.addr, d->addr, BGPD_ADDR_SIZE);
	if (kind == BGPD_IPC_ACCEPT)
		snprintf(command.input, sizeof(command.input), "%s",
			 ui->mgmt->input);
	if (bgpd_ipc_send(ui->client, &command) < 0)
		say(ui->mgmt, "The daemon is not reachable");
}

/* The prompt that waits for an answer, or none. */
static uint16_t open_prompt(const struct bgpd_ui *ui)
{
	return ui->answered ? BGPD_PROMPT_NONE : ui->mgmt->prompt_kind;
}

static void reply(struct bgpd_ui *ui, bool accept)
{
	if (ui->client == NULL)
		return;
	send_command(ui, accept ? BGPD_IPC_ACCEPT : BGPD_IPC_REJECT, NULL);
	ui->answered = true;
}

static struct bgpd_device *selected_device(struct bgpd_ui *ui)
{
	if (ui->visible == 0)
		return NULL;
	return &ui->mgmt->devices.items[ui->rows[ui->table.selected]];
}

static void refresh_rows(struct bgpd_ui *ui)
{
	const struct bgpd_devices *devices = &ui->mgmt->devices;

	ui->visible = 0;
	for (size_t i = 0; i < devices->count; i++)
		if (!ui->paired_only || devices->items[i].paired)
			ui->rows[ui->visible++] = i;
	ctui_table_set_rows(&ui->table, ui->visible);
}

/* True for a paired HID device the daemon connects by itself. */
static bool automatic(const struct bgpd_device *d)
{
	return d->paired && d->addr[6] != BGPD_ADDR_BREDR && !d->manual;
}

static const char *cell(void *ctx, size_t row, size_t col)
{
	struct bgpd_ui *ui = ctx;
	const struct bgpd_device *d = &ui->mgmt->devices.items[ui->rows[row]];

	switch (col) {
	case COL_NAME:
		return d->name;
	case COL_ADDRESS:
		bgpd_address_format(d->addr, ui->cell);
		return ui->cell;
	case COL_TYPE:
		return bgpd_address_type_name(d->addr[6]);
	case COL_FLAGS:
		snprintf(ui->cell, sizeof(ui->cell), "%c %c %c %c",
			 d->paired ? 'P' : '-', d->connected ? 'C' : '-',
			 d->saved ? 'S' : '-', automatic(d) ? 'A' : '-');
		return ui->cell;
	default:
		if (!d->has_rssi)
			return "--";
		snprintf(ui->cell, sizeof(ui->cell), "%d", d->rssi);
		return ui->cell;
	}
}

void bgpd_ui_demo(struct bgpd_mgmt *m)
{
	static const char *const names[] = {"Audio headset", "Keyboard",
					    "OBD II"};

	m->ready = true;
	m->index = 0;
	m->settings = 1U | (1U << 7U) | (1U << 9U);
	snprintf(m->controller_name, sizeof(m->controller_name),
		 "Demonstration");
	for (uint8_t i = 0; i < 3; i++) {
		const uint8_t addr[BGPD_ADDR_SIZE] = {i,    0x44, 0x33, 0x22,
						      0x11, 0x00, 0x00};
		struct bgpd_device *d = bgpd_devices_get(&m->devices, addr);

		snprintf(d->name, sizeof(d->name), "%s", names[i]);
		d->has_rssi = true;
		d->rssi = -40 - 15 * i;
	}
}

void bgpd_ui_init(struct bgpd_ui *ui, struct bgpd_mgmt *m, bool demo)
{
	memset(ui, 0, sizeof(*ui));
	ui->mgmt = m;
	ui->demo = demo;
	bgpd_config_default(&ui->config);
	ctui_table_init(&ui->table, columns, COLS_, 0, cell, ui);
}

static void connect_device(struct bgpd_ui *ui, struct bgpd_device *d)
{
	if (ui->client != NULL) {
		send_command(ui, BGPD_IPC_CONNECT, d);
		return;
	}
	d->connected = true;
	say(ui->mgmt, "DEMO: simulated connection");
}

void bgpd_ui_attach(struct bgpd_ui *ui, struct bgpd_ipc_client *client)
{
	ui->client = client;
}

void bgpd_ui_poll(struct bgpd_ui *ui)
{
	if (ui->client != NULL)
		bgpd_ipc_poll(ui->client, ui->mgmt);
}

static ctui_tone state_tone(const struct bgpd_mgmt *m, const char **text)
{
	if ((m->settings & 1U) == 0) {
		*text = " OFF ";
		return CTUI_TONE_BAD;
	}
	if (m->command != 0 || m->pairing || m->scanning) {
		*text = " BUSY ";
		return CTUI_TONE_BUSY;
	}
	*text = " ON ";
	return CTUI_TONE_OK;
}

static void draw_bars(struct bgpd_ui *ui)
{
	const struct bgpd_mgmt *m = ui->mgmt;
	static const ctui_tab tabs[] = {{.label = "All", .enabled = true},
					{.label = "Paired", .enabled = true}};
	/* the Bluetooth icon (Nerd Font) in UTF-8 locales, a tag otherwise */
	const char *brand = ctui_theme_unicode() ? "\357\212\223" : "[bt]";
	ctui_tabbar bar = {.brand = brand,
			   .tabs = tabs,
			   .count = 2,
			   .current = ui->paired_only ? 1 : 0};
	char adapter[32], count[32], block[16];
	int x;
	const char *state;
	ctui_tone tone = state_tone(m, &state);
	ctui_segment left[] = {{" bluetooth-gpd ", CTUI_TONE_DARK, true},
			       {state, tone, true},
			       {adapter, CTUI_TONE_BAR, false}};
	ctui_segment right[] = {{count, CTUI_TONE_BAR, false},
				{" " BGPD_VERSION " ", CTUI_TONE_DARK, false}};

	snprintf(adapter, sizeof(adapter), " hci%u ", m->index);
	snprintf(count, sizeof(count), " %zu devices ", ui->visible);
	ctui_tabbar_draw(0, &bar);
	/* the brand on a green block */
	snprintf(block, sizeof(block), " %s ", brand);
	x = ctui_put(0, 0, COLS, block, ctui_attr_segment(CTUI_TONE_OK, true));
	/* the arrow that opens the first tab, when it is the current one,
	 * leaves the green block */
	if (!ui->paired_only)
		ctui_put(0, x, COLS - x, ctui_theme_glyphs()->hard_right,
			 ctui_attr_divider(CTUI_TONE_OK, CTUI_TONE_IDLE));
	ctui_statusbar_draw(LINES - 1, left, 3, right, 2);
}

/* Creates the dialog of a prompt that has just appeared. */
static void sync_dialog(struct bgpd_ui *ui)
{
	struct bgpd_mgmt *m = ui->mgmt;

	if (m->prompt_kind == ui->shown_prompt)
		return;
	ui->shown_prompt = m->prompt_kind;
	ui->answered = false;
	if (m->prompt_kind == BGPD_PROMPT_CONFIRM)
		ctui_confirm_init(&ui->confirm, m->prompt, NULL);
	else if (m->prompt_kind != BGPD_PROMPT_NONE)
		ctui_prompt_init(&ui->entry, m->prompt, m->input,
				 sizeof(m->input));
}

static void draw_dialog(struct bgpd_ui *ui)
{
	bool typing;

	sync_dialog(ui);
	typing = !ui->forgetting && open_prompt(ui) != BGPD_PROMPT_NONE &&
		 open_prompt(ui) != BGPD_PROMPT_CONFIRM;
	curs_set(typing ? 1 : 0);
	if (ui->forgetting)
		ctui_confirm_draw(&ui->forget);
	else if (open_prompt(ui) == BGPD_PROMPT_CONFIRM)
		ctui_confirm_draw(&ui->confirm);
	else if (typing)
		ctui_prompt_draw(&ui->entry);
}

void bgpd_ui_draw(struct bgpd_ui *ui)
{
	const struct bgpd_mgmt *m = ui->mgmt;
	int body = ctui_attr(CTUI_PAIR_BODY, false);
	char line[BGPD_STATUS_SIZE];

	ctui_style_begin(&ui->config.style);
	erase();
	if (LINES < BGPD_UI_MIN_LINES || COLS < BGPD_UI_MIN_COLUMNS) {
		ctui_put(0, 0, COLS,
			 "Terminal too small: minimum 60 x 12. "
			 "q quits.",
			 body);
		ctui_style_end();
		refresh();
		return;
	}
	refresh_rows(ui);
	draw_bars(ui);
	snprintf(line, sizeof(line),
		 "hci%u  %.24s  |  Power %s  |  Scan %s  |  Visible %s",
		 m->index, m->controller_name,
		 (m->settings & 1U) != 0 ? "on" : "off",
		 m->scanning ? "active" : "stopped",
		 (m->settings & BGPD_SETTING_DISCOVERABLE) != 0 ? "yes" : "no");
	ctui_put(2, 2, COLS - 4, line, ctui_attr(CTUI_PAIR_HEADING, true));
	if (m->audio_count > 0) {
		static const char *const states[] = {"connecting", "ready",
						     "streaming"};
		size_t used = (size_t)snprintf(line, sizeof(line), "Audio:");

		if (m->lead_ms != 0)
			used =
			    (size_t)snprintf(line, sizeof(line),
					     "Audio, lead %u ms:", m->lead_ms);
		for (size_t i = 0; i < m->audio_count && used < sizeof(line);
		     i++)
			used += (size_t)snprintf(
			    line + used, sizeof(line) - used,
			    "%s %.24s %s %d%%", i > 0 ? "  |" : "",
			    m->audio[i].name, states[m->audio[i].state],
			    m->audio[i].volume);
		ctui_put(3, 2, COLS - 4, line,
			 ctui_attr(CTUI_PAIR_MUTED, false));
	}
	if (ui->visible == 0)
		ctui_put(5, 2, COLS - 4,
			 "No devices. s starts scanning; o turns the adapter "
			 "on.",
			 ctui_attr(CTUI_PAIR_MUTED, false));
	else
		ctui_table_draw(&ui->table, 4, 1, COLS - 2, LINES - 8);
	if (m->warning[0] != '\0')
		ctui_put(LINES - 4, 1, COLS - 2, m->warning,
			 ctui_attr(CTUI_PAIR_ERROR, true));
	ctui_put(LINES - 3, 1, COLS - 2, m->status, body);
	draw_dialog(ui);
	bgpd_help_draw(&ui->help);
	ctui_style_end();
	refresh();
}

/* ---- operations: sent to the daemon, or played on the table in demo ---- */

static void toggle_power(struct bgpd_ui *ui)
{
	struct bgpd_mgmt *m = ui->mgmt;

	if (ui->client != NULL) {
		send_command(ui, BGPD_IPC_POWER, NULL);
		return;
	}
	m->settings ^= 1U;
	if ((m->settings & 1U) == 0) {
		m->scanning = m->own_scan = false;
		for (size_t i = 0; i < m->devices.count; i++)
			m->devices.items[i].connected = false;
	}
}

static void scan(struct bgpd_ui *ui)
{
	struct bgpd_mgmt *m = ui->mgmt;

	if (ui->client != NULL)
		send_command(ui, BGPD_IPC_SCAN, NULL);
	else if ((m->settings & 1U) == 0)
		say(m, "Turn the adapter on first");
	else
		m->scanning = !m->scanning;
}

#define VOLUME_STEP 5

/* The audio device the volume keys act on: the selected one, else the first. */
static const struct bgpd_audio_info *volume_target(struct bgpd_ui *ui)
{
	const struct bgpd_mgmt *m = ui->mgmt;
	const struct bgpd_device *d = selected_device(ui);

	for (size_t i = 0; d != NULL && i < m->audio_count; i++)
		if (memcmp(m->audio[i].addr, d->addr, BGPD_ADDR_SIZE) == 0)
			return &m->audio[i];
	return m->audio_count > 0 ? &m->audio[0] : NULL;
}

/* Raises or lowers the volume of an audio device. */
static void change_volume(struct bgpd_ui *ui, int step)
{
	struct bgpd_ipc_command command = {.kind = BGPD_IPC_VOLUME};
	const struct bgpd_audio_info *target = volume_target(ui);
	int volume;

	if (target == NULL) {
		say(ui->mgmt, "No audio device connected");
		return;
	}
	volume = (target->volume < 0 ? 50 : target->volume) + step;
	memcpy(command.addr, target->addr, BGPD_ADDR_SIZE);
	command.value = volume < 0 ? 0 : volume > 100 ? 100 : volume;
	if (bgpd_ipc_send(ui->client, &command) < 0)
		say(ui->mgmt, "The daemon is not reachable");
}

#define LEAD_STEP 10

/* Shortens or lengthens the playback lead of the daemon. */
static void change_lead(struct bgpd_ui *ui, int step)
{
	struct bgpd_ipc_command command = {.kind = BGPD_IPC_LEAD};
	unsigned int known = ui->mgmt->lead_ms;
	int lead = (int)(known != 0 ? known : BGPD_LEAD_DEFAULT_MS) + step;

	if (lead < (int)BGPD_LEAD_MIN_MS)
		lead = (int)BGPD_LEAD_MIN_MS;
	if (lead > (int)BGPD_LEAD_MAX_MS)
		lead = (int)BGPD_LEAD_MAX_MS;
	command.value = lead;
	if (bgpd_ipc_send(ui->client, &command) < 0)
		say(ui->mgmt, "The daemon is not reachable");
}

static void visible(struct bgpd_ui *ui)
{
	struct bgpd_mgmt *m = ui->mgmt;

	if (ui->client != NULL)
		send_command(ui, BGPD_IPC_VISIBLE, NULL);
	else
		m->settings ^= BGPD_SETTING_DISCOVERABLE;
}

static void pair(struct bgpd_ui *ui, struct bgpd_device *d)
{
	if (ui->client != NULL) {
		send_command(ui, BGPD_IPC_PAIR, d);
		return;
	}
	d->paired = d->saved = true;
	say(ui->mgmt, "DEMO: simulated pairing");
}

static void disconnect(struct bgpd_ui *ui, struct bgpd_device *d)
{
	if (ui->client != NULL)
		send_command(ui, BGPD_IPC_DISCONNECT, d);
	else
		d->connected = false;
}

/* Turns the automatic connection of a paired HID device off, or on. */
static void toggle_automatic(struct bgpd_ui *ui, struct bgpd_device *d)
{
	struct bgpd_ipc_command command = {.kind = BGPD_IPC_AUTOCONNECT,
					   .value = d->manual ? 1 : 0};

	if (ui->client != NULL) {
		memcpy(command.addr, d->addr, BGPD_ADDR_SIZE);
		if (bgpd_ipc_send(ui->client, &command) < 0)
			say(ui->mgmt, "The daemon is not reachable");
	} else if (!d->paired) {
		say(ui->mgmt, "Pair the device first");
	} else if (d->addr[6] == BGPD_ADDR_BREDR) {
		say(ui->mgmt, "Only input devices are connected automatically");
	} else {
		d->manual = !d->manual;
	}
}

static void forget(struct bgpd_ui *ui)
{
	struct bgpd_device *d =
	    bgpd_devices_get(&ui->mgmt->devices, ui->forget_addr);

	if (d == NULL)
		return;
	if (ui->client != NULL)
		send_command(ui, BGPD_IPC_UNPAIR, d);
	else
		d->paired = d->saved = d->connected = false;
}

/* ---- dialogs ---- */

static bool dialog_key(struct bgpd_ui *ui, int key)
{
	struct bgpd_mgmt *m = ui->mgmt;
	ctui_dialog_result result;

	if (ui->forgetting) {
		result = ctui_confirm_key(&ui->forget, key);
		if (result == CTUI_DIALOG_OPEN)
			return true;
		ui->forgetting = false;
		if (result == CTUI_DIALOG_ACCEPTED)
			forget(ui);
		return true;
	}
	if (open_prompt(ui) == BGPD_PROMPT_NONE)
		return false;
	if (open_prompt(ui) == BGPD_PROMPT_CONFIRM) {
		result = ctui_confirm_key(&ui->confirm, key);
	} else {
		bool digits = open_prompt(ui) == BGPD_PROMPT_PASSKEY;
		bool character = key >= ' ' && key <= '~';

		if (character && digits &&
		    (key < '0' || key > '9' || ui->entry.used >= 6))
			return true;
		result = ctui_prompt_key(&ui->entry, key);
		m->input[ui->entry.used] = '\0';
	}
	if (result != CTUI_DIALOG_OPEN)
		reply(ui, result == CTUI_DIALOG_ACCEPTED);
	return true;
}

void bgpd_ui_mouse(struct bgpd_ui *ui, int y, int x, mmask_t bstate)
{
	bgpd_help_mouse(&ui->help, y, x, bstate, LINES, COLS);
}

bool bgpd_ui_key(struct bgpd_ui *ui, int key)
{
	struct bgpd_mgmt *m = ui->mgmt;
	struct bgpd_device *d;
	bgpd_action action;

	sync_dialog(ui);
	if (ui->help.open) {
		bgpd_help_key(&ui->help, key, LINES, COLS);
		return true;
	}
	if (dialog_key(ui, key))
		return true;
	action = bgpd_config_action(&ui->config, key);
	if (action == BGPD_ACT_HELP) {
		bgpd_help_open(&ui->help);
		return true;
	}
	if (action == BGPD_ACT_QUIT)
		return false;
	if (action == BGPD_ACT_FILTER) {
		ui->paired_only = !ui->paired_only;
		ui->table.selected = ui->table.first = 0;
		return true;
	}
	if (action == BGPD_ACT_CANCEL && m->pairing) {
		if (ui->client != NULL)
			send_command(ui, BGPD_IPC_CANCEL, NULL);
		return true;
	}
	if (action == BGPD_ACT_ADAPTER) {
		if (ui->client != NULL)
			send_command(ui, BGPD_IPC_ADAPTER, NULL);
		else
			say(m, "DEMO: a single adapter");
		return true;
	}
	if (action == BGPD_ACT_POWER && m->ready)
		toggle_power(ui);
	else if (action == BGPD_ACT_SCAN && m->ready)
		scan(ui);
	else if (action == BGPD_ACT_VISIBLE && m->ready)
		visible(ui);
	else if ((action == BGPD_ACT_VOLUME_UP ||
		  action == BGPD_ACT_VOLUME_DOWN) &&
		 ui->client != NULL)
		change_volume(ui, action == BGPD_ACT_VOLUME_DOWN ? -VOLUME_STEP
								 : VOLUME_STEP);
	else if ((action == BGPD_ACT_LEAD_UP || action == BGPD_ACT_LEAD_DOWN) &&
		 ui->client != NULL)
		change_lead(ui, action == BGPD_ACT_LEAD_DOWN ? -LEAD_STEP
							     : LEAD_STEP);
	if (!m->ready || ui->visible == 0)
		return true;
	ctui_table_key(&ui->table, key, LINES - 8);
	d = selected_device(ui);
	if (d == NULL)
		return true;
	if (action == BGPD_ACT_PAIR)
		pair(ui, d);
	else if (action == BGPD_ACT_CONNECT)
		connect_device(ui, d);
	else if (action == BGPD_ACT_TONE) {
		if (ui->client != NULL)
			send_command(ui, BGPD_IPC_TONE, d);
		else
			say(m, "DEMO: no audio");
	} else if (action == BGPD_ACT_DISCONNECT)
		disconnect(ui, d);
	else if (action == BGPD_ACT_AUTOCONNECT)
		toggle_automatic(ui, d);
	else if (action == BGPD_ACT_FORGET) {
		memcpy(ui->forget_addr, d->addr, BGPD_ADDR_SIZE);
		snprintf(ui->forget_label, sizeof(ui->forget_label),
			 "Forget %.180s and remove its pairing?", d->name);
		ctui_confirm_init(&ui->forget, ui->forget_label, NULL);
		ui->forgetting = true;
	}
	return true;
}
