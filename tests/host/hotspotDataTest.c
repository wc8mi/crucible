// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 David Behnke
/*
 * Host unit test for the hotspot's packet data lists (hotspot/hotspotData.c)
 */

#include <stdio.h>
#include <string.h>
#include "dmr/dmrData.h"
#include "hotspot/dmrDataFrame.h"
#include "hotspot/hotspotData.h"

static int failures = 0;

#define CHECK(cond) do { if (!(cond)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); failures++; } } while (0)

static struct
{
	int starts;
	int count;
	dmrBurst_t first;
	bool accept;
	bool done;
} tx;

static uint32_t press_mark = 1;// the radio's: 0 under TX inhibit, another number after it

uint32_t hotspot_press_mark(void)
{
	return press_mark;
}

bool hotspotDataTxStart(const dmrBurst_t *bursts, int count, uint32_t mark)
{
	CHECK(mark == press_mark);
	if (!tx.accept)
	{
		return false;
	}
	tx.starts++;
	tx.count = count;
	tx.first = bursts[0];
	tx.done = false;
	return true;
}

bool hotspotDataTxDone(void)
{
	return tx.done;
}

static uint8_t queue(const dmrBurst_t *b, uint32_t now)
{
	uint8_t frame[33];

	dmrDataBurstToFrame(b, 2, frame);
	return hotspotDataQueue(b->dataType, frame, press_mark, now);
}

static dmrBurst_t preamble(int blocksToFollow)
{
	const uint8_t csbk[10] = { 0xBD, 0x00, 0x80, blocksToFollow, 0x98, 0x8F, 0x77, 0x98, 0x88, 0xFF };
	dmrBurst_t b;

	dmrDataBuildCSBK(csbk, &b);
	return b;
}

// An unconfirmed packet of 6 Rate 1/2 blocks, without preambles: header + 6 blocks
static int packet(dmrBurst_t *out)
{
	uint8_t data[60];

	memset(data, 0x55, sizeof(data));
	return dmrDataBuildPacket(DMR_DPF_UNCONFIRMED, DMR_SAP_IP, false, 9998199, 9996543, data, sizeof(data), DMR_TYPE_RATE_1_2, 0, out, DMR_DATA_MAX_BURSTS);
}

static dmrBurst_t storage[DMR_DATA_MAX_BURSTS];

static void reset(void)
{
	hotspotDataReset(storage);
	memset(&tx, 0, sizeof(tx));
	tx.accept = true;
}

// KNOWN_BUGS 12: preambles announcing 2 and 1, then a header announcing 6 blocks. All of it goes out in one list
static void testHeaderAfterShortPreambles(bool paced)
{
	dmrBurst_t p[DMR_DATA_MAX_BURSTS];
	int n = packet(p);
	uint32_t t = 1000;

	reset();
	CHECK(n == 7);

	dmrBurst_t pre[2] = { preamble(2), preamble(1) };
	for (int i = 0; i < 2; i++)
	{
		CHECK(queue(&pre[i], t) == 0);
		hotspotDataTick(t, true);
		t += paced ? 60 : 0;
	}
	for (int i = 0; i < n; i++)
	{
		CHECK(queue(&p[i], t) == 0);
		CHECK(tx.starts == 0);
		hotspotDataTick(t, true);
		CHECK(tx.starts == ((i == n - 1) ? 1 : 0));
		t += paced ? 60 : 0;
	}
	CHECK(tx.count == 9 && tx.first.dataType == DMR_TYPE_CSBK);
	CHECK(hotspotDataIsBusy());
}

// A packet cut short: it goes out HOTSPOT_DATA_GAP_MS after its last frame
static void testGap(void)
{
	dmrBurst_t p[DMR_DATA_MAX_BURSTS];
	packet(p);

	reset();
	for (int i = 0; i < 4; i++)
	{
		CHECK(queue(&p[i], 1000) == 0);
	}
	hotspotDataTick(1000 + HOTSPOT_DATA_GAP_MS - 1, true);
	CHECK(tx.starts == 0);
	hotspotDataTick(1000 + HOTSPOT_DATA_GAP_MS, true);
	CHECK(tx.starts == 1 && tx.count == 4);
}

