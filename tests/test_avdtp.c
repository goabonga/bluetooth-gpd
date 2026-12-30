/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 Chris <goabonga@pm.me> */

#include "avdtp.h"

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

static struct bgpd_avdtp a;
static int sink_sig, sink_media; /* the sink's ends of the channels */
static int channels[2], next_channel;
static uint8_t pdu[1024];
static ssize_t pdu_size;

/* The "Bluetooth" channels of the test are connected socket pairs. */
static int open_channel(const uint8_t addr[BGPD_ADDR_SIZE])
{
	(void)addr;
	return channels[next_channel++];
}

static void connect_pairs(void)
{
	int sig[2], media[2];

	CHECK(socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_NONBLOCK, 0, sig) == 0);
	CHECK(socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_NONBLOCK, 0, media) ==
	      0);
	channels[0] = sig[0];
	channels[1] = media[0];
	sink_sig = sig[1];
	sink_media = media[1];
	next_channel = 0;
}

static void drop_pairs(void)
{
	bgpd_avdtp_close(&a);
	close(sink_sig);
	close(sink_media);
}

/* The next signaling command of the program, checked for its signal. */
static void expect(uint8_t signal, const uint8_t *payload, size_t size)
{
	struct pollfd p = {.fd = sink_sig, .events = POLLIN};

	if (poll(&p, 1, 1000) != 1) {
		CHECK(!"command expected");
		pdu_size = 0;
		return;
	}
	pdu_size = read(sink_sig, pdu, sizeof(pdu));
	CHECK(pdu_size >= 2 && (pdu[0] & 3U) == 0 && pdu[1] == signal);
	CHECK(pdu_size == (ssize_t)(2 + size));
	if (pdu_size == (ssize_t)(2 + size) && size > 0 && payload != NULL)
		CHECK(memcmp(pdu + 2, payload, size) == 0);
}

static void answer(uint8_t type, const uint8_t *payload, size_t size)
{
	uint8_t out[512];

	out[0] = (uint8_t)((pdu[0] & 0xf0U) | type);
	out[1] = pdu[1];
	if (size > 0)
		memcpy(out + 2, payload, size);
	CHECK(write(sink_sig, out, size + 2) == (ssize_t)(size + 2));
	bgpd_avdtp_poll(&a);
}

static const uint8_t endpoints[] = {
    0x04, 0x00, /* 1: source, ignored */
    0x08, 0x08, /* 2: free audio sink */
    0x0e, 0x08, /* 3: sink already in use, ignored */
};

static void negotiate(const uint8_t *caps, size_t size)
{
	const uint8_t seid2 = 0x08;

	CHECK(bgpd_avdtp_connect(&a, headset, "Headset") == 0);
	bgpd_avdtp_poll(&a);
	expect(0x01, NULL, 0);
	answer(2, endpoints, sizeof(endpoints));
	expect(0x02, &seid2, 1);
	answer(2, caps, size);
}

