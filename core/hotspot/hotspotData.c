// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 David Behnke
/*
 * Hotspot packet data from the host: MMDVM data frames collected into burst lists for the radio's data TX
 *
 * CSBKs, MBC, data headers and Rate 1/2, Rate 3/4 and Rate 1 blocks are sent with their info bits unchanged (taken
 * from the frame by BPTC, Trellis or Rate 1 decoding, so the host's CRCs are kept).
 */

#include <string.h>
#include "hotspot/hotspotData.h"
#include "hotspot/dmrDataFrame.h"

static dmrBurst_t *bursts;			// the list on air first, then the list being filled
static int onAir = 0;				// bursts of the list on air, 0 if none
static struct
{
	int count;						// taken for the air; 0 while stale
	hotspotDataTrack_t track;		// the frames that came, stale or not
	uint32_t mark;
	bool stale;						// its frames go nowhere until another list begins or the host pauses
} list;

static void clearList(void)
{
	list.count = 0;
	memset(&list.track, 0, sizeof(list.track));
	list.stale = false;
}

void hotspotDataReset(dmrBurst_t *storage)
{
	bursts = storage;
	onAir = 0;
	clearList();
}

void hotspotDataAbort(void)
{
	bool more = list.stale || (list.track.seen < list.track.expected);
	uint32_t lastMs = list.track.lastMs;

	onAir = 0;
	clearList();
	list.stale = more;
	list.track.lastMs = lastMs;
}

// Blocks announced by a data header (ETSI TS 102 361-1 9.3)
static int headerBlocks(const uint8_t *h)
{
	switch (h[0] & 0x0F)
	{
		case DMR_DPF_UDT:
			return (h[8] & 0x03) + 1;
		case DMR_DPF_DEFINED_SHORT:
		case DMR_DPF_RAW_SHORT:
			return (((h[0] >> 4) & 0x03) << 4) | (h[1] & 0x0F);
		default:// response, unconfirmed, confirmed
			return h[8] & 0x7F;
	}
}

static bool isPreamble(uint8_t dataType, const uint8_t *p)
{
	return (dataType == DMR_TYPE_CSBK) && ((p[0] & 0x3F) == DMR_CSBKO_PREAMBLE);
}

bool hotspotDataTrackStarts(const hotspotDataTrack_t *t, uint8_t dataType, const uint8_t *p, uint32_t nowMs)
{
	bool header = dataType == DMR_TYPE_DATA_HEADER;

	if (!header && (dataType != DMR_TYPE_CSBK) && (dataType != DMR_TYPE_MBC_HEADER))
	{
		return false;// a block
	}
	if ((t->seen >= t->expected) || ((nowMs - t->lastMs) >= HOTSPOT_DATA_GAP_MS))
	{
		return true;
	}
	if (t->hasHeader)
	{
		return !(header && ((p[0] & 0x0F) == DMR_DPF_PROPRIETARY));// one of the blocks announced
	}
	if (!t->preambles || (memcmp(t->addr, header ? &p[2] : &p[4], sizeof(t->addr)) != 0))
	{
		return true;
	}
	// What the preambles announced; preambles count down, and one or two may have been lost
	return isPreamble(dataType, p) && ((p[3] >= t->follow) || ((t->follow - p[3]) > 3));
}

void hotspotDataTrackAdd(hotspotDataTrack_t *t, uint8_t dataType, const uint8_t *p, uint32_t nowMs)
{
	bool preamble = isPreamble(dataType, p);

	t->seen++;
	t->lastMs = nowMs;
	t->preambles = preamble && !t->hasHeader;
	if (dataType == DMR_TYPE_DATA_HEADER)
	{
		// A proprietary header after a data header is one of the blocks it announced
		if (!(t->hasHeader && ((p[0] & 0x0F) == DMR_DPF_PROPRIETARY)))
		{
			t->expected = t->seen + headerBlocks(p);
			t->hasHeader = true;
		}
	}
	else if (t->preambles)
	{
		t->expected = t->seen + p[3];// blocks to follow
		t->follow = p[3];
		memcpy(t->addr, &p[4], sizeof(t->addr));
	}
	else if (((dataType == DMR_TYPE_MBC_HEADER) || (dataType == DMR_TYPE_MBC_CONT)) && ((p[0] & 0x80) == 0))
	{
		t->expected = t->seen + 1;// not the last block
	}

	if (t->expected < t->seen)
	{
		t->expected = t->seen;// a lone CSBK, or more blocks than announced
	}
}

