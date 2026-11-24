/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 Chris <goabonga@pm.me> */

/*
 * help.h - the keyboard shortcuts dialog of the interface.
 *
 * It is a ctui help view listing the keys by group. It opens with F1 or ?,
 * scrolls with the keys and the mouse wheel, and closes with Esc, Enter, q,
 * F1, ? or its close button.
 */
#ifndef BGPD_HELP_H
#define BGPD_HELP_H

#include <ctui/helpview.h>
#include <curses.h>
#include <stdbool.h>

struct bgpd_help {
	ctui_helpview view;
	bool open;
};

/* Opens the dialog, scrolled to the top. */
void bgpd_help_open(struct bgpd_help *help);

/* Feeds a key to the open dialog: F1, Esc, Enter, q, ? and Ctrl-C close it,
 * the others scroll it. */
void bgpd_help_key(struct bgpd_help *help, int key, int lines, int cols);

/* Feeds a mouse event at screen cell (y, x): a left press on the close
 * button closes the dialog, the wheel scrolls it. */
void bgpd_help_mouse(struct bgpd_help *help, int y, int x, mmask_t bstate,
		     int lines, int cols);

void bgpd_help_draw(const struct bgpd_help *help);

#endif /* BGPD_HELP_H */
