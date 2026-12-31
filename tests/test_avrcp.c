/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 Chris <goabonga@pm.me> */

#include "avrcp.h"

#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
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

static const uint8_t headset[BGPD_ADDR_SIZE] = {
    1, 2, 3, 4, 5, 6, BGPD_ADDR_BREDR};

static struct bgpd_avrcp a;
static int peer, channel;
static uint8_t frame[256];
static ssize_t frame_size;

static int open_channel(const uint8_t addr[BGPD_ADDR_SIZE])
{
	(void)addr;
	return channel;
}

static void start(void)
{
	int fds[2];

	CHECK(socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_NONBLOCK, 0, fds) == 0);
	channel = fds[0];
	peer = fds[1];
	bgpd_avrcp_init(&a);
	a.open_channel = open_channel;
}

/* The next command of the program, checked for its type and PDU. */
static void expect(uint8_t ctype, uint8_t pdu, size_t params)
{
	struct pollfd p = {.fd = peer, .events = POLLIN};

	if (poll(&p, 1, 1000) != 1) {
		CHECK(!"command expected");
		frame_size = 0;
		return;
	}
	frame_size = read(peer, frame, sizeof(frame));
	CHECK(frame_size == (ssize_t)(13 + params));
	CHECK((frame[0] & 3U) == 0 && frame[1] == 0x11 && frame[2] == 0x0e);
	CHECK(frame[3] == ctype && frame[4] == 0x48 && frame[5] == 0x00);
	CHECK(frame[6] == 0x00 && frame[7] == 0x19 && frame[8] == 0x58);
	CHECK(frame[9] == pdu && frame[10] == 0);
	CHECK(frame[12] == params);
}

/* A response of the device to the last command. */
static void respond(uint8_t ctype, uint8_t pdu, const uint8_t *params,
		    size_t length)
{
	uint8_t out[64] = {(uint8_t)((frame[0] & 0xf0U) | 2U),
			   0x11,
			   0x0e,
			   ctype,
			   0x48,
			   0x00,
			   0x00,
			   0x19,
			   0x58,
			   pdu,
			   0,
			   0,
			   (uint8_t)length};

	memcpy(out + 13, params, length);
	CHECK(write(peer, out, 13 + length) == (ssize_t)(13 + length));
	bgpd_avrcp_poll(&a);
}

static void test_volume(void)
{
	const uint8_t interim[] = {0x0d, 0x40};
	const uint8_t accepted[] = {32};
	const uint8_t changed[] = {0x0d, 0x7f};

	start();
	CHECK(bgpd_avrcp_connect(&a, headset) == 0);
	CHECK(a.state == BGPD_AVRCP_CONNECTING);
	bgpd_avrcp_poll(&a);
	CHECK(a.state == BGPD_AVRCP_ACTIVE);
	CHECK(bgpd_avrcp_set_volume(&a, 10) == -1); /* not known yet */

	/* The registration asks for the volume events. */
	expect(0x03, 0x31, 5);
	CHECK(frame[13] == 0x0d);
	respond(0x0f, 0x31, interim, sizeof(interim));
	CHECK(a.supported && a.volume == 50 && a.changed);
	a.changed = false;

	/* Setting the volume sends the device value, 25 % being 32/127. */
	CHECK(bgpd_avrcp_set_volume(&a, 25) == 0);
	expect(0x00, 0x50, 1);
	CHECK(frame[13] == 32);
	respond(0x09, 0x50, accepted, sizeof(accepted));
	CHECK(a.volume == 25 && a.changed);

	/* The buttons of the headset change it, and the program registers
	 * again. */
	respond(0x0d, 0x31, changed, sizeof(changed));
	CHECK(a.volume == 100);
	expect(0x03, 0x31, 5);

	/* The commands of the device are not implemented. */
	{
		const uint8_t command[] = {0x30, 0x11, 0x0e, 0x01, 0x48,
					   0x00, 0x00, 0x19, 0x58, 0x10,
					   0,	 0,    1,    0x03};

		CHECK(write(peer, command, sizeof(command)) ==
		      (ssize_t)sizeof(command));
		bgpd_avrcp_poll(&a);
		frame_size = read(peer, frame, sizeof(frame));
		CHECK(frame_size == (ssize_t)sizeof(command));
		CHECK((frame[0] & 0xf2U) == 0x32 && frame[3] == 0x08);
	}

	bgpd_avrcp_close(&a);
	CHECK(!bgpd_avrcp_active(&a) && a.volume == -1 && !a.supported);
	close(peer);
}

static void test_unsupported(void)
{
	start();
	CHECK(bgpd_avrcp_connect(&a, headset) == 0);
	bgpd_avrcp_poll(&a);
	expect(0x03, 0x31, 5);
	respond(0x08, 0x31, (const uint8_t[]){0x0d}, 1);
	CHECK(!a.supported && a.volume == -1);
	CHECK(bgpd_avrcp_set_volume(&a, 50) == -1);
	CHECK(a.state == BGPD_AVRCP_ACTIVE);
	bgpd_avrcp_close(&a);
	close(peer);
}

/* Sends a pass through command and returns the type of the answer. */
static uint8_t pass_through(uint8_t operand)
{
	const uint8_t command[] = {0x50, 0x11, 0x0e,	0x00,
				   0x48, 0x7c, operand, 0x00};
	struct pollfd p = {.fd = peer, .events = POLLIN};

	CHECK(write(peer, command, sizeof(command)) ==
	      (ssize_t)sizeof(command));
	bgpd_avrcp_poll(&a);
	if (poll(&p, 1, 1000) != 1) {
		CHECK(!"answer expected");
		return 0xff;
	}
	frame_size = read(peer, frame, sizeof(frame));
	CHECK(frame_size == (ssize_t)sizeof(command));
	/* The same transaction, as a response, the rest echoed. */
	CHECK(frame[0] == 0x52 && frame[1] == 0x11 && frame[2] == 0x0e);
	CHECK(memcmp(frame + 4, command + 4, sizeof(command) - 4) == 0);
	return frame[3];
}