uint8_t hotspotDataQueue(uint8_t dataType, const uint8_t *frame, uint32_t mark, uint32_t nowMs)
{
	if ((dataType < DMR_TYPE_CSBK) || (dataType > DMR_TYPE_RATE_1) || (dataType == DMR_TYPE_IDLE))
	{
		return HOTSPOT_DATA_NAK_UNSUPPORTED;// PI header, Idle, USBD
	}

	dmrBurst_t burst;
	dmrDataFrameToBurst(dataType, frame, &burst);

	if (list.stale && ((nowMs - list.track.lastMs) >= HOTSPOT_DATA_GAP_MS))
	{
		clearList();
	}

	if (list.stale || ((list.count > 0) && (mark != list.mark)))
	{
		if (hotspotDataTrackStarts(&list.track, dataType, burst.payload, nowMs))
		{
			clearList();// a new list, made now: the old one's end doesn't have to come first
		}
		else
		{
			list.count = 0;
			list.stale = true;
		}
	}

	if (mark == 0)
	{
		list.count = 0;
		list.stale = true;
	}

	if (!list.stale)
	{
		if ((onAir + list.count) >= DMR_DATA_MAX_BURSTS)
		{
			return HOTSPOT_DATA_NAK_FULL;
		}
		if (list.count == 0)
		{
			list.mark = mark;
		}
		bursts[onAir + list.count++] = burst;
	}

	hotspotDataTrackAdd(&list.track, dataType, burst.payload, nowMs);
	return 0;
}

void hotspotDataTick(uint32_t nowMs, bool canStart)
{
	if ((onAir > 0) && hotspotDataTxDone())
	{
		memmove(bursts, &bursts[onAir], list.count * sizeof(dmrBurst_t));// the next list to the front
		onAir = 0;
	}

	if ((onAir > 0) || (list.count == 0))
	{
		return;
	}

	if (list.mark != hotspot_press_mark())
	{
		if (list.track.seen < list.track.expected)
		{
			list.count = 0;// the rest of it goes nowhere either
			list.stale = true;
		}
		else
		{
			clearList();
		}
		return;
	}

	uint32_t idle = nowMs - list.track.lastMs;

	if ((list.track.seen < list.track.expected) && (idle < HOTSPOT_DATA_GAP_MS))
	{
		return;// more to come
	}

	if (canStart && hotspotDataTxStart(bursts, list.count, list.mark))
	{
		onAir = list.count;
		clearList();
	}
	else if (idle > HOTSPOT_DATA_GIVE_UP_MS)
	{
		clearList();
	}
}

bool hotspotDataIsBusy(void)
{
	return (onAir > 0) || (list.count > 0);
}

int hotspotDataSpace(void)
{
	return DMR_DATA_MAX_BURSTS - onAir - list.count;
}

// The 48 sync bits (burst bits 108-155), ETSI TS 102 361-1 table 9.2
static const uint64_t DATA_SYNCS[] = { 0xDFF57D75DF5DULL, 0xD5D7F77FD757ULL, 0xF7FDD5DDFD55ULL, 0xD7557F5FF7F5ULL };// BS, MS, TS1, TS2
static const uint64_t VOICE_SYNCS[] = { 0x755FD7DF75F7ULL, 0x7F7D5DD57DFDULL, 0x5D577F7757FFULL, 0x7DFFD5F55D5FULL };

static bool syncMatches(uint64_t sync, const uint64_t *patterns)
{
	for (int i = 0; i < 4; i++)
	{
		uint64_t diff = sync ^ patterns[i];
		int errors = 0;

		while ((diff != 0) && (errors <= 4))
		{
			diff &= (diff - 1);
			errors++;
		}

		if (errors <= 4)
		{
			return true;
		}
	}

	return false;
}

uint8_t hotspotNetFrameControl(uint8_t control, const uint8_t *frame)
{
	uint64_t sync = 0;

	if (control & (HOTSPOT_NET_SYNC_DATA | HOTSPOT_NET_SYNC_AUDIO))
	{
		return control;
	}

	// Bits 108-155: the low nibble of byte 13, bytes 14-18, the high nibble of byte 19
	sync = (uint64_t)(frame[13] & 0x0F);
	for (int i = 14; i <= 18; i++)
	{
		sync = (sync << 8) | frame[i];
	}
	sync = (sync << 4) | (frame[19] >> 4);

	if (syncMatches(sync, DATA_SYNCS))
	{
		// The slot type's Golay(20,8) is systematic: color code bits 98-101, data type bits 102-105 (the low 2 bits of
		// byte 12, the top 2 of byte 13). The host's frames are clean, no correction needed (a full Golay decode isn't worth its flash here)
		return (uint8_t)(HOTSPOT_NET_SYNC_DATA | ((frame[12] & 0x03) << 2) | (frame[13] >> 6));
	}

	if (syncMatches(sync, VOICE_SYNCS))
	{
		return HOTSPOT_NET_SYNC_AUDIO;
	}

	return control;
}
