/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 Chris <goabonga@pm.me> */

#include "store.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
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

static char dir[256];
static struct bgpd_store a, b;
static struct bgpd_devices devices;

static void link_key(uint8_t *data, uint8_t first)
{
	memset(data, 0, 25);
	data[0] = first;
	data[6] = BGPD_ADDR_BREDR;
	data[7] = 4;
}

static void ltk_key(uint8_t *data, uint8_t first)
{
	memset(data, 0, 36);
	data[0] = first;
	data[6] = BGPD_ADDR_LE_PUBLIC;
	data[9] = 16;
}

static void test_default_dir(void)
{
	char path[128];

	setenv("XDG_STATE_HOME", "/state", 1);
	CHECK(bgpd_store_default_dir(path, sizeof(path)) == 0);
	CHECK(strcmp(path, "/state/bluetooth") == 0);
	setenv("XDG_STATE_HOME", "relative", 1);
	setenv("HOME", "/home/u", 1);
	CHECK(bgpd_store_default_dir(path, sizeof(path)) == 0);
	CHECK(strcmp(path, "/home/u/.local/state/bluetooth") == 0);
	CHECK(bgpd_store_default_dir(path, 8) == -1 && errno == ENAMETOOLONG);
}

static void test_add_and_reload(void)
{
	uint8_t link[25], ltk[36];

	link_key(link, 1);
	ltk_key(ltk, 2);
	CHECK(bgpd_store_open(&a, dir) == 0);
	CHECK(bgpd_store_load(&a, "ctl.keys") == 0 && a.count == 0);
	CHECK(bgpd_store_add(&a, BGPD_KEY_LINK, link, sizeof(link)) == 0);
	CHECK(bgpd_store_add(&a, BGPD_KEY_LTK, ltk, sizeof(ltk)) == 0);
	link[24] = 9; /* replaces the key of the same device */
	CHECK(bgpd_store_add(&a, BGPD_KEY_LINK, link, sizeof(link)) == 0);
	CHECK(a.count == 2);
	bgpd_store_close(&a);

	CHECK(bgpd_store_open(&b, dir) == 0);
	CHECK(bgpd_store_load(&b, "ctl.keys") == 0 && b.count == 2);
	CHECK(b.keys[0].data[24] == 9);
	bgpd_store_mark(&b, &devices);
	CHECK(devices.count == 2);
	CHECK(devices.items[0].paired && devices.items[0].saved);
	bgpd_store_close(&b);
}

static void test_lock(void)
{
	CHECK(bgpd_store_open(&a, dir) == 0);
	CHECK(bgpd_store_open(&b, dir) == -1 && errno == EWOULDBLOCK);
	bgpd_store_close(&a);
}

static void test_invalid(void)
{
	uint8_t link[25];

	link_key(link, 3);
	CHECK(bgpd_store_open(&a, dir) == 0);
	CHECK(bgpd_store_load(&a, "ctl.keys") == 0);
	CHECK(bgpd_store_add(&a, BGPD_KEY_LINK, link, 24) == -1);
	CHECK(errno == EINVAL);
	link[6] = BGPD_ADDR_LE_PUBLIC;
	CHECK(bgpd_store_add(&a, BGPD_KEY_LINK, link, 25) == -1);
	CHECK(bgpd_store_add(&a, 9, link, 25) == -1);
	CHECK(bgpd_store_add(&a, BGPD_KEY_LINK, link, 64) == -1);
	bgpd_store_close(&a);
}

static void test_forget(void)
{
	uint8_t addr[BGPD_ADDR_SIZE] = {1, 0, 0, 0, 0, 0, BGPD_ADDR_BREDR};

	CHECK(bgpd_store_open(&a, dir) == 0);
	CHECK(bgpd_store_load(&a, "ctl.keys") == 0 && a.count == 2);
	CHECK(bgpd_store_forget(&a, addr) == 0 && a.count == 1);
	bgpd_store_close(&a);
	CHECK(bgpd_store_open(&a, dir) == 0);
	CHECK(bgpd_store_load(&a, "ctl.keys") == 0 && a.count == 1);
	bgpd_store_close(&a);
}

