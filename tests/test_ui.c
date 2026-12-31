/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 Chris <goabonga@pm.me> */

/*
 * Runs the program in demo mode in a pseudo-terminal, types keys and checks
 * the screen output. Usage: test_ui PROGRAM
 */
#include "bgpd.h"
#include "ipc.h"

#include <errno.h>
#include <poll.h>
#include <pty.h>
#include <signal.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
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

static int master;
static pid_t child;
static char screen[1U << 18U];
static size_t used;

/* Reads whatever the program printed within ms milliseconds. */
static void drain(int ms)
{
	struct pollfd p = {.fd = master, .events = POLLIN};

	while (poll(&p, 1, ms) == 1) {
		ssize_t n =
		    read(master, screen + used, sizeof(screen) - used - 1);

		if (n <= 0)
			break;
		used += (size_t)n;
		screen[used] = '\0';
		ms = 50;
	}
}

/* Called while waiting, to run the fake daemon of a test. */
static void (*pump)(void);

static bool seen(const char *text)
{
	for (int i = 0; i < 40; i++) {
		if (strstr(screen, text) != NULL)
			return true;
		if (pump != NULL)
			pump();
		drain(50);
	}
	return strstr(screen, text) != NULL;
}

static void type(const char *keys)
{
	CHECK(write(master, keys, strlen(keys)) == (ssize_t)strlen(keys));
	for (int i = 0; i < 3; i++) {
		if (pump != NULL)
			pump();
		drain(50);
	}
}

static void start(const char *program, char *const args[])
{
	struct winsize size = {.ws_row = 24, .ws_col = 100};

	used = 0;
	screen[0] = '\0';
	(void)args;
	child = forkpty(&master, NULL, NULL, &size);
	if (child == 0) {
		char *const argv[] = {(char *)program, args[0], args[1], NULL};

		setenv("TERM", "xterm-256color", 1);
		/* The program is the one the Makefile passes. */
		/* NOLINTNEXTLINE(clang-analyzer-optin.taint.GenericTaint) */
		execv(program, argv);
		_exit(127);
	}
}

static int finish(void)
{
	int status = 0;

	drain(200);
	if (waitpid(child, &status, WNOHANG) == 0) {
		kill(child, SIGTERM);
		waitpid(child, &status, 0);
	}
	close(master);
	return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
}

static void test_options(const char *program)
{
	char *version[] = {"--version", NULL};
	char *bad[] = {"--bogus", NULL};

	start(program, version);
	CHECK(seen(BGPD_VERSION));
	CHECK(finish() == 0);
	start(program, bad);
	CHECK(seen("Unknown or incomplete argument"));
	CHECK(finish() == 2);
}

/* The configuration of the tests: an empty home, so that the real one of
 * the user never changes the keys. */
static char config_home[] = "/tmp/bgpd-ui-config-XXXXXX";
static char config_folder[128], config_file[192];

/* Writes the config.toml of the test home; NULL removes it. */
static void configure(const char *text)
{
	FILE *f;

	if (text == NULL) {
		unlink(config_file);
		return;
	}
	f = fopen(config_file, "w");
	CHECK(f != NULL);
	if (f != NULL) {
		fputs(text, f);
		fclose(f);
	}
}

/* --dump-config writes the defaults, --check-config reads the file. */
static void test_config_options(const char *program)
{
	char *dump[] = {"--dump-config", NULL};
	char *check[] = {"--check-config", NULL};

	start(program, dump);
	CHECK(seen("[keybindings]"));
	CHECK(seen("quit = [\"q\"]"));
	CHECK(seen("[theme]"));
	CHECK(finish() == 0);
	start(program, check);
	CHECK(seen("Configuration valid: defaults"));
	CHECK(finish() == 0);
	configure("[keybindings]\nquit = \"z\"\n");
	start(program, check);
	CHECK(seen("Configuration valid: /tmp/bgpd-ui-config-"));
	CHECK(finish() == 0);
	configure("[colours]\n");
	start(program, check);
	CHECK(seen("colours: unknown configuration table"));
	CHECK(finish() == 1);
	configure(NULL);
}