static void test_stream(void)
{
	static const uint8_t caps[] = {1, 0, 7, 6, 0, 0, 0x3f, 0xff, 2, 64};
	static const uint8_t config[] = {0x08, 0x04, 1,	   0,	 7,  6,
					 0,    0,    0x21, 0x15, 53, 53};
	const uint8_t seid2 = 0x08;
	uint8_t frames[40];
	uint8_t packet[128];
	ssize_t n;

	connect_pairs();
	a.open_channel = open_channel;
	negotiate(caps, sizeof(caps));
	CHECK(a.state == BGPD_AVDTP_CONFIGURE);
	expect(0x03, config, sizeof(config));
	CHECK(a.sbc.rate == 44100 && a.sbc.channel_mode == 1 &&
	      a.sbc.bitpool == 53 && a.sbc.loudness);
	CHECK(memcmp(a.sbc.info, config + 8, 4) == 0);
	CHECK(bgpd_avdtp_rate(&a) == 44100);
	answer(2, NULL, 0);
	expect(0x06, &seid2, 1);
	answer(2, NULL, 0);
	CHECK(a.state == BGPD_AVDTP_MEDIA);
	bgpd_avdtp_poll(&a);
	CHECK(a.state == BGPD_AVDTP_READY);
	CHECK(strstr(a.status, "Audio ready") != NULL);
	CHECK(bgpd_avdtp_active(&a));

	/* Nothing is sent before the stream starts. */
	memset(frames, 0xa5, sizeof(frames));
	CHECK(bgpd_avdtp_send(&a, frames, sizeof(frames), 2, 256) == -1);
	CHECK(bgpd_avdtp_start(&a) == 0);
	expect(0x07, &seid2, 1);
	answer(2, NULL, 0);
	CHECK(a.state == BGPD_AVDTP_STREAMING);

	CHECK(bgpd_avdtp_send(&a, frames, sizeof(frames), 2, 256) == 0);
	n = read(sink_media, packet, sizeof(packet));
	CHECK(n == 12 + 1 + 40);
	CHECK(packet[0] == 0x80 && packet[1] == 0x60);
	CHECK(packet[2] == 0 && packet[3] == 0);
	CHECK(packet[4] == 0 && packet[7] == 0);
	CHECK(packet[12] == 2 && packet[13] == 0xa5);
	CHECK(bgpd_avdtp_send(&a, frames, sizeof(frames), 2, 256) == 0);
	n = read(sink_media, packet, sizeof(packet));
	CHECK(n == 12 + 1 + 40);
	CHECK(packet[3] == 1 && packet[6] == 1 && packet[7] == 0);
	CHECK(memcmp(packet + 8,
		     (uint8_t[4]){a.ssrc >> 24U, a.ssrc >> 16U, a.ssrc >> 8U,
				  a.ssrc},
		     4) == 0);

	/* Packets must fit the channel. */
	CHECK(bgpd_avdtp_capacity(&a) == 672 - 13);
	CHECK(bgpd_avdtp_send(&a, frames, 700, 2, 256) == -1);
	CHECK(bgpd_avdtp_send(&a, frames, 10, 0, 256) == -1);

	CHECK(bgpd_avdtp_suspend(&a) == 0);
	expect(0x09, &seid2, 1);
	answer(2, NULL, 0);
	CHECK(a.state == BGPD_AVDTP_READY);
	CHECK(bgpd_avdtp_suspend(&a) == -1);

	/* The sink closes the stream. */
	{
		const uint8_t close_command[2] = {0x50, 0x08};

		CHECK(write(sink_sig, close_command, 2) == 2);
		bgpd_avdtp_poll(&a);
		n = read(sink_sig, packet, sizeof(packet));
		CHECK(n == 2 && packet[0] == 0x52 && packet[1] == 0x08);
		CHECK(a.state == BGPD_AVDTP_IDLE && a.sig == -1);
	}
	drop_pairs();
}

static void test_no_endpoint(void)
{
	static const uint8_t sources[] = {0x04, 0x00};

	connect_pairs();
	a.open_channel = open_channel;
	CHECK(bgpd_avdtp_connect(&a, headset, "Headset") == 0);
	bgpd_avdtp_poll(&a);
	expect(0x01, NULL, 0);
	answer(2, sources, sizeof(sources));
	CHECK(a.state == BGPD_AVDTP_IDLE);
	CHECK(strstr(a.status, "no usable") != NULL);
	drop_pairs();
}

static void test_unusable_codec(void)
{
	/* 48 kHz mono only: no channel mode we can send. */
	static const uint8_t caps[] = {1, 0, 7, 6, 0, 0, 0x18, 0xff, 2, 64};

	connect_pairs();
	a.open_channel = open_channel;
	negotiate(caps, sizeof(caps));
	CHECK(a.state == BGPD_AVDTP_IDLE);
	CHECK(strstr(a.status, "no usable") != NULL);
	drop_pairs();
}