static void test_corrupt_and_permissions(void)
{
	char path[300];
	int fd;

	snprintf(path, sizeof(path), "%s/bad.keys", dir);
	fd = open(path, O_WRONLY | O_CREAT, 0600);
	CHECK(fd >= 0 && write(fd, "garbage-garbage", 15) == 15);
	close(fd);
	CHECK(bgpd_store_open(&a, dir) == 0);
	CHECK(bgpd_store_load(&a, "bad.keys") == -1 && errno == EINVAL);
	CHECK(chmod(path, 0644) == 0);
	CHECK(bgpd_store_load(&a, "bad.keys") == -1 && errno == EPERM);
	bgpd_store_close(&a);

	CHECK(chmod(dir, 0755) == 0);
	CHECK(bgpd_store_open(&a, dir) == -1 && errno == EPERM);
	CHECK(chmod(dir, 0700) == 0);
}

/* Reads a file of the store; returns its size, or 0. */
static size_t slurp(const char *name, uint8_t *data, size_t size)
{
	char path[300];
	ssize_t n;
	int fd;

	snprintf(path, sizeof(path), "%s/%s", dir, name);
	fd = open(path, O_RDONLY);
	if (fd < 0)
		return 0;
	n = read(fd, data, size);
	close(fd);
	return n > 0 ? (size_t)n : 0;
}

static void spill(const char *name, const uint8_t *data, size_t size)
{
	char path[300];
	int fd;

	snprintf(path, sizeof(path), "%s/%s", dir, name);
	fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0600);
	CHECK(fd >= 0 && write(fd, data, size) == (ssize_t)size);
	close(fd);
}

static void test_settings(void)
{
	static uint8_t before[4096], after[4096];
	uint8_t mouse[36], keyboard[36], headset[25];
	const uint8_t unknown[BGPD_ADDR_SIZE] = {
	    9, 0, 0, 0, 0, 0, BGPD_ADDR_LE_PUBLIC};
	size_t size;

	ltk_key(mouse, 5);
	ltk_key(keyboard, 6);
	link_key(headset, 7);
	CHECK(bgpd_store_open(&a, dir) == 0);
	CHECK(bgpd_store_load(&a, "set.keys") == 0);
	CHECK(bgpd_store_add(&a, BGPD_KEY_LTK, mouse, 36) == 0);
	CHECK(bgpd_store_add(&a, BGPD_KEY_LTK, keyboard, 36) == 0);
	CHECK(bgpd_store_add(&a, BGPD_KEY_LINK, headset, 25) == 0);

	/* The automatic connection is on until it is turned off. */
	CHECK(bgpd_store_autoconnect(&a, mouse));
	CHECK(bgpd_store_autoconnect(&a, unknown));
	CHECK(bgpd_store_set_autoconnect(&a, unknown, false) == -1);
	CHECK(errno == ENOENT);
	CHECK(bgpd_store_set_autoconnect(&a, mouse, true) == 0);
	CHECK(slurp("set.keys.settings", after, sizeof(after)) == 0);

	/* Turning it off leaves the file of the keys as it was. */
	size = slurp("set.keys", before, sizeof(before));
	CHECK(size == 11 + 3 * 38);
	CHECK(bgpd_store_set_autoconnect(&a, mouse, false) == 0);
	CHECK(bgpd_store_set_autoconnect(&a, mouse, false) == 0);
	CHECK(!bgpd_store_autoconnect(&a, mouse));
	CHECK(bgpd_store_autoconnect(&a, keyboard));
	CHECK(a.setting_count == 1);
	CHECK(slurp("set.keys", after, sizeof(after)) == size);
	CHECK(memcmp(before, after, size) == 0);
	bgpd_store_close(&a);

	/* It is still off after a restart, and the keys are all there. */
	CHECK(bgpd_store_open(&b, dir) == 0);
	CHECK(bgpd_store_load(&b, "set.keys") == 0 && b.count == 3);
	CHECK(!bgpd_store_autoconnect(&b, mouse));
	CHECK(bgpd_store_autoconnect(&b, keyboard));
	CHECK(bgpd_store_set_autoconnect(&b, keyboard, false) == 0);

	/* A device that is forgotten and paired again starts over. */
	CHECK(bgpd_store_forget(&b, mouse) == 0 && b.count == 2);
	CHECK(bgpd_store_add(&b, BGPD_KEY_LTK, mouse, 36) == 0);
	CHECK(bgpd_store_autoconnect(&b, mouse));
	bgpd_store_close(&b);
	CHECK(bgpd_store_open(&a, dir) == 0);
	CHECK(bgpd_store_load(&a, "set.keys") == 0 && a.count == 3);
	CHECK(bgpd_store_autoconnect(&a, mouse));
	CHECK(!bgpd_store_autoconnect(&a, keyboard));

	/* Turned on again, nothing is left to keep. */
	CHECK(bgpd_store_set_autoconnect(&a, keyboard, true) == 0);
	CHECK(a.setting_count == 0);
	CHECK(bgpd_store_load(&a, "set.keys") == 0 && a.count == 3);
	CHECK(bgpd_store_autoconnect(&a, keyboard));

	/* It cannot be saved before a file is selected. */
	bgpd_store_close(&a);
	CHECK(bgpd_store_open(&a, dir) == 0);
	CHECK(bgpd_store_set_autoconnect(&a, mouse, false) == -1);
	bgpd_store_close(&a);
}

