/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 Chris <goabonga@pm.me> */

#include "store.h"

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <pwd.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>

#define MAGIC_SIZE 9
#define HEADER_SIZE (MAGIC_SIZE + 2)
#define RECORD_SIZE (2 + BGPD_KEY_DATA_SIZE)
#define SETTING_SIZE (BGPD_ADDR_SIZE + 1)
#define SETTINGS_SUFFIX ".settings"
#define SETTINGS_NAME_SIZE (BGPD_STORE_FILE_SIZE + sizeof(SETTINGS_SUFFIX))
#define NAME_RECORD_SIZE (BGPD_ADDR_SIZE + BGPD_NAME_SIZE)
#define NAMES_SUFFIX ".names"
#define NAMES_NAME_SIZE (BGPD_STORE_FILE_SIZE + sizeof(NAMES_SUFFIX))

static const uint8_t magic[MAGIC_SIZE] = {'B', 'G', 'P', 'D', 'K',
					  'E', 'Y', '1', '\n'};
static const uint8_t settings_magic[MAGIC_SIZE] = {'B', 'G', 'P', 'D', 'S',
						   'E', 'T', '1', '\n'};
static const uint8_t names_magic[MAGIC_SIZE] = {'B', 'G', 'P', 'D', 'N',
						'A', 'M', '1', '\n'};

static int private_file(int fd)
{
	struct stat st;

	if (fstat(fd, &st) < 0)
		return -1;
	if (!S_ISREG(st.st_mode) || st.st_uid != geteuid() ||
	    (st.st_mode & 077U) != 0 || st.st_nlink != 1) {
		errno = EPERM;
		return -1;
	}
	return 0;
}

/*
 * Reads the private file name of the directory, at most size bytes.
 * Returns what was read, or -1 with errno set (ENOENT without the file).
 */
static ssize_t read_file(const struct bgpd_store *store, const char *name,
			 uint8_t *data, size_t size)
{
	size_t total = 0;
	int fd, saved;

	fd = openat(store->dirfd, name, O_RDONLY | O_NOFOLLOW | O_CLOEXEC);
	if (fd < 0)
		return -1;
	if (private_file(fd) < 0) {
		saved = errno;
		close(fd);
		errno = saved;
		return -1;
	}
	while (total < size) {
		ssize_t n = read(fd, data + total, size - total);

		if (n < 0 && errno == EINTR)
			continue;
		if (n < 0) {
			saved = errno;
			close(fd);
			errno = saved;
			return -1;
		}
		if (n == 0)
			break;
		total += (size_t)n;
	}
	close(fd);
	return (ssize_t)total;
}

int bgpd_store_default_dir(char *buffer, size_t size)
{
	const char *base = getenv("XDG_STATE_HOME");
	const char *suffix = "/bluetooth";
	struct passwd *pw;
	int length;

	if (base == NULL || base[0] != '/') {
		base = getenv("HOME");
		if (base == NULL || base[0] != '/') {
			pw = getpwuid(geteuid());
			base = pw != NULL ? pw->pw_dir : NULL;
		}
		if (base == NULL || base[0] != '/') {
			errno = ENOENT;
			return -1;
		}
		suffix = "/.local/state/bluetooth";
	}
	length = snprintf(buffer, size, "%s%s", base, suffix);
	if (length < 0 || (size_t)length >= size) {
		errno = ENAMETOOLONG;
		return -1;
	}
	return 0;
}

static int make_parents(const char *directory)
{
	char path[PATH_MAX];
	size_t length = strlen(directory);

	if (length >= sizeof(path)) {
		errno = ENAMETOOLONG;
		return -1;
	}
	memcpy(path, directory, length + 1);
	for (char *p = path + 1; *p != '\0'; p++) {
		if (*p != '/')
			continue;
		*p = '\0';
		if (mkdir(path, 0700) < 0 && errno != EEXIST)
			return -1;
		*p = '/';
	}
	return 0;
}