static void test_buttons(void)
{
	static const struct {
		uint8_t operation;
		enum bgpd_button button;
	} all[] = {
	    {0x41, BGPD_BUTTON_VOLUME_UP}, {0x42, BGPD_BUTTON_VOLUME_DOWN},
	    {0x43, BGPD_BUTTON_MUTE},	   {0x44, BGPD_BUTTON_PLAY},
	    {0x45, BGPD_BUTTON_STOP},	   {0x46, BGPD_BUTTON_PAUSE},
	    {0x48, BGPD_BUTTON_REWIND},	   {0x49, BGPD_BUTTON_FORWARD},
	    {0x4b, BGPD_BUTTON_NEXT},	   {0x4c, BGPD_BUTTON_PREVIOUS},
	};

	start();
	CHECK(bgpd_avrcp_connect(&a, headset) == 0);
	bgpd_avrcp_poll(&a);
	expect(0x03, 0x31, 5);
	CHECK(bgpd_avrcp_take_button(&a) == BGPD_BUTTON_NONE);

	/* A press is accepted and kept; its release is accepted only. */
	for (size_t i = 0; i < sizeof(all) / sizeof(all[0]); i++) {
		CHECK(pass_through(all[i].operation) == 0x09);
		CHECK(pass_through(all[i].operation | 0x80U) == 0x09);
		CHECK(bgpd_avrcp_take_button(&a) == all[i].button);
		CHECK(bgpd_avrcp_take_button(&a) == BGPD_BUTTON_NONE);
	}

	/* The presses are taken in the order they came. */
	CHECK(pass_through(0x4b) == 0x09);
	CHECK(pass_through(0xcb) == 0x09);
	CHECK(pass_through(0x46) == 0x09);
	CHECK(pass_through(0xc6) == 0x09);
	CHECK(bgpd_avrcp_take_button(&a) == BGPD_BUTTON_NEXT);
	CHECK(bgpd_avrcp_take_button(&a) == BGPD_BUTTON_PAUSE);
	CHECK(bgpd_avrcp_take_button(&a) == BGPD_BUTTON_NONE);

	/* A button held down repeats its press: it counts once, until two
	 * seconds went by without its release. */
	CHECK(pass_through(0x44) == 0x09);
	CHECK(pass_through(0x44) == 0x09);
	CHECK(bgpd_avrcp_take_button(&a) == BGPD_BUTTON_PLAY);
	CHECK(bgpd_avrcp_take_button(&a) == BGPD_BUTTON_NONE);
	a.held_until = 0;
	CHECK(pass_through(0x44) == 0x09);
	CHECK(bgpd_avrcp_take_button(&a) == BGPD_BUTTON_PLAY);
	/* Another button is not the one held. */
	CHECK(pass_through(0x4c) == 0x09);
	CHECK(bgpd_avrcp_take_button(&a) == BGPD_BUTTON_PREVIOUS);
	CHECK(pass_through(0xcc) == 0x09);

	/* The other operations (record, eject) are not implemented. */
	CHECK(pass_through(0x47) == 0x08);
	CHECK(pass_through(0x4a) == 0x08);
	CHECK(bgpd_avrcp_take_button(&a) == BGPD_BUTTON_NONE);

	/* No more than a few presses are kept, the oldest ones. */
	for (int i = 0; i < BGPD_AVRCP_BUTTONS + 2; i++) {
		CHECK(pass_through(i % 2 ? 0x4b : 0x4c) == 0x09);
		CHECK(pass_through(i % 2 ? 0xcb : 0xcc) == 0x09);
	}
	for (int i = 0; i < BGPD_AVRCP_BUTTONS; i++)
		CHECK(bgpd_avrcp_take_button(&a) ==
		      (i % 2 ? BGPD_BUTTON_NEXT : BGPD_BUTTON_PREVIOUS));
	CHECK(bgpd_avrcp_take_button(&a) == BGPD_BUTTON_NONE);

	/* Closing the channel forgets the presses not taken. */
	CHECK(pass_through(0x44) == 0x09);
	bgpd_avrcp_close(&a);
	CHECK(bgpd_avrcp_take_button(&a) == BGPD_BUTTON_NONE);
	close(peer);
}

static void test_limits(void)
{
	int fds[2];

	start();
	{
		uint8_t le[BGPD_ADDR_SIZE] = {
		    1, 2, 3, 4, 5, 6, BGPD_ADDR_LE_PUBLIC};

		CHECK(bgpd_avrcp_connect(&a, le) == -1);
	}
	close(channel);
	close(peer);

	/* A connection that fails closes the state machine. */
	CHECK(socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_NONBLOCK, 0, fds) == 0);
	channel = fds[0];
	close(fds[1]);
	CHECK(bgpd_avrcp_connect(&a, headset) == 0);
	bgpd_avrcp_poll(&a);
	bgpd_avrcp_poll(&a);
	CHECK(!bgpd_avrcp_active(&a));
}

int main(void)
{
	test_volume();
	test_unsupported();
	test_buttons();
	test_limits();
	if (failures) {
		fprintf(stderr, "%d check(s) failed\n", failures);
		return 1;
	}
	puts("all tests passed");
	return 0;
}
