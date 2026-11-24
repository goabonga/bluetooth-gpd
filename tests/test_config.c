/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 Chris <goabonga@pm.me> */

#include "config.h"

#include <curses.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static int failures;

#define CHECK(cond)                                                            \
	do {                                                                   \
		if (!(cond)) {                                                 \
			fprintf(stderr, "%s:%d: check failed: %s\n", __FILE__, \
				__LINE__, #cond);                              \
			failures++;                                            \
		}                                                              \
	} while (0)

static char home[] = "/tmp/bluetooth-config-XXXXXX";
static char folder[256], path[320];

static bool load(const char *text, bgpd_config *c, char *error, size_t cap)
{
	FILE *f = fopen(path, "w");

	bgpd_config_default(c);
	if (!f)
		return false;
	fputs(text, f);
	fclose(f);
	return bgpd_config_load(c, error, cap);
}

static void test_key_names(void)
{
	CHECK(bgpd_config_key("Ctrl+Q") == 17);
	CHECK(bgpd_config_key("ctrl+q") == 17);
	CHECK(bgpd_config_key("F1") == KEY_F(1));
	CHECK(bgpd_config_key("F24") == KEY_F(24));
	CHECK(bgpd_config_key("PageDown") == KEY_NPAGE);
	CHECK(bgpd_config_key("Enter") == '\n');
	CHECK(bgpd_config_key("?") == '?');
	CHECK(bgpd_config_key("Esc") == 27);
	CHECK(bgpd_config_key("Tab") == '\t');
	CHECK(bgpd_config_key("F25") == -1);
	CHECK(bgpd_config_key("Hyper+X") == -1);
	CHECK(bgpd_config_key("") == -1);
}

static void test_defaults(void)
{
	bgpd_config c;

	bgpd_config_default(&c);
	CHECK(bgpd_config_action(&c, 'q') == BGPD_ACT_QUIT);
	CHECK(bgpd_config_action(&c, 17) == BGPD_ACT_COUNT);
	CHECK(bgpd_config_action(&c, 's') == BGPD_ACT_SCAN);
	CHECK(bgpd_config_action(&c, 'v') == BGPD_ACT_VISIBLE);
	CHECK(bgpd_config_action(&c, 'p') == BGPD_ACT_PAIR);
	CHECK(bgpd_config_action(&c, 'c') == BGPD_ACT_CONNECT);
	CHECK(bgpd_config_action(&c, 't') == BGPD_ACT_TONE);
	CHECK(bgpd_config_action(&c, '+') == BGPD_ACT_VOLUME_UP);
	CHECK(bgpd_config_action(&c, '=') == BGPD_ACT_VOLUME_UP);
	CHECK(bgpd_config_action(&c, '-') == BGPD_ACT_VOLUME_DOWN);
	CHECK(bgpd_config_action(&c, ']') == BGPD_ACT_LEAD_UP);
	CHECK(bgpd_config_action(&c, '[') == BGPD_ACT_LEAD_DOWN);
	CHECK(bgpd_config_action(&c, 'd') == BGPD_ACT_DISCONNECT);
	CHECK(bgpd_config_action(&c, 'r') == BGPD_ACT_AUTOCONNECT);
	CHECK(bgpd_config_action(&c, 'x') == BGPD_ACT_FORGET);
	CHECK(bgpd_config_action(&c, 'o') == BGPD_ACT_POWER);
	CHECK(bgpd_config_action(&c, 'a') == BGPD_ACT_ADAPTER);
	CHECK(bgpd_config_action(&c, '\t') == BGPD_ACT_FILTER);
	CHECK(bgpd_config_action(&c, 27) == BGPD_ACT_CANCEL);
	CHECK(bgpd_config_action(&c, KEY_F(1)) == BGPD_ACT_HELP);
	CHECK(bgpd_config_action(&c, '?') == BGPD_ACT_HELP);
	CHECK(bgpd_config_action(&c, 'z') == BGPD_ACT_COUNT);
	CHECK(bgpd_config_action(&c, 'j') == BGPD_ACT_COUNT);
	CHECK(strcmp(c.bindings[BGPD_ACT_HELP].label, "F1 / ?") == 0);
	CHECK(strcmp(c.bindings[BGPD_ACT_QUIT].label, "q") == 0);
	CHECK(strcmp(c.bindings[BGPD_ACT_VOLUME_UP].label, "+ / =") == 0);
	CHECK(strcmp(bgpd_config_action_name(BGPD_ACT_VOLUME_UP),
		     "volume_up") == 0);
	CHECK(c.foreground == -1 && c.background == -1);
}

static void test_missing_file(void)
{
	bgpd_config c;
	char error[256] = "";

	unlink(path);
	CHECK(bgpd_config_load(&c, error, sizeof(error)));
	CHECK(c.path[0] == '\0');
	CHECK(bgpd_config_action(&c, 'q') == BGPD_ACT_QUIT);
}

static void test_overrides(void)
{
	bgpd_config c;
	char error[256] = "";

	CHECK(load("[keybindings]\nquit = [\"z\", \"Ctrl+Q\"]\nhelp = []\n"
		   "[theme]\nbar = 17\naccent = \"#ff0000\"\n"
		   "background = \"bright_blue\"\nforeground = \"default\"\n",
		   &c, error, sizeof(error)));
	CHECK(strcmp(c.path, path) == 0);
	CHECK(bgpd_config_action(&c, 'z') == BGPD_ACT_QUIT);
	CHECK(bgpd_config_action(&c, 17) == BGPD_ACT_QUIT);
	CHECK(bgpd_config_action(&c, 'q') == BGPD_ACT_COUNT);
	CHECK(bgpd_config_action(&c, KEY_F(1)) == BGPD_ACT_COUNT);
	CHECK(strcmp(c.bindings[BGPD_ACT_HELP].label, "Disabled") == 0);
	CHECK(c.palette.bar == 17);
	CHECK(c.palette.accent == 196);
	CHECK(c.background == 12);
	CHECK(c.foreground == -1);
}

static void test_errors(void)
{
	static const struct {
		const char *text, *message;
	} cases[] = {
	    {"[keybindings]\nfly = \"f\"\n", "fly: unknown action"},
	    {"[keybindings]\nquit = []\n", "quit: must have a shortcut"},
	    {"[keybindings]\nquit = \"Hyper+X\"\n",
	     "quit: invalid or reserved shortcut"},
	    {"[keybindings]\nscan = \"j\"\n",
	     "scan: invalid or reserved shortcut"},
	    {"[keybindings]\npair = \"Down\"\n",
	     "pair: invalid or reserved shortcut"},
	    {"[keybindings]\nhelp = \"q\"\n",
	     "keybindings: conflict between help and quit"},
	    {"[keybindings]\nhelp = 1\n",
	     "expected a shortcut string or array"},
	    {"[keybindings]\nhelp = [\"a\", \"b\", \"c\", \"d\", \"e\"]\n",
	     "expected up to four distinct shortcut strings"},
	    {"[theme]\nbar = 256\n", "bar: expected -1..255"},
	    {"[theme]\nbar = \"#12345\"\n", "bar: expected -1..255"},
	    {"[theme]\nglow = 1\n", "glow: unknown theme color"},
	    {"[colours]\n", "colours: unknown configuration table"},
	    {"[keybindings\n", path},
	};

	for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
		bgpd_config c;
		char error[512] = "";
		bool ok = load(cases[i].text, &c, error, sizeof(error));
		CHECK(!ok);
		CHECK(strstr(error, cases[i].message) != NULL);
		if (ok || !strstr(error, cases[i].message))
			fprintf(stderr, "  case %zu: %s\n", i, error);
	}
}

static void test_dump_is_valid(void)
{
	bgpd_config c, defaults;
	char error[512] = "";
	FILE *f = fopen(path, "w");

	CHECK(f != NULL);
	if (!f)
		return;
	bgpd_config_dump(f);
	fclose(f);
	CHECK(bgpd_config_load(&c, error, sizeof(error)));
	bgpd_config_default(&defaults);
	CHECK(memcmp(c.bindings, defaults.bindings, sizeof(c.bindings)) == 0);
	CHECK(memcmp(&c.palette, &defaults.palette, sizeof(c.palette)) == 0);
}

int main(void)
{
	if (!mkdtemp(home))
		return 1;
	snprintf(folder, sizeof(folder), "%s/bluetooth-gpd", home);
	snprintf(path, sizeof(path), "%s/config.toml", folder);
	mkdir(folder, 0700);
	setenv("XDG_CONFIG_HOME", home, 1);
	test_key_names();
	test_defaults();
	test_missing_file();
	test_overrides();
	test_errors();
	test_dump_is_valid();
	unlink(path);
	rmdir(folder);
	rmdir(home);
	if (failures) {
		fprintf(stderr, "%d check(s) failed\n", failures);
		return 1;
	}
	puts("all tests passed");
	return 0;
}