int bgpd_store_open(struct bgpd_store *store, const char *dir)
{
	struct stat st;
	int saved;

	store->dirfd = store->lockfd = -1;
	store->count = 0;
	store->setting_count = 0;
	store->file[0] = '\0';
	if (dir == NULL || dir[0] == '\0') {
		errno = EINVAL;
		return -1;
	}
	if (make_parents(dir) < 0 || (mkdir(dir, 0700) < 0 && errno != EEXIST))
		return -1;
	store->dirfd =
	    open(dir, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
	if (store->dirfd < 0)
		return -1;
	if (fstat(store->dirfd, &st) < 0)
		goto fail;
	if (st.st_uid != geteuid() || (st.st_mode & 077U) != 0) {
		errno = EPERM;
		goto fail;
	}
	store->lockfd = openat(store->dirfd, ".lock",
			       O_RDWR | O_CREAT | O_NOFOLLOW | O_CLOEXEC, 0600);
	if (store->lockfd < 0 || private_file(store->lockfd) < 0 ||
	    flock(store->lockfd, LOCK_EX | LOCK_NB) < 0)
		goto fail;
	return 0;
fail:
	saved = errno;
	bgpd_store_close(store);
	errno = saved;
	return -1;
}

void bgpd_store_close(struct bgpd_store *store)
{
	if (store->lockfd >= 0)
		close(store->lockfd);
	if (store->dirfd >= 0)
		close(store->dirfd);
	store->dirfd = store->lockfd = -1;
}

static void put16(uint8_t *p, uint16_t n)
{
	p[0] = (uint8_t)(n & 0xffU);
	p[1] = (uint8_t)(n >> 8U);
}

static uint16_t get16(const uint8_t *p)
{
	return (uint16_t)(p[0] | ((unsigned int)p[1] << 8U));
}

static int write_all(int fd, const uint8_t *data, size_t size)
{
	while (size > 0) {
		ssize_t n = write(fd, data, size);

		if (n < 0 && errno == EINTR)
			continue;
		if (n <= 0)
			return -1;
		data += n;
		size -= (size_t)n;
	}
	return 0;
}

/* Replaces the file name of the directory by data, at once or not at all. */
static int replace_file(struct bgpd_store *store, const char *name,
			const uint8_t *data, size_t size)
{
	char tmp[BGPD_STORE_FILE_SIZE + 48];
	int fd, result, saved;

	snprintf(tmp, sizeof(tmp), ".%s.%ld.tmp", name, (long)getpid());
	fd = openat(store->dirfd, tmp,
		    O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600);
	if (fd < 0)
		return -1;
	result = write_all(fd, data, size);
	if (result == 0)
		result = fsync(fd);
	saved = errno;
	if (close(fd) < 0 && result == 0) {
		result = -1;
		saved = errno;
	}
	if (result == 0 &&
	    renameat(store->dirfd, tmp, store->dirfd, name) < 0) {
		result = -1;
		saved = errno;
	}
	if (result == 0 && fsync(store->dirfd) < 0) {
		result = -1;
		saved = errno;
	}
	if (result < 0) {
		unlinkat(store->dirfd, tmp, 0);
		errno = saved;
	}
	return result;
}

static int save(struct bgpd_store *store)
{
	static uint8_t data[HEADER_SIZE + BGPD_MAX_KEYS * RECORD_SIZE];
	size_t size = HEADER_SIZE + store->count * RECORD_SIZE;

	if (store->dirfd < 0 || store->file[0] == '\0') {
		errno = EBADF;
		return -1;
	}
	memset(data, 0, size);
	memcpy(data, magic, MAGIC_SIZE);
	put16(data + MAGIC_SIZE, (uint16_t)store->count);
	for (size_t i = 0; i < store->count; i++) {
		uint8_t *record = data + HEADER_SIZE + i * RECORD_SIZE;

		record[0] = store->keys[i].kind;
		record[1] = store->keys[i].length;
		memcpy(record + 2, store->keys[i].data, store->keys[i].length);
	}
	return replace_file(store, store->file, data, size);
}

/* True when the device has a key that makes it a paired one. */
static bool has_key(const struct bgpd_store *store,
		    const uint8_t addr[BGPD_ADDR_SIZE])
{
	for (size_t i = 0; i < store->count; i++)
		if (store->keys[i].kind != BGPD_KEY_IRK &&
		    memcmp(store->keys[i].data, addr, BGPD_ADDR_SIZE) == 0)
			return true;
	return false;
}

/* The index of the settings of the device, or setting_count. */
static size_t find_setting(const struct bgpd_store *store,
			   const uint8_t addr[BGPD_ADDR_SIZE])
{
	size_t i = 0;

	while (i < store->setting_count &&
	       memcmp(store->settings[i].addr, addr, BGPD_ADDR_SIZE) != 0)
		i++;
	return i;
}

/* Drops the settings that hold no flag: they are the default ones. */
static void compact_settings(struct bgpd_store *store)
{
	for (size_t i = 0; i < store->setting_count;) {
		if (store->settings[i].flags == 0)
			store->settings[i] =
			    store->settings[--store->setting_count];
		else
			i++;
	}
}

static void settings_name(const struct bgpd_store *store,
			  char name[SETTINGS_NAME_SIZE])
{
	snprintf(name, SETTINGS_NAME_SIZE, "%s%s", store->file,
		 SETTINGS_SUFFIX);
}

static int save_settings(struct bgpd_store *store)
{
	uint8_t data[HEADER_SIZE + BGPD_MAX_KEYS * SETTING_SIZE];
	char name[SETTINGS_NAME_SIZE];
	size_t count = 0;

	if (store->dirfd < 0 || store->file[0] == '\0') {
		errno = EBADF;
		return -1;
	}
	for (size_t i = 0; i < store->setting_count; i++) {
		uint8_t *record = data + HEADER_SIZE + count * SETTING_SIZE;

		if (store->settings[i].flags == 0)
			continue;
		memcpy(record, store->settings[i].addr, BGPD_ADDR_SIZE);
		record[BGPD_ADDR_SIZE] = store->settings[i].flags;
		count++;
	}
	memcpy(data, settings_magic, MAGIC_SIZE);
	put16(data + MAGIC_SIZE, (uint16_t)count);
	settings_name(store, name);
	return replace_file(store, name, data,
			    HEADER_SIZE + count * SETTING_SIZE);
}

/*
 * Reads the settings of the devices that have a key. Nothing here can make
 * the keys unusable: a file that is absent, not private or malformed
 * leaves every device with the default settings.
 */
static void load_settings(struct bgpd_store *store)
{
	uint8_t data[HEADER_SIZE + BGPD_MAX_KEYS * SETTING_SIZE + 1];
	char name[SETTINGS_NAME_SIZE];
	size_t total, count;
	ssize_t n;

	settings_name(store, name);
	n = read_file(store, name, data, sizeof(data));
	if (n < 0)
		return;
	total = (size_t)n;
	if (total < HEADER_SIZE ||
	    memcmp(data, settings_magic, MAGIC_SIZE) != 0)
		return;
	count = get16(data + MAGIC_SIZE);
	if (count > BGPD_MAX_KEYS ||
	    total != HEADER_SIZE + count * SETTING_SIZE)
		return;
	for (size_t i = 0; i < count; i++) {
		const uint8_t *r = data + HEADER_SIZE + i * SETTING_SIZE;
		struct bgpd_setting *s;

		if (r[BGPD_ADDR_SIZE] == 0 || !has_key(store, r) ||
		    find_setting(store, r) < store->setting_count)
			continue;
		s = &store->settings[store->setting_count++];
		memcpy(s->addr, r, BGPD_ADDR_SIZE);
		s->flags = r[BGPD_ADDR_SIZE];
	}
}

/* The index of the saved name of the device, or name_count. */
static size_t find_name(const struct bgpd_store *store,
			const uint8_t addr[BGPD_ADDR_SIZE])
{
	size_t i = 0;

	while (i < store->name_count &&
	       memcmp(store->names[i].addr, addr, BGPD_ADDR_SIZE) != 0)
		i++;
	return i;
}

static void names_name(const struct bgpd_store *store,
		       char name[NAMES_NAME_SIZE])
{
	snprintf(name, NAMES_NAME_SIZE, "%s%s", store->file, NAMES_SUFFIX);
}

static int save_names(struct bgpd_store *store)
{
	static uint8_t data[HEADER_SIZE + BGPD_MAX_KEYS * NAME_RECORD_SIZE];
	size_t size = HEADER_SIZE + store->name_count * NAME_RECORD_SIZE;
	char name[NAMES_NAME_SIZE];

	if (store->dirfd < 0 || store->file[0] == '\0') {
		errno = EBADF;
		return -1;
	}
	memset(data, 0, size);
	memcpy(data, names_magic, MAGIC_SIZE);
	put16(data + MAGIC_SIZE, (uint16_t)store->name_count);
	for (size_t i = 0; i < store->name_count; i++) {
		uint8_t *record = data + HEADER_SIZE + i * NAME_RECORD_SIZE;

		memcpy(record, store->names[i].addr, BGPD_ADDR_SIZE);
		memcpy(record + BGPD_ADDR_SIZE, store->names[i].name,
		       strlen(store->names[i].name));
	}
	names_name(store, name);
	return replace_file(store, name, data, size);
}

/*
 * Reads the names of the devices that have a key. As for the settings,
 * nothing here can make the keys unusable: a file that is absent, not
 * private or malformed leaves every device without a saved name.
 */
static void load_names(struct bgpd_store *store)
{
	static uint8_t data[HEADER_SIZE + BGPD_MAX_KEYS * NAME_RECORD_SIZE + 1];
	char name[NAMES_NAME_SIZE];
	size_t total, count;
	ssize_t n;

	names_name(store, name);
	n = read_file(store, name, data, sizeof(data));
	if (n < 0)
		return;
	total = (size_t)n;
	if (total < HEADER_SIZE || memcmp(data, names_magic, MAGIC_SIZE) != 0)
		return;
	count = get16(data + MAGIC_SIZE);
	if (count > BGPD_MAX_KEYS ||
	    total != HEADER_SIZE + count * NAME_RECORD_SIZE)
		return;
	for (size_t i = 0; i < count; i++) {
		const uint8_t *r = data + HEADER_SIZE + i * NAME_RECORD_SIZE;
		struct bgpd_saved_name *saved;

		/* An empty name, or one without its end, is not a name. */
		if (r[BGPD_ADDR_SIZE] == 0 || r[NAME_RECORD_SIZE - 1] != 0 ||
		    !has_key(store, r) ||
		    find_name(store, r) < store->name_count)
			continue;
		saved = &store->names[store->name_count++];
		memcpy(saved->addr, r, BGPD_ADDR_SIZE);
		memcpy(saved->name, r + BGPD_ADDR_SIZE, BGPD_NAME_SIZE);
	}
}

static bool valid_key(const struct bgpd_key *key)
{
	const uint8_t *d = key->data;

	switch (key->kind) {
	case BGPD_KEY_LINK:
		return key->length == 25 && d[6] == BGPD_ADDR_BREDR &&
		       d[7] <= 8 && d[7] != 3 && d[24] <= 16;
	case BGPD_KEY_LTK:
		return key->length == 36 &&
		       (d[6] == BGPD_ADDR_LE_PUBLIC ||
			d[6] == BGPD_ADDR_LE_RANDOM) &&
		       d[7] <= 3 && d[8] <= 1 && d[9] >= 7 && d[9] <= 16;
	case BGPD_KEY_IRK:
		return key->length == 23 && (d[6] == BGPD_ADDR_LE_PUBLIC ||
					     d[6] == BGPD_ADDR_LE_RANDOM);
	default:
		return false;
	}
}

int bgpd_store_load(struct bgpd_store *store, const char *file)
{
	static uint8_t data[HEADER_SIZE + BGPD_MAX_KEYS * RECORD_SIZE + 1];
	size_t total, count;
	ssize_t n;

	store->count = 0;
	store->setting_count = 0;
	store->name_count = 0;
	if (snprintf(store->file, sizeof(store->file), "%s", file) >=
	    (int)sizeof(store->file)) {
		store->file[0] = '\0';
		errno = ENAMETOOLONG;
		return -1;
	}
	n = read_file(store, store->file, data, sizeof(data));
	if (n < 0)
		return errno == ENOENT ? 0 : -1;
	total = (size_t)n;
	errno = EINVAL;
	if (total < HEADER_SIZE || memcmp(data, magic, MAGIC_SIZE) != 0)
		return -1;
	count = get16(data + MAGIC_SIZE);
	if (count > BGPD_MAX_KEYS || total != HEADER_SIZE + count * RECORD_SIZE)
		return -1;
	for (size_t i = 0; i < count; i++) {
		const uint8_t *r = data + HEADER_SIZE + i * RECORD_SIZE;
		struct bgpd_key key = {.kind = r[0], .length = r[1]};

		memcpy(key.data, r + 2, sizeof(key.data));
		if (!valid_key(&key))
			return -1;
		store->keys[store->count++] = key;
	}
	load_settings(store);
	load_names(store);
	return 0;
}

void bgpd_store_mark(const struct bgpd_store *store,
		     struct bgpd_devices *devices)
{
	for (size_t i = 0; i < store->count; i++) {
		struct bgpd_device *device;

		if (store->keys[i].kind == BGPD_KEY_IRK)
			continue;
		device = bgpd_devices_get(devices, store->keys[i].data);
		if (device != NULL) {
			char address[BGPD_ADDR_TEXT];
			const char *name;

			device->paired = device->saved = true;
			bgpd_address_format(device->addr, address);
			name = bgpd_store_name(store, device->addr);
			if (name != NULL && strcmp(device->name, address) == 0)
				snprintf(device->name, sizeof(device->name),
					 "%s", name);
		}
	}
}

int bgpd_store_add(struct bgpd_store *store, uint8_t kind, const uint8_t *data,
		   size_t length)
{
	struct bgpd_key key = {.kind = kind};
	size_t slot = store->count;

	if (length > BGPD_KEY_DATA_SIZE) {
		errno = EINVAL;
		return -1;
	}
	key.length = (uint8_t)length;
	memcpy(key.data, data, length);
	if (!valid_key(&key)) {
		errno = EINVAL;
		return -1;
	}
	for (size_t i = 0; i < store->count; i++) {
		const struct bgpd_key *k = &store->keys[i];

		if (k->kind == kind && memcmp(k->data, data, 7) == 0 &&
		    (kind != BGPD_KEY_LTK || k->data[8] == data[8])) {
			slot = i;
			break;
		}
	}
	if (slot == BGPD_MAX_KEYS) {
		errno = ENOSPC;
		return -1;
	}
	store->keys[slot] = key;
	if (slot == store->count)
		store->count++;
	return save(store);
}

int bgpd_store_forget(struct bgpd_store *store,
		      const uint8_t addr[BGPD_ADDR_SIZE])
{
	size_t setting = find_setting(store, addr);
	size_t name = find_name(store, addr);
	int result, saved;

	for (size_t i = 0; i < store->count;) {
		if (memcmp(store->keys[i].data, addr, BGPD_ADDR_SIZE) == 0)
			store->keys[i] = store->keys[--store->count];
		else
			i++;
	}
	result = save(store);
	saved = errno;
	if (setting < store->setting_count) {
		store->settings[setting].flags = 0;
		compact_settings(store);
		if (save_settings(store) < 0 && result == 0) {
			result = -1;
			saved = errno;
		}
	}
	if (name < store->name_count) {
		store->names[name] = store->names[--store->name_count];
		if (save_names(store) < 0 && result == 0) {
			result = -1;
			saved = errno;
		}
	}
	errno = saved;
	return result;
}

bool bgpd_store_autoconnect(const struct bgpd_store *store,
			    const uint8_t addr[BGPD_ADDR_SIZE])
{
	size_t i = find_setting(store, addr);

	return i == store->setting_count ||
	       (store->settings[i].flags & BGPD_SETTING_MANUAL) == 0;
}

int bgpd_store_set_autoconnect(struct bgpd_store *store,
			       const uint8_t addr[BGPD_ADDR_SIZE], bool on)
{
	size_t i = find_setting(store, addr);
	struct bgpd_setting *s = &store->settings[i];
	uint8_t old;
	int result;

	if (!has_key(store, addr)) {
		errno = ENOENT;
		return -1;
	}
	if (i == store->setting_count) {
		if (i == BGPD_MAX_KEYS) {
			errno = ENOSPC;
			return -1;
		}
		memcpy(s->addr, addr, BGPD_ADDR_SIZE);
		s->flags = 0;
		store->setting_count++;
	}
	old = s->flags;
	s->flags = on ? (uint8_t)(old & ~BGPD_SETTING_MANUAL)
		      : (uint8_t)(old | BGPD_SETTING_MANUAL);
	result = s->flags == old ? 0 : save_settings(store);
	/* What is in memory is what the file holds. */
	if (result < 0)
		s->flags = old;
	compact_settings(store);
	return result;
}

const char *bgpd_store_name(const struct bgpd_store *store,
			    const uint8_t addr[BGPD_ADDR_SIZE])
{
	size_t i = find_name(store, addr);

	return i < store->name_count ? store->names[i].name : NULL;
}

int bgpd_store_set_name(struct bgpd_store *store,
			const uint8_t addr[BGPD_ADDR_SIZE], const char *name)
{
	size_t i = find_name(store, addr);
	struct bgpd_saved_name old, *saved = &store->names[i];
	bool added = i == store->name_count;
	int result;

	if (name[0] == '\0') {
		errno = EINVAL;
		return -1;
	}
	if (!has_key(store, addr)) {
		errno = ENOENT;
		return -1;
	}
	if (added && i == BGPD_MAX_KEYS) {
		errno = ENOSPC;
		return -1;
	}
	if (!added && strncmp(saved->name, name, BGPD_NAME_SIZE - 1) == 0)
		return 0;
	if (added)
		store->name_count++;
	else
		old = *saved;
	memset(saved, 0, sizeof(*saved));
	memcpy(saved->addr, addr, BGPD_ADDR_SIZE);
	snprintf(saved->name, sizeof(saved->name), "%s", name);
	result = save_names(store);
	if (result < 0) {
		/* What is in memory stays what is on the disk. */
		int error = errno;

		if (added)
			store->name_count--;
		else
			*saved = old;
		errno = error;
	}
	return result;
}