// KNOWN_BUGS 13: frames that arrive while a list is on air go to the second list, which follows it
static void testSecondList(void)
{
	dmrBurst_t p[DMR_DATA_MAX_BURSTS];
	int n = packet(p);
	dmrBurst_t lone = preamble(0);

	reset();
	for (int i = 0; i < n; i++)
	{
		queue(&p[i], 1000);
	}
	hotspotDataTick(1000, true);
	CHECK(tx.starts == 1);

	CHECK(queue(&lone, 1010) == 0);// on air: taken, not dropped
	CHECK(hotspotDataSpace() == DMR_DATA_MAX_BURSTS - n - 1);// the list on air and the next one share the array
	for (int i = 0; i < DMR_DATA_MAX_BURSTS - n - 1; i++)
	{
		CHECK(queue(&lone, 1010) == 0);
	}
	CHECK(queue(&lone, 1010) == HOTSPOT_DATA_NAK_FULL);
	hotspotDataTick(1020, true);
	CHECK(tx.starts == 1);// waits for the first list

	tx.done = true;
	hotspotDataTick(1400, true);
	CHECK(tx.starts == 2 && tx.count == DMR_DATA_MAX_BURSTS - n && tx.first.dataType == DMR_TYPE_CSBK);
	CHECK(storage[0].dataType == DMR_TYPE_CSBK && memcmp(storage[0].payload, lone.payload, 12) == 0);// moved to the front

	tx.done = true;
	hotspotDataTick(1500, true);
	CHECK(!hotspotDataIsBusy() && hotspotDataSpace() == DMR_DATA_MAX_BURSTS);
}

// KNOWN_BUGS 13: what the radio can't take is refused, not acknowledged and dropped
static void testRefused(void)
{
	uint8_t frame[33] = { 0 };
	dmrBurst_t lone = preamble(0);

	reset();
	CHECK(hotspotDataQueue(DMR_TYPE_PI_HEADER, frame, press_mark, 0) == HOTSPOT_DATA_NAK_UNSUPPORTED);
	CHECK(hotspotDataQueue(DMR_TYPE_IDLE, frame, press_mark, 0) == HOTSPOT_DATA_NAK_UNSUPPORTED);
	CHECK(hotspotDataQueue(0x0B, frame, press_mark, 0) == HOTSPOT_DATA_NAK_UNSUPPORTED);// USBD
	CHECK(!hotspotDataIsBusy());

	for (int i = 0; i < DMR_DATA_MAX_BURSTS; i++)
	{
		CHECK(queue(&lone, 0) == 0);
	}
	CHECK(hotspotDataSpace() == 0);
	CHECK(queue(&lone, 0) == HOTSPOT_DATA_NAK_FULL);
}

// Rate 3/4 and Rate 1 blocks are taken, with their 18 and 24 bytes
static void testCodedBlocks(void)
{
	dmrBurst_t r34 = { .dataType = DMR_TYPE_RATE_3_4, .length = 18 }, r1 = { .dataType = DMR_TYPE_RATE_1, .length = 24 };

	reset();
	memset(r34.payload, 0x3C, 18);
	memset(r1.payload, 0xA5, 24);
	CHECK(queue(&r34, 0) == 0);
	CHECK(queue(&r1, 0) == 0);
	CHECK(storage[0].length == 18 && memcmp(storage[0].payload, r34.payload, 18) == 0);
	CHECK(storage[1].length == 24 && memcmp(storage[1].payload, r1.payload, 24) == 0);
}

// The channel never frees up: the list is dropped after HOTSPOT_DATA_GIVE_UP_MS
static void testGiveUp(void)
{
	dmrBurst_t lone = preamble(0);

	reset();
	queue(&lone, 1000);
	hotspotDataTick(1000, false);
	CHECK(hotspotDataIsBusy());// KNOWN_BUGS 14: queued counts as busy
	hotspotDataTick(1000 + HOTSPOT_DATA_GIVE_UP_MS, false);
	CHECK(hotspotDataIsBusy());
	hotspotDataTick(1001 + HOTSPOT_DATA_GIVE_UP_MS, false);
	CHECK(!hotspotDataIsBusy() && tx.starts == 0);
}

