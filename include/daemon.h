/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 Chris <goabonga@pm.me> */

/*
 * daemon.h - keeps the paired BLE devices connected.
 *
 * The daemon owns the management socket and one HID-over-GATT connection
 * per paired LE device. When a link drops or a device is out of range, the
 * connection is tried again after a delay, so the devices stay usable
 * without any interface running. A device whose automatic connection was
 * turned off, a setting kept in the key store, is only connected when a
 * connection is asked, once.
 */
#ifndef BGPD_DAEMON_H
#define BGPD_DAEMON_H

#include <stdio.h>

#include "audio.h"
#include "hog.h"
#include "ipc.h"
#include "mgmt.h"
#include "streams.h"
#include "voice.h"

#define BGPD_DAEMON_SLOTS 8
#define BGPD_DAEMON_AUDIOS BGPD_MAX_AUDIO
#define BGPD_DAEMON_RETRY_MS 5000

struct bgpd_daemon_slot {
	bool used;
	bool held;  /* disconnected on purpose: no automatic connection */
	bool asked; /* a connection was asked: tried once in any case */
	uint8_t addr[BGPD_ADDR_SIZE];
	uint64_t retry; /* bgpd_now() of the next connection attempt */
	struct bgpd_hog hog;
};

/* A Classic audio device in use: its stream and its microphone. */
struct bgpd_daemon_audio {
	bool used;
	struct bgpd_audio audio;
	struct bgpd_voice voice;
};

struct bgpd_daemon {
	struct bgpd_mgmt *mgmt;
	FILE *log;		       /* messages, or NULL */
	char logged[BGPD_STATUS_SIZE]; /* the last message written to log */
	struct bgpd_daemon_slot slots[BGPD_DAEMON_SLOTS];
	struct bgpd_daemon_audio audios[BGPD_DAEMON_AUDIOS];
	size_t last_audio; /* index of the audio device connected last */
	struct bgpd_streams streams;
	unsigned int lead_ms; /* playback lead of every audio device */
	struct bgpd_ipc_server ipc;
};

void bgpd_daemon_init(struct bgpd_daemon *daemon, struct bgpd_mgmt *mgmt,
		      FILE *log);

/*
 * Starts serving the control socket at path: interfaces then see the state
 * and send commands (scan, pair, connect...) through bgpd_daemon_poll().
 */
int bgpd_daemon_listen(struct bgpd_daemon *daemon, const char *path);

/*
 * Starts serving the PCM clients (see streams.h): playback and capture of
 * the audio devices, each client being given the device its greeting names.
 */
int bgpd_daemon_listen_streams(struct bgpd_daemon *daemon,
			       const char *audio_path,
			       const char *capture_path);

/*
 * Sets the playback lead of the audio devices, connected or not yet (see
 * bgpd_audio_set_lead()): streams being played follow at once. It is
 * BGPD_LEAD_DEFAULT_MS until then, and interfaces change it with the "lead"
 * command.
 */
void bgpd_daemon_set_lead(struct bgpd_daemon *daemon,
			  unsigned int milliseconds);

/*
 * Reads a playback lead as the command line gives it: a number of
 * milliseconds from BGPD_LEAD_MIN_MS to BGPD_LEAD_MAX_MS. False otherwise.
 */
bool bgpd_daemon_parse_lead(const char *text, unsigned int *milliseconds);

/*
 * Reads the management socket, serves the interfaces, then advances every
 * connection and starts the ones that are due. Nothing blocks.
 */
void bgpd_daemon_poll(struct bgpd_daemon *daemon);

/*
 * Writes the status of the manager to the log when it is not the last
 * message the log received.
 */
void bgpd_daemon_log_changes(struct bgpd_daemon *daemon);

/* True while audio is sent, and the caller should poll often. */
bool bgpd_daemon_streaming(const struct bgpd_daemon *daemon);

/* Number of devices currently serving input. */
size_t bgpd_daemon_running(const struct bgpd_daemon *daemon);

/* Drops every connection. */
void bgpd_daemon_close(struct bgpd_daemon *daemon);

#endif /* BGPD_DAEMON_H */