/* The configuration remaps the keys, the dialog lists them, and an invalid
 * file stops the program before the interface opens. */
static void test_configured_keys(const char *program)
{
	char *args[] = {"--demo", "--ascii"};

	configure("[keybindings]\nquit = \"z\"\nhelp = \"h\"\n"
		  "scan = \"w\"\n[theme]\nbackground = 17\n");
	start(program, args);
	CHECK(seen("Audio headset"));
	type("h");
	CHECK(seen("Keyboard shortcuts"));
	type("\033");
	type("s"); /* no longer bound: no scan */
	CHECK(strstr(screen, "active") == NULL);
	type("q"); /* nor quit */
	type("w");
	CHECK(seen("active"));
	type("z");
	CHECK(finish() == 0);
	configure("[colours]\n");
	start(program, args);
	CHECK(seen("colours: unknown configuration table"));
	CHECK(finish() == 1);
	configure(NULL);
}

static void test_demo(const char *program)
{
	char *args[] = {"--demo", "--ascii"};

	start(program, args);
	CHECK(seen("Audio headset"));
	CHECK(seen("P C S A"));
	/* --ascii: the brand is a tag, before the tabs */
	CHECK(seen("[bt]"));
	CHECK(seen("All"));
	CHECK(seen("Paired"));
	CHECK(strstr(screen, "[bt]") < strstr(screen, "All"));
	/* the name opens the status bar and the version ends it */
	CHECK(seen(" bluetooth-gpd "));
	CHECK(seen(" ON "));
	CHECK(seen(" hci0 "));
	CHECK(seen(" 3 devices "));
	CHECK(seen(" " BGPD_VERSION));
	CHECK(strstr(screen, " bluetooth-gpd ") < strstr(screen, " ON "));
	CHECK(strstr(screen, " 3 devices ") < strstr(screen, " " BGPD_VERSION));
	type("s");
	CHECK(seen("active"));
	type("v");
	CHECK(seen("yes"));
	type("j");
	type("p");
	CHECK(seen("simulated pairing"));
	type("c");
	CHECK(seen("connection"));
	type("r"); /* the fake devices are Classic ones */
	CHECK(seen("Only input devices"));
	type("\t");
	CHECK(seen("Paired"));
	type("x");
	CHECK(seen("Forget Keyboard"));
	type("y");
	type("o");
	CHECK(seen(" OFF "));
	type("q");
	CHECK(finish() == 0);
}

/* The cell of the close button of the shortcuts dialog on the test screen,
 * which the unit test of the dialog computes. */
static bool close_button(const char *program, int *y, int *x)
{
	char helper[256], text[64] = "", *end;
	const char *slash = strrchr(program, '/');
	int fds[2], status;
	pid_t pid;
	ssize_t n;

	snprintf(helper, sizeof(helper), "%.*s/test_help",
		 slash != NULL ? (int)(slash - program) : 1,
		 slash != NULL ? program : ".");
	if (pipe(fds) < 0)
		return false;
	pid = fork();
	if (pid == 0) {
		dup2(fds[1], STDOUT_FILENO);
		close(fds[0]);
		close(fds[1]);
		/* The helper is the one the Makefile built next to the program.
		 */
		/* NOLINTNEXTLINE(clang-analyzer-optin.taint.GenericTaint) */
		execl(helper, helper, "--close", "24", "100", (char *)NULL);
		_exit(127);
	}
	close(fds[1]);
	n = read(fds[0], text, sizeof(text) - 1);
	close(fds[0]);
	if (pid < 0 || waitpid(pid, &status, 0) < 0 || n <= 0 ||
	    !WIFEXITED(status) || WEXITSTATUS(status) != 0)
		return false;
	*y = (int)strtol(text, &end, 10);
	*x = (int)strtol(end, NULL, 10);
	return true;
}

/* Opens the shortcuts with keys, closes them with the closing input, and
 * checks that the interface is back: s starts a scan, which an open dialog
 * would not do. */
static void help_round(const char *program, const char *opener,
		       const char *closer)
{
	char *args[] = {"--demo", "--ascii"};

	start(program, args);
	CHECK(seen("Audio headset"));
	type(opener);
	CHECK(seen("Keyboard shortcuts"));
	CHECK(seen("Show the keyboard shortcuts"));
	type(closer);
	type("s");
	CHECK(seen("active"));
	type("q");
	CHECK(finish() == 0);
}