// A proprietary header after the data header counts as one of its blocks
static void testProprietaryHeader(void)
{
	dmrBurst_t p[DMR_DATA_MAX_BURSTS];
	int n = packet(p);
	dmrBurst_t prop = p[0];

	reset();
	prop.payload[0] = (prop.payload[0] & 0xF0) | DMR_DPF_PROPRIETARY;
	queue(&p[0], 0);
	queue(&prop, 0);
	for (int i = 1; i < n - 1; i++)
	{
		queue(&p[i], 0);
	}
	hotspotDataTick(0, true);
	CHECK(tx.starts == 1 && tx.count == n);// header + proprietary header + 5 blocks = the 6 announced
}

static void setSync(uint8_t *frame, uint64_t sync)
{
	frame[13] = (frame[13] & 0xF0) | (uint8_t)((sync >> 44) & 0x0F);
	for (int i = 0; i < 5; i++)
	{
		frame[14 + i] = (uint8_t)(sync >> (36 - (8 * i)));
	}
	frame[19] = (frame[19] & 0x0F) | (uint8_t)((sync & 0x0F) << 4);
}

// A host's frames all come with control byte 0: the type from the burst's sync and slot type
static void testNetFrameControl(void)
{
	dmrBurst_t bursts[DMR_DATA_MAX_BURSTS];
	uint8_t frame[33];
	int n = packet(bursts);
	dmrBurst_t csbk = preamble(3);

	CHECK(n == 7);
	dmrDataBurstToFrame(&bursts[0], 2, frame);
	CHECK(hotspotNetFrameControl(0x00, frame) == (0x40 | DMR_TYPE_DATA_HEADER));
	CHECK(hotspotNetFrameControl(0x47, frame) == 0x47);// the host's own kept
	dmrDataBurstToFrame(&bursts[1], 7, frame);
	CHECK(hotspotNetFrameControl(0x00, frame) == (0x40 | DMR_TYPE_RATE_1_2));
	dmrDataBurstToFrame(&csbk, 15, frame);
	CHECK(hotspotNetFrameControl(0x00, frame) == (0x40 | DMR_TYPE_CSBK));

	// BS data sync (a repeater's), one bit wrong
	setSync(frame, 0xDFF57D75DF5DULL ^ 0x000100000000ULL);
	CHECK(hotspotNetFrameControl(0x00, frame) == (0x40 | DMR_TYPE_CSBK));

	// A terminator and an idle burst, color code 2 (the old END_FRAME_PATTERN only matched color code 1)
	csbk.dataType = DMR_TYPE_TERMINATOR_LC;
	dmrDataBurstToFrame(&csbk, 2, frame);
	CHECK(hotspotNetFrameControl(0x00, frame) == (0x40 | DMR_TYPE_TERMINATOR_LC));
	csbk.dataType = DMR_TYPE_IDLE;
	dmrDataBurstToFrame(&csbk, 2, frame);
	CHECK(hotspotNetFrameControl(0x00, frame) == (0x40 | DMR_TYPE_IDLE));

	// Voice: A has the voice sync (MS, or direct mode TS2), B-F the EMB (no sync): the control byte as given
	memset(frame, 0x5A, sizeof(frame));
	setSync(frame, 0x7F7D5DD57DFDULL);
	CHECK(hotspotNetFrameControl(0x00, frame) == 0x20);
	setSync(frame, 0x7DFFD5F55D5FULL);
	CHECK(hotspotNetFrameControl(0x00, frame) == 0x20);
	memset(frame, 0x5A, sizeof(frame));
	CHECK(hotspotNetFrameControl(0x03, frame) == 0x03);
	CHECK(hotspotNetFrameControl(0x00, frame) == 0x00);
}