/* The endpoints are asked in turn until one offers a codec we encode. */
static void test_later_endpoint(void)
{
	static const uint8_t sinks[] = {0x08, 0x08, 0x0c, 0x08, 0x10, 0x08};
	/* An MPEG-2,4 AAC endpoint, then an SBC one limited to bitpool 40. */
	static const uint8_t aac[] = {1,    0,	  7,	8,    0,    2,
				      0x80, 0x01, 0x8c, 0x84, 0xe2, 0x00};
	static const uint8_t caps[] = {1, 0, 7, 6, 0, 0, 0x11, 0x15, 2, 40};
	static const uint8_t config[] = {0x0c, 0x04, 1,	   0,	 7,  6,
					 0,    0,    0x11, 0x15, 40, 40};
	const uint8_t seid2 = 0x08, seid3 = 0x0c;

	connect_pairs();
	a.open_channel = open_channel;
	CHECK(bgpd_avdtp_connect(&a, headset, "Headset") == 0);
	bgpd_avdtp_poll(&a);
	expect(0x01, NULL, 0);
	answer(2, sinks, sizeof(sinks));
	expect(0x02, &seid2, 1);
	answer(2, aac, sizeof(aac));
	expect(0x02, &seid3, 1);
	answer(2, caps, sizeof(caps));
	/* The third endpoint is not asked: SBC is the codec of the stream. */
	expect(0x03, config, sizeof(config));
	CHECK(a.state == BGPD_AVDTP_CONFIGURE && a.codec == BGPD_AVDTP_SBC);
	CHECK(a.seid == 3 && a.sbc.rate == 48000 && a.sbc.bitpool == 40);
	drop_pairs();
}

/* A sink with an SBC endpoint (2) and an aptX one (3). */
static const uint8_t two_sinks[] = {0x08, 0x08, 0x0c, 0x08};
static const uint8_t sbc_caps[] = {1, 0, 7, 6, 0, 0, 0x3f, 0xff, 2, 64};
/* Vendor 0x0000004f, codec 0x0001; 44.1 and 48 kHz, mono and stereo. */
static const uint8_t aptx_caps[] = {1, 0, 7, 9, 0, 0xff, 0x4f,
				    0, 0, 0, 1, 0, 0x33};
static const uint8_t sbc_config[] = {0x08, 0x04, 1,    0,    7,	 6,
				     0,	   0,	 0x21, 0x15, 53, 53};

static void discover_two_sinks(void)
{
	CHECK(bgpd_avdtp_connect(&a, headset, "Headset") == 0);
	bgpd_avdtp_poll(&a);
	expect(0x01, NULL, 0);
	answer(2, two_sinks, sizeof(two_sinks));
}

/* aptX is preferred to SBC when the caller encodes it. */
static void test_aptx(void)
{
	static const uint8_t config[] = {0x0c, 0x04, 1, 0, 7, 9, 0,   0xff,
					 0x4f, 0,    0, 0, 1, 0, 0x22};
	const uint8_t seid2 = 0x08, seid3 = 0x0c;
	uint8_t words[40];
	uint8_t packet[128];

	connect_pairs();
	a.open_channel = open_channel;
	a.codecs |= BGPD_AVDTP_CODEC_BIT(BGPD_AVDTP_APTX);
	discover_two_sinks();
	expect(0x02, &seid2, 1);
	answer(2, sbc_caps, sizeof(sbc_caps));
	/* SBC would do, but the other endpoint may have aptX. */
	expect(0x02, &seid3, 1);
	answer(2, aptx_caps, sizeof(aptx_caps));
	expect(0x03, config, sizeof(config));
	CHECK(a.codec == BGPD_AVDTP_APTX && a.seid == 3);
	CHECK(a.aptx.rate == 44100 && bgpd_avdtp_rate(&a) == 44100);
	answer(2, NULL, 0);
	expect(0x06, &seid3, 1);
	answer(2, NULL, 0);
	bgpd_avdtp_poll(&a);
	CHECK(a.state == BGPD_AVDTP_READY);
	CHECK(strstr(a.status, "Audio ready: aptX 44100 Hz") != NULL);
	CHECK(bgpd_avdtp_start(&a) == 0);
	expect(0x07, &seid3, 1);
	answer(2, NULL, 0);
	CHECK(a.state == BGPD_AVDTP_STREAMING);

	/* The code words are the whole packet: no RTP header, no count. */
	memset(words, 0x5a, sizeof(words));
	CHECK(bgpd_avdtp_send(&a, words, sizeof(words), 10, 40) == 0);
	CHECK(read(sink_media, packet, sizeof(packet)) == 40);
	CHECK(memcmp(packet, words, sizeof(words)) == 0);
	/* More than 15 units fit a packet, whole code words only. */
	CHECK(bgpd_avdtp_send(&a, words, sizeof(words), 20, 40) == 0);
	CHECK(read(sink_media, packet, sizeof(packet)) == 40);
	CHECK(bgpd_avdtp_send(&a, words, 38, 10, 40) == -1);
	CHECK(bgpd_avdtp_send(&a, words, 0, 1, 0) == -1);
	CHECK(bgpd_avdtp_capacity(&a) == 672);
	a.mtu = 895;
	CHECK(bgpd_avdtp_capacity(&a) == 892);
	drop_pairs();
}