/* F1 and ? open the shortcuts; each closing key and the close button, a
 * real SGR mouse click, leave them. */
static void test_help(const char *program)
{
	static const char *const closers[] = {"\033", "\n", "q", "?", "\033OP"};
	char click[48];
	int y, x;

	help_round(program, "\033OP", "\033");
	for (size_t i = 0; i < sizeof(closers) / sizeof(closers[0]); i++)
		help_round(program, "?", closers[i]);
	CHECK(close_button(program, &y, &x));
	snprintf(click, sizeof(click), "\033[<0;%d;%dM\033[<0;%d;%dm", x + 1,
		 y + 1, x + 1, y + 1);
	help_round(program, "\033OP", click);
}

static struct bgpd_ipc_server server;
static struct bgpd_mgmt daemon_state;
static struct bgpd_ipc_command received[8];
static size_t received_count;

static void handler(void *context, const struct bgpd_ipc_command *command)
{
	(void)context;
	if (received_count < sizeof(received) / sizeof(received[0]))
		received[received_count++] = *command;
}

static void serve(void)
{
	bgpd_ipc_serve(&server, &daemon_state, handler, NULL);
}

/* The program as a client of a daemon played by the test. */
static void test_client(const char *program)
{
	static const uint8_t keyboard[BGPD_ADDR_SIZE] = {1, 2, 3, 4, 5, 6, 1};
	char dir[] = "/tmp/bgpd-ui-XXXXXX";
	char path[128];
	char *args[] = {"--socket", path};
	struct bgpd_device *d;

	if (mkdtemp(dir) == NULL) {
		CHECK(!"temporary directory");
		return;
	}
	snprintf(path, sizeof(path), "%s/bluetooth.sock", dir);
	bgpd_mgmt_init(&daemon_state, BGPD_NO_INDEX, NULL);
	daemon_state.ready = true;
	daemon_state.settings = 1U;
	d = bgpd_devices_get(&daemon_state.devices, keyboard);
	if (d != NULL)
		snprintf(d->name, sizeof(d->name), "Flipper keyboard");
	CHECK(bgpd_ipc_listen(&server, path) == 0);
	received_count = 0;
	pump = serve;

	start(program, args);
	CHECK(seen("Flipper keyboard"));
	type("s");
	CHECK(received_count == 1 && received[0].kind == BGPD_IPC_SCAN);

	daemon_state.prompt_kind = BGPD_PROMPT_PIN;
	snprintf(daemon_state.prompt, sizeof(daemon_state.prompt),
		 "Enter the PIN of the keyboard");
	CHECK(seen("Enter the PIN of the keyboard"));
	type("1234\n");
	CHECK(received_count == 2 && received[1].kind == BGPD_IPC_ACCEPT);
	CHECK(strcmp(received[1].input, "1234") == 0);

	bgpd_ipc_server_close(&server);
	CHECK(seen("Waiting for the daemon"));
	type("q");
	CHECK(finish() == 0);
	pump = NULL;
	rmdir(dir);
}

int main(int argc, char **argv)
{
	if (argc != 2) {
		fputs("usage: test_ui PROGRAM\n", stderr);
		return 2;
	}
	if (mkdtemp(config_home) == NULL)
		return 1;
	snprintf(config_folder, sizeof(config_folder), "%s/bluetooth-gpd",
		 config_home);
	snprintf(config_file, sizeof(config_file), "%s/config.toml",
		 config_folder);
	mkdir(config_folder, 0700);
	setenv("XDG_CONFIG_HOME", config_home, 1);
	test_options(argv[1]);
	test_config_options(argv[1]);
	test_configured_keys(argv[1]);
	test_demo(argv[1]);
	test_help(argv[1]);
	test_client(argv[1]);
	rmdir(config_folder);
	rmdir(config_home);
	if (failures) {
		fprintf(stderr, "%d check(s) failed\n", failures);
		return 1;
	}
	puts("all tests passed");
	return 0;
}