// TX inhibit: a list the host sent before or under it never starts, whole or in part; the next one does
static void testInhibit(void)
{
	dmrBurst_t p[DMR_DATA_MAX_BURSTS];
	int n = packet(p);

	// Whole, waiting to start (the channel busy), then a block no tick saw
	reset();
	for (int i = 0; i < n; i++)
	{
		CHECK(queue(&p[i], 1000) == 0);
	}
	hotspotDataTick(1000, false);
	press_mark = 2;
	hotspotDataTick(1010, true);
	CHECK(tx.starts == 0 && !hotspotDataIsBusy());
	// ... and a fresh one right after it goes out
	for (int i = 0; i < n; i++)
	{
		CHECK(queue(&p[i], 1020) == 0);
	}
	hotspotDataTick(1020, true);
	CHECK(tx.starts == 1 && tx.count == n);

	// Cut in the middle: the rest isn't a list of its own
	reset();
	for (int i = 0; i < n; i++)
	{
		CHECK(queue(&p[i], 2000 + 10 * i) == 0);
		if (i == 2)
		{
			press_mark = 3;
		}
		hotspotDataTick(2000 + 10 * i, true);
	}
	hotspotDataTick(2000 + 10 * n + HOTSPOT_DATA_GAP_MS + 1, true);
	CHECK(tx.starts == 0 && !hotspotDataIsBusy());

	// Sent under the block, frames still coming after it
	reset();
	press_mark = 0;
	CHECK(queue(&p[0], 5000) == 0);
	press_mark = 4;
	for (int i = 1; i < n; i++)
	{
		CHECK(queue(&p[i], 5000 + 10 * i) == 0);
	}
	hotspotDataTick(5000 + 10 * n + HOTSPOT_DATA_GAP_MS + 1, true);
	CHECK(tx.starts == 0);
	for (int i = 0; i < n; i++)
	{
		CHECK(queue(&p[i], 7000) == 0);
	}
	hotspotDataTick(7000, true);
	CHECK(tx.starts == 1 && tx.count == n);

	// On the air already: it ends as it would, and isn't sent again
	press_mark = 5;
	hotspotDataTick(7010, true);
	CHECK(hotspotDataIsBusy());
	tx.done = true;
	hotspotDataTick(7020, true);
	CHECK(tx.starts == 1 && !hotspotDataIsBusy());
}

// A list from before TX inhibit cut short: the next one goes out whole, right behind it, whatever is left of the old one
// A list from before TX inhibit, or made under it, and the same one again after a gap, or after the host's abort. What
// still comes of an aborted list goes nowhere
static void testInhibitAgain(void)
{
	static const uint32_t gaps[] = { 0, 179, 180, 181 };
	static const uint32_t froms[] = { 10000, 0u - 100u, 0u - 180u };
	dmrBurst_t p[DMR_DATA_MAX_BURSTS];
	int n = packet(p);

	for (int k = 0; k < 4 * 3 * 16; k++)
	{
		uint32_t gap = gaps[k % 4], t = froms[(k / 4) % 3];
		bool abort = (k / 12) & 1, under = (k / 12) & 2, rest = (k / 12) & 4, polled = (k / 12) & 8;

		reset();
		press_mark = under ? 0 : 1;
		CHECK(queue(&p[0], t - 60) == 0);
		CHECK(queue(&p[1], t) == 0);
		press_mark = 0;
		if (polled)
		{
			hotspotDataTick(t, true);
		}
		press_mark = 2;
		if (abort)
		{
			hotspotDataAbort();
			CHECK(!hotspotDataIsBusy() && hotspotDataSpace() == DMR_DATA_MAX_BURSTS);
		}
		if (rest)
		{
			CHECK(queue(&p[2], t) == 0);
			hotspotDataTick(t, true);
		}
		t += gap;
		hotspotDataTick(t, true);
		CHECK(tx.starts == 0);
		// A block alone: the old list's until the gap, then one of its own
		if (!abort)
		{
			CHECK(queue(&p[3], t) == 0);
			CHECK(hotspotDataIsBusy() == (gap >= 180));
			continue;
		}
		for (int i = 0; i < n; i++)
		{
			CHECK(queue(&p[i], t) == 0);
			hotspotDataTick(t, true);
		}
		CHECK(tx.starts == 1 && tx.count == n);
		CHECK(tx.first.dataType == DMR_TYPE_DATA_HEADER);
	}
	press_mark = 1;

	// Aborted once it was whole, or never begun: nothing of it is to come, so a block is not taken for its rest
	reset();
	hotspotDataAbort();
	CHECK(queue(&p[1], 1000) == 0 && hotspotDataIsBusy());
	reset();
	tx.accept = false;
	for (int i = 0; i < n; i++)
	{
		CHECK(queue(&p[i], 1000) == 0);
	}
	hotspotDataAbort();
	CHECK(!hotspotDataIsBusy());
	CHECK(queue(&p[1], 1000) == 0 && hotspotDataIsBusy());
}

