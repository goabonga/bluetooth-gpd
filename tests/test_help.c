/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 Chris <goabonga@pm.me> */

/*
 * Unit tests of the shortcuts dialog. `test_help --close LINES COLS` prints
 * the cell "y x" of its close button, for the pseudo-terminal tests.
 */

#include "help.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int failures;

#define CHECK(cond)                                                            \
	do {                                                                   \
		if (!(cond)) {                                                 \
			fprintf(stderr, "%s:%d: check failed: %s\n", __FILE__, \
				__LINE__, #cond);                              \
			failures++;                                            \
		}                                                              \
	} while (0)

enum { LINES_ = 24, COLS_ = 80, ESC = 27 };

/* The cell of the close button of a dialog on a lines x cols screen. */
static bool close_cell(int lines, int cols, int *y, int *x)
{
	struct bgpd_help help;
	ctui_rect box;
	int rows, columns;

	bgpd_help_open(&help);
	if (!ctui_helpview_geometry(&help.view, lines, cols, &box, &rows,
				    &columns))
		return false;
	for (int cx = box.x; cx < box.x + box.width; cx++)
		if (ctui_helpview_click(&help.view, lines, cols, box.y, cx) !=
		    CTUI_DIALOG_OPEN) {
			*y = box.y;
			*x = cx;
			return true;
		}
	return false;
}

static void test_open(void)
{
	struct bgpd_help help = {0};

	CHECK(!help.open);
	bgpd_help_open(&help);
	CHECK(help.open);
	CHECK(strcmp(help.view.title, "Keyboard shortcuts") == 0);
	CHECK(ctui_helpview_lines(&help.view) > 0);
}

static void test_closing_keys(void)
{
	const int keys[] = {ESC, '\n', 'q', '?', KEY_F(1)};

	for (size_t i = 0; i < sizeof(keys) / sizeof(keys[0]); i++) {
		struct bgpd_help help;

		bgpd_help_open(&help);
		bgpd_help_key(&help, keys[i], LINES_, COLS_);
		CHECK(!help.open);
	}
}

static void test_scrolling_keys_keep_it_open(void)
{
	struct bgpd_help help;

	bgpd_help_open(&help);
	bgpd_help_key(&help, KEY_DOWN, LINES_, COLS_);
	bgpd_help_key(&help, KEY_NPAGE, LINES_, COLS_);
	CHECK(help.open);
}

static void test_close_button(void)
{
	struct bgpd_help help;
	int y, x;

	CHECK(close_cell(LINES_, COLS_, &y, &x));
	bgpd_help_open(&help);
	bgpd_help_mouse(&help, y, x, BUTTON1_PRESSED, LINES_, COLS_);
	CHECK(!help.open);
}

static void test_other_clicks_and_wheel_keep_it_open(void)
{
	struct bgpd_help help;
	int y, x;

	CHECK(close_cell(LINES_, COLS_, &y, &x));
	bgpd_help_open(&help);
	bgpd_help_mouse(&help, y + 2, x - 4, BUTTON1_PRESSED, LINES_, COLS_);
	bgpd_help_mouse(&help, y, x, BUTTON5_PRESSED, LINES_, COLS_);
	bgpd_help_mouse(&help, y, x, BUTTON4_PRESSED, LINES_, COLS_);
	CHECK(help.open);
}

static void test_bound_shortcuts(void)
{
	struct bgpd_config config;
	struct bgpd_help help;

	bgpd_config_default(&config);
	config.bindings[BGPD_ACT_HELP] =
	    (struct bgpd_binding){.keys = {'h'}, .count = 1, .label = "h"};
	config.bindings[BGPD_ACT_SCAN] =
	    (struct bgpd_binding){.keys = {'w'}, .count = 1, .label = "w"};
	bgpd_help_bind(&config);
	bgpd_help_open(&help);
	CHECK(strcmp(help.view.groups[3].entries[0].keys, "h") == 0);
	CHECK(strcmp(help.view.groups[1].entries[0].keys, "w") == 0);
	CHECK(strcmp(help.view.groups[3].entries[2].keys, "q") == 0);
	bgpd_help_key(&help, 'h', LINES_, COLS_);
	CHECK(!help.open);
	bgpd_help_bind(NULL);
	bgpd_help_open(&help);
	CHECK(strcmp(help.view.groups[3].entries[0].keys, "F1 / ?") == 0);
}

/* Every action that has a key is listed, with its key. */
static void test_lists_the_actions(void)
{
	static const struct {
		size_t group, entry;
		const char *keys;
	} listed[] = {
	    {0, 1, "p"},      {0, 2, "c"},   {0, 3, "d"},   {0, 4, "r"},
	    {0, 5, "x"},      {0, 6, "Tab"}, {1, 0, "s"},   {1, 1, "v"},
	    {1, 2, "o"},      {1, 3, "a"},   {1, 4, "Esc"}, {2, 0, "t"},
	    {2, 1, "+ / ="},  {2, 2, "-"},   {2, 3, "]"},   {2, 4, "["},
	    {3, 0, "F1 / ?"}, {3, 2, "q"},
	};
	struct bgpd_help help;

	bgpd_help_open(&help);
	CHECK(help.view.group_count == 4);
	CHECK(help.view.groups[0].count == 7);
	CHECK(help.view.groups[2].count == 5);
	for (size_t i = 0; i < sizeof(listed) / sizeof(listed[0]); i++)
		CHECK(strcmp(help.view.groups[listed[i].group]
				 .entries[listed[i].entry]
				 .keys,
			     listed[i].keys) == 0);
}

static void test_closed_dialog_ignores_events(void)
{
	struct bgpd_help help = {0};

	bgpd_help_key(&help, KEY_DOWN, LINES_, COLS_);
	bgpd_help_mouse(&help, 0, 0, BUTTON1_PRESSED, LINES_, COLS_);
	CHECK(!help.open);
}

int main(int argc, char **argv)
{
	if (argc == 4 && strcmp(argv[1], "--close") == 0) {
		int y, x;

		if (!close_cell((int)strtol(argv[2], NULL, 10),
				(int)strtol(argv[3], NULL, 10), &y, &x))
			return 1;
		printf("%d %d\n", y, x);
		return 0;
	}
	test_open();
	test_closing_keys();
	test_scrolling_keys_keep_it_open();
	test_close_button();
	test_other_clicks_and_wheel_keep_it_open();
	test_bound_shortcuts();
	test_lists_the_actions();
	test_closed_dialog_ignores_events();
	if (failures) {
		fprintf(stderr, "%d check(s) failed\n", failures);
		return 1;
	}
	puts("all tests passed");
	return 0;
}