/* A store written by a version without settings, and damaged settings. */
static void test_settings_compatibility(void)
{
	static const uint8_t garbage[] = "garbage-garbage";
	uint8_t file[11 + 3 * 8] = {'B', 'G', 'P',  'D', 'S', 'E',
				    'T', '1', '\n', 3,	 0};
	uint8_t mouse[36], keyboard[36], data[64] = {0};

	ltk_key(mouse, 5);
	ltk_key(keyboard, 6);
	CHECK(bgpd_store_open(&a, dir) == 0);

	/* Only the file of the keys: every device is connected by itself. */
	{
		char path[300];

		snprintf(path, sizeof(path), "%s/set.keys.settings", dir);
		CHECK(unlink(path) == 0);
	}
	CHECK(bgpd_store_load(&a, "set.keys") == 0 && a.count == 3);
	CHECK(a.setting_count == 0 && bgpd_store_autoconnect(&a, mouse));

	/* Settings that cannot be read do not cost the keys. */
	spill("set.keys.settings", garbage, sizeof(garbage));
	CHECK(bgpd_store_load(&a, "set.keys") == 0 && a.count == 3);
	CHECK(a.setting_count == 0 && bgpd_store_autoconnect(&a, mouse));
	CHECK(bgpd_store_set_autoconnect(&a, mouse, false) == 0);
	CHECK(bgpd_store_load(&a, "set.keys") == 0 && a.count == 3);
	CHECK(!bgpd_store_autoconnect(&a, mouse));

	/*
	 * The settings of a device without key and the repeated ones are
	 * dropped; the flags this version does not know are kept.
	 */
	file[11] = 9;
	file[11 + 6] = BGPD_ADDR_LE_PUBLIC;
	file[11 + 7] = BGPD_SETTING_MANUAL;
	memcpy(file + 11 + 8, keyboard, BGPD_ADDR_SIZE);
	file[11 + 8 + 7] = 0x80;
	memcpy(file + 11 + 16, keyboard, BGPD_ADDR_SIZE);
	file[11 + 16 + 7] = BGPD_SETTING_MANUAL;
	spill("set.keys.settings", file, sizeof(file));
	CHECK(bgpd_store_load(&a, "set.keys") == 0 && a.count == 3);
	CHECK(a.setting_count == 1 && bgpd_store_autoconnect(&a, mouse));
	CHECK(bgpd_store_autoconnect(&a, keyboard));
	CHECK(bgpd_store_set_autoconnect(&a, keyboard, false) == 0);
	CHECK(bgpd_store_set_autoconnect(&a, keyboard, true) == 0);
	CHECK(slurp("set.keys.settings", data, sizeof(data)) == 11 + 8);
	CHECK(data[9] == 1 && data[11] == 6 && data[11 + 7] == 0x80);

	/* A truncated file is not read at all. */
	spill("set.keys.settings", file, sizeof(file) - 1);
	CHECK(bgpd_store_load(&a, "set.keys") == 0 && a.count == 3);
	CHECK(a.setting_count == 0);
	bgpd_store_close(&a);
}