static void testInhibitMixed(void)
{
	dmrBurst_t p[DMR_DATA_MAX_BURSTS], q[DMR_DATA_MAX_BURSTS];
	int n = packet(p);

	for (int cut = 1; cut <= n; cut++)
	{
		for (int c = 0; c < 8; c++)
		{
			uint32_t t = 10000;
			int m = 0;

			reset();
			press_mark = (c & 1) ? 0 : 1;// made under it, or before it
			for (int round = 0; round < 3; round++, t += 60)
			{
				int starts = tx.starts;

				if (c & 4)
				{
					dmrBurst_t b = preamble(n);
					CHECK(queue(&b, t) == 0);
				}
				for (int i = 0; i < cut; i++)
				{
					CHECK(queue(&p[i], t) == 0);
				}
				press_mark = 0;
				if (c & 2)
				{
					hotspotDataTick(t, true);
				}
				press_mark = 100 + 10 * round;
				if (c & 2)
				{
					press_mark++;
					hotspotDataTick(t, true);
				}
				CHECK(tx.starts == starts);
				// The next: preambles, then a packet
				m = 0;
				if ((c & 4) || cut < n)
				{
					q[m++] = preamble(n + 1);
					q[m++] = preamble(n);
				}
				for (int i = 0; i < n; i++)
				{
					q[m++] = p[i];
				}
				for (int i = 0; i < m; i++)
				{
					CHECK(queue(&q[i], t + 10) == 0);
					hotspotDataTick(t + 10, true);
				}
				CHECK(tx.starts == starts + 1 && tx.count == m);
				CHECK(tx.first.dataType == q[0].dataType && memcmp(tx.first.payload, q[0].payload, 12) == 0);
				tx.done = true;
				hotspotDataTick(t + 20, true);
				CHECK(!hotspotDataIsBusy());
			}
		}
	}

	// The other order: the fresh one is waiting to start or on the air as the frames of an old one still come
	reset();
	press_mark = 0;
	CHECK(queue(&p[0], 30000) == 0);
	press_mark = 7;
	for (int i = 1; i < n; i++)
	{
		CHECK(queue(&p[i], 30000) == 0);// the rest of the old one
	}
	for (int i = 0; i < n; i++)
	{
		CHECK(queue(&p[i], 30000) == 0);
	}
	hotspotDataTick(30000, true);
	CHECK(tx.starts == 1 && tx.count == n);
	press_mark = 0;
	for (int i = 0; i < n; i++)
	{
		CHECK(queue(&p[i], 30010) == 0);
	}
	press_mark = 8;
	for (int i = 0; i < n; i++)
	{
		CHECK(queue(&p[i], 30020) == 0);
	}
	tx.done = true;
	hotspotDataTick(30030, true);
	CHECK(tx.starts == 2 && tx.count == n);
	press_mark = 1;
}

int main(void)
{
	testInhibitMixed();
	testInhibitAgain();
	testNetFrameControl();
	testHeaderAfterShortPreambles(false);
	testHeaderAfterShortPreambles(true);
	testGap();
	testSecondList();
	testRefused();
	testCodedBlocks();
	testGiveUp();
	testProprietaryHeader();
	testInhibit();

	printf("# %s (%d failures)\n", failures ? "FAILED" : "PASSED", failures);
	return failures ? 1 : 0;
}