/* When the sink refuses aptX the stream falls back to SBC. */
static void test_aptx_refused(void)
{
	const uint8_t seid2 = 0x08, seid3 = 0x0c;
	const uint8_t error[] = {0x07, 0x29};

	connect_pairs();
	a.open_channel = open_channel;
	a.codecs |= BGPD_AVDTP_CODEC_BIT(BGPD_AVDTP_APTX);
	discover_two_sinks();
	expect(0x02, &seid2, 1);
	answer(2, sbc_caps, sizeof(sbc_caps));
	expect(0x02, &seid3, 1);
	answer(2, aptx_caps, sizeof(aptx_caps));
	expect(0x03, NULL, 15);
	answer(3, error, sizeof(error));
	expect(0x03, sbc_config, sizeof(sbc_config));
	CHECK(a.state == BGPD_AVDTP_CONFIGURE && a.codec == BGPD_AVDTP_SBC);
	CHECK(a.seid == 2 && bgpd_avdtp_rate(&a) == 44100);
	/* SBC is the last resort: refused too, the connection is given up. */
	answer(3, error, sizeof(error));
	CHECK(a.state == BGPD_AVDTP_IDLE);
	CHECK(strstr(a.status, "refused") != NULL);
	drop_pairs();
}

/* An aptX endpoint asked first settles the codec; SBC is asked if refused. */
static void test_aptx_first(void)
{
	static const uint8_t aptx_first[] = {0x0c, 0x08, 0x08, 0x08};
	const uint8_t seid2 = 0x08, seid3 = 0x0c;
	const uint8_t error[] = {0x07, 0x29};

	connect_pairs();
	a.open_channel = open_channel;
	a.codecs |= BGPD_AVDTP_CODEC_BIT(BGPD_AVDTP_APTX);
	CHECK(bgpd_avdtp_connect(&a, headset, "Headset") == 0);
	bgpd_avdtp_poll(&a);
	expect(0x01, NULL, 0);
	answer(2, aptx_first, sizeof(aptx_first));
	expect(0x02, &seid3, 1);
	answer(2, aptx_caps, sizeof(aptx_caps));
	expect(0x03, NULL, 15);
	CHECK(a.codec == BGPD_AVDTP_APTX);
	answer(3, error, sizeof(error));
	expect(0x02, &seid2, 1);
	answer(2, sbc_caps, sizeof(sbc_caps));
	expect(0x03, sbc_config, sizeof(sbc_config));
	CHECK(a.codec == BGPD_AVDTP_SBC);
	drop_pairs();
}