/* Copies a text without its end, as the files hold their names. */
static void text(uint8_t *out, const char *from)
{
	while (*from != '\0')
		*out++ = (uint8_t)*from++;
}

/* True when the saved name of the device is the expected one. */
static bool named(const struct bgpd_store *store, const uint8_t *addr,
		  const char *expected)
{
	const char *name = bgpd_store_name(store, addr);

	return name != NULL && strcmp(name, expected) == 0;
}

static void test_names(void)
{
	static uint8_t before[4096], after[4096], file[11 + 3 * 256];
	static const uint8_t garbage[] = "garbage-garbage";
	static char long_name[400];
	uint8_t mouse[36], headset[25], identity[23] = {0};
	const uint8_t unknown[BGPD_ADDR_SIZE] = {
	    9, 0, 0, 0, 0, 0, BGPD_ADDR_LE_PUBLIC};
	struct bgpd_device *device;
	size_t size;

	ltk_key(mouse, 5);
	link_key(headset, 7);
	identity[0] = 8;
	identity[6] = BGPD_ADDR_LE_PUBLIC;
	CHECK(bgpd_store_open(&a, dir) == 0);
	CHECK(bgpd_store_load(&a, "nam.keys") == 0);
	CHECK(bgpd_store_add(&a, BGPD_KEY_LTK, mouse, 36) == 0);
	CHECK(bgpd_store_add(&a, BGPD_KEY_LINK, headset, 25) == 0);
	CHECK(bgpd_store_add(&a, BGPD_KEY_IRK, identity, 23) == 0);

	/* Only a device that has a pairing key gets a name, and not an empty
	 * one. */
	CHECK(bgpd_store_name(&a, mouse) == NULL);
	CHECK(bgpd_store_set_name(&a, unknown, "Stranger") == -1 &&
	      errno == ENOENT);
	CHECK(bgpd_store_set_name(&a, identity, "Identity") == -1 &&
	      errno == ENOENT);
	CHECK(bgpd_store_set_name(&a, mouse, "") == -1 && errno == EINVAL);
	CHECK(slurp("nam.keys.names", after, sizeof(after)) == 0);

	/* The names are in their own file: the file of the keys is not
	 * touched. */
	size = slurp("nam.keys", before, sizeof(before));
	CHECK(bgpd_store_set_name(&a, mouse, "Mouse") == 0);
	CHECK(bgpd_store_set_name(&a, headset, "Headset") == 0);
	CHECK(named(&a, mouse, "Mouse"));
	CHECK(slurp("nam.keys", after, sizeof(after)) == size);
	CHECK(memcmp(before, after, size) == 0);
	CHECK(slurp("nam.keys.names", after, sizeof(after)) == 11 + 2 * 256);

	/* The same name is not written again; a new one replaces the old. */
	{
		struct stat first, second;
		char path[300];

		snprintf(path, sizeof(path), "%s/nam.keys.names", dir);
		CHECK(stat(path, &first) == 0);
		CHECK(bgpd_store_set_name(&a, mouse, "Mouse") == 0);
		CHECK(stat(path, &second) == 0);
		CHECK(first.st_ino == second.st_ino);
		CHECK(bgpd_store_set_name(&a, mouse, "Travel mouse") == 0);
		CHECK(stat(path, &second) == 0);
		CHECK(first.st_ino != second.st_ino && a.name_count == 2);
	}

	/* A name longer than a device name is cut. */
	memset(long_name, 'x', sizeof(long_name) - 1);
	CHECK(bgpd_store_set_name(&a, headset, long_name) == 0);
	memset(long_name + BGPD_NAME_SIZE - 1, 0,
	       sizeof(long_name) - (BGPD_NAME_SIZE - 1));
	CHECK(named(&a, headset, long_name));
	CHECK(bgpd_store_set_name(&a, headset, "Headset") == 0);
	bgpd_store_close(&a);

	/* Another run finds the names and gives them to the devices, unless
	 * a device already goes by a name. */
	CHECK(bgpd_store_open(&b, dir) == 0);
	CHECK(bgpd_store_load(&b, "nam.keys") == 0 && b.name_count == 2);
	memset(&devices, 0, sizeof(devices));
	device = bgpd_devices_get(&devices, headset);
	CHECK(device != NULL);
	if (device != NULL)
		snprintf(device->name, sizeof(device->name),
			 "Heard on the air");
	bgpd_store_mark(&b, &devices);
	CHECK(device != NULL && strcmp(device->name, "Heard on the air") == 0);
	device = bgpd_devices_get(&devices, mouse);
	CHECK(device != NULL && device->paired &&
	      strcmp(device->name, "Travel mouse") == 0);

	/* Forgetting a device drops its name with its keys. */
	CHECK(bgpd_store_forget(&b, mouse) == 0);
	CHECK(bgpd_store_name(&b, mouse) == NULL && b.name_count == 1);
	CHECK(slurp("nam.keys.names", after, sizeof(after)) == 11 + 256);
	CHECK(bgpd_store_load(&b, "nam.keys") == 0 && b.name_count == 1);
	CHECK(named(&b, headset, "Headset"));

	/* Names that cannot be read do not cost the keys. */
	spill("nam.keys.names", garbage, sizeof(garbage));
	CHECK(bgpd_store_load(&b, "nam.keys") == 0 && b.count == 2);
	CHECK(b.name_count == 0 && bgpd_store_name(&b, headset) == NULL);

	/*
	 * The name of a device without key, an empty one, one without its
	 * end and a repeated one are dropped.
	 */
	text(file, "BGPDNAM1\n");
	file[9] = 3;
	memcpy(file + 11, unknown, BGPD_ADDR_SIZE);
	file[11 + 7] = 'U';
	memcpy(file + 11 + 256, headset, BGPD_ADDR_SIZE);
	memset(file + 11 + 256 + 7, 'h', 249);
	memcpy(file + 11 + 512, headset, BGPD_ADDR_SIZE);
	spill("nam.keys.names", file, sizeof(file));
	CHECK(bgpd_store_load(&b, "nam.keys") == 0 && b.count == 2);
	CHECK(b.name_count == 0);
	memset(file + 11 + 256 + 7, 0, 249);
	text(file + 11 + 256 + 7, "First");
	text(file + 11 + 512 + 7, "Second");
	spill("nam.keys.names", file, sizeof(file));
	CHECK(bgpd_store_load(&b, "nam.keys") == 0 && b.name_count == 1);
	CHECK(named(&b, headset, "First"));

	/* A truncated file is not read at all. */
	spill("nam.keys.names", file, sizeof(file) - 1);
	CHECK(bgpd_store_load(&b, "nam.keys") == 0 && b.count == 2);
	CHECK(b.name_count == 0);
	bgpd_store_close(&b);
}

