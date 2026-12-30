/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 Chris <goabonga@pm.me> */

/*
 * audio.h - SBC audio streaming to a Bluetooth sink.
 *
 * Owns an AVDTP connection (see avdtp.h), encodes PCM audio with libsbc
 * and sends it in real time. The stream starts when there is audio to play
 * and is suspended when it ends. The audio is a test tone, played with
 * bgpd_audio_tone() and generated on demand, or the PCM of a client given
 * by bgpd_audio_attach() (the ALSA plugin, see streams.h for how it gets
 * here): signed 16-bit little-endian stereo PCM at the rate of the stream,
 * taken at the speed of the stream, so that a client that writes too fast
 * waits.
 */
#ifndef BGPD_AUDIO_H
#define BGPD_AUDIO_H

#include <sbc/sbc.h>

#include "avdtp.h"
#include "avrcp.h"
#include "mgmt.h"

#define BGPD_AUDIO_RING 131072U

struct bgpd_audio {
	struct bgpd_avdtp avdtp;
	struct bgpd_avrcp avrcp; /* hardware volume of the device */
	sbc_t sbc;
	bool encoding;	   /* sbc is initialised for the current stream */
	size_t frame_pcm;  /* bytes of PCM for one SBC frame */
	size_t frame_size; /* bytes of one SBC frame */
	unsigned int frame_samples; /* samples of each channel in a frame */
	uint64_t epoch;		    /* clock of the first frame */
	unsigned int lead_ms;	    /* audio is sent this far ahead of it */
	uint64_t frames_sent;
	bool sent_any;	     /* a frame was sent in this stream */
	unsigned int volume; /* 0 to 100: gain applied before the encoder */
	bool hw_volume;	     /* the device applies the volume itself (AVRCP) */
	bool avrcp_tried;   /* the control channel was opened for this device */
	uint32_t tone_ms;   /* test tone asked for, until the stream starts */
	uint32_t tone_left; /* samples of test tone still to play */
	uint32_t tone_phase; /* position in the tone, in samples */
	int client;	     /* the client whose PCM is played, or -1 */
	uint8_t ring[BGPD_AUDIO_RING]; /* PCM received, not yet encoded */
	size_t ring_head, ring_used;
	char status[BGPD_AVDTP_STATUS_SIZE];
	bool changed; /* status was updated */
};

void bgpd_audio_init(struct bgpd_audio *audio);

/*
 * Sets the volume, 0 to 100: on the device when it has an absolute volume
 * (AVRCP), else as a gain applied to the audio before it is encoded.
 */
void bgpd_audio_set_volume(struct bgpd_audio *audio, unsigned int percent);

/*
 * Sets the playback lead: the audio is sent this far ahead of real time, to
 * absorb the polling delay, and is heard that much later. The value is kept
 * within BGPD_LEAD_MIN_MS and BGPD_LEAD_MAX_MS (see mgmt.h) and outlives
 * the connection. A stream being played follows at once, without a gap or
 * a repeat: a shorter lead holds the audio back until the device has played
 * the difference, a longer one sends the difference as soon as there is
 * audio for it.
 */
void bgpd_audio_set_lead(struct bgpd_audio *audio, unsigned int milliseconds);

/*
 * Gives the device a client whose greeting was read (see streams.h): it is
 * told the rate of the stream and its PCM is then played. The client is
 * refused (rate 0) and closed when the device is not ready for audio or
 * already has a client. Returns -1 then.
 */
int bgpd_audio_attach(struct bgpd_audio *audio, int fd);

/* Starts connecting to a paired Classic audio device. */
int bgpd_audio_connect(struct bgpd_audio *audio,
		       const uint8_t addr[BGPD_ADDR_SIZE], const char *name);

/*
 * Plays a 440 Hz tone for the given time. The stream starts as soon as the
 * connection is ready, and the tone is queued until then.
 */
int bgpd_audio_tone(struct bgpd_audio *audio, unsigned int milliseconds);

/* Advances the connection and sends the audio that is due. */
void bgpd_audio_poll(struct bgpd_audio *audio);

/* True while the connection is open or opening. */
bool bgpd_audio_active(const struct bgpd_audio *audio);

/* True while audio is being sent, and the caller should poll often. */
bool bgpd_audio_streaming(const struct bgpd_audio *audio);

/* Stops the stream and closes the connection to the device. */
void bgpd_audio_close(struct bgpd_audio *audio);

#endif /* BGPD_AUDIO_H */