/* aptX offers that cannot be used leave the stream to SBC. */
static void test_aptx_unusable(void)
{
	/* 16 and 32 kHz only; mono only; aptX HD (vendor 0xd7, codec 0x24). */
	static const uint8_t low[] = {1, 0, 7, 9, 0, 0xff, 0x4f,
				      0, 0, 0, 1, 0, 0xc2};
	static const uint8_t mono[] = {1, 0, 7, 9, 0, 0xff, 0x4f,
				       0, 0, 0, 1, 0, 0x31};
	static const uint8_t hd[] = {1, 0,    7, 13,   0, 0xff, 0xd7, 0, 0,
				     0, 0x24, 0, 0x32, 0, 0,	0,    0};
	const uint8_t *caps[] = {low, mono, hd, aptx_caps};
	const size_t sizes[] = {sizeof(low), sizeof(mono), sizeof(hd),
				sizeof(aptx_caps)};
	const uint8_t seid2 = 0x08, seid3 = 0x0c;

	for (size_t i = 0; i < 4; i++) {
		bgpd_avdtp_init(&a);
		connect_pairs();
		a.open_channel = open_channel;
		/* The last one is aptX, which the caller does not encode. */
		if (i < 3)
			a.codecs |= BGPD_AVDTP_CODEC_BIT(BGPD_AVDTP_APTX);
		discover_two_sinks();
		expect(0x02, &seid2, 1);
		answer(2, sbc_caps, sizeof(sbc_caps));
		if (i < 3) {
			expect(0x02, &seid3, 1);
			answer(2, caps[i], sizes[i]);
		}
		expect(0x03, sbc_config, sizeof(sbc_config));
		CHECK(a.codec == BGPD_AVDTP_SBC && a.seid == 2);
		drop_pairs();
	}
	/* Asked first, an aptX endpoint is passed over without the encoder. */
	bgpd_avdtp_init(&a);
	connect_pairs();
	a.open_channel = open_channel;
	CHECK(bgpd_avdtp_connect(&a, headset, "Headset") == 0);
	bgpd_avdtp_poll(&a);
	expect(0x01, NULL, 0);
	answer(2, two_sinks, sizeof(two_sinks));
	expect(0x02, &seid2, 1);
	answer(2, aptx_caps, sizeof(aptx_caps));
	expect(0x02, &seid3, 1);
	answer(2, aptx_caps, sizeof(aptx_caps));
	CHECK(a.state == BGPD_AVDTP_IDLE);
	CHECK(strstr(a.status, "no usable") != NULL);
	drop_pairs();
}

static void test_rejection(void)
{
	const uint8_t error = 0x31;

	connect_pairs();
	a.open_channel = open_channel;
	CHECK(bgpd_avdtp_connect(&a, headset, "Headset") == 0);
	bgpd_avdtp_poll(&a);
	expect(0x01, NULL, 0);
	answer(3, &error, 1);
	CHECK(a.state == BGPD_AVDTP_IDLE);
	CHECK(strstr(a.status, "refused") != NULL);
	drop_pairs();
}

static void test_limits(void)
{
	bgpd_avdtp_init(&a);
	CHECK(bgpd_avdtp_start(&a) == -1);
	CHECK(bgpd_avdtp_rate(&a) == 0);
	CHECK(!bgpd_avdtp_active(&a));
	/* Only Classic devices stream audio. */
	{
		uint8_t le[BGPD_ADDR_SIZE] = {
		    1, 2, 3, 4, 5, 6, BGPD_ADDR_LE_PUBLIC};

		CHECK(bgpd_avdtp_connect(&a, le, "Keyboard") == -1);
	}
	/* A connection that fails is reported. */
	a.open_channel = open_channel;
	{
		int fds[2];

		CHECK(socketpair(AF_UNIX, SOCK_SEQPACKET, 0, fds) == 0);
		channels[0] = fds[0];
		next_channel = 0;
		close(fds[1]);
		CHECK(bgpd_avdtp_connect(&a, headset, "Headset") == 0);
		bgpd_avdtp_poll(&a);
		bgpd_avdtp_poll(&a);
		CHECK(a.state == BGPD_AVDTP_IDLE);
	}
}

int main(void)
{
	bgpd_avdtp_init(&a);
	test_stream();
	bgpd_avdtp_init(&a);
	test_no_endpoint();
	bgpd_avdtp_init(&a);
	test_unusable_codec();
	bgpd_avdtp_init(&a);
	test_later_endpoint();
	bgpd_avdtp_init(&a);
	test_aptx();
	bgpd_avdtp_init(&a);
	test_aptx_refused();
	bgpd_avdtp_init(&a);
	test_aptx_first();
	test_aptx_unusable();
	bgpd_avdtp_init(&a);
	test_rejection();
	test_limits();
	if (failures) {
		fprintf(stderr, "%d check(s) failed\n", failures);
		return 1;
	}
	puts("all tests passed");
	return 0;
}