static void cleanup(const char *root)
{
	char path[300];
	const char *files[] = {
	    "nested/keys/ctl.keys", "nested/keys/bad.keys",
	    "nested/keys/set.keys", "nested/keys/set.keys.settings",
	    "nested/keys/nam.keys", "nested/keys/nam.keys.names",
	    "nested/keys/.lock"};
	const char *dirs[] = {"nested/keys", "nested", ""};

	for (size_t i = 0; i < sizeof(files) / sizeof(files[0]); i++) {
		snprintf(path, sizeof(path), "%s/%s", root, files[i]);
		unlink(path);
	}
	for (size_t i = 0; i < sizeof(dirs) / sizeof(dirs[0]); i++) {
		snprintf(path, sizeof(path), "%s/%s", root, dirs[i]);
		rmdir(path);
	}
}

int main(void)
{
	char template[] = "/tmp/bgpd-store-XXXXXX";

	if (mkdtemp(template) == NULL)
		return 1;
	snprintf(dir, sizeof(dir), "%s/nested/keys", template);
	test_default_dir();
	test_add_and_reload();
	test_lock();
	test_invalid();
	test_forget();
	test_settings();
	test_settings_compatibility();
	test_names();
	test_corrupt_and_permissions();
	cleanup(template);
	if (failures) {
		fprintf(stderr, "%d check(s) failed\n", failures);
		return 1;
	}
	puts("all tests passed");
	return 0;
}
