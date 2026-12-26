// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 David Behnke
/*
 * Hotspot packet data from the host: MMDVM data frames collected into burst lists for the radio's data TX
 */

#ifndef RFOUNDRY_HOTSPOTDATA_H
#define RFOUNDRY_HOTSPOTDATA_H

#include <stdbool.h>
#include <stdint.h>
#include "dmr/dmrData.h"

// MMDVM NAK reasons
#define HOTSPOT_DATA_NAK_UNSUPPORTED	4U		// a burst type the radio can't send
#define HOTSPOT_DATA_NAK_FULL			5U		// no space left

// The bursts are collected in a list. A list goes out when it holds as many bursts as its data header (or else its
// preamble CSBKs or MBC) announced, or HOTSPOT_DATA_GAP_MS after its last frame. While it is on air the next list fills
// the rest of the array, so frames keep being taken (DMR_DATA_MAX_BURSTS in all).
#define HOTSPOT_DATA_GAP_MS			180U	// 3 slots without a frame
#define HOTSPOT_DATA_GIVE_UP_MS		2000U	// the channel never became free

// Where a list of data frames begins and ends, from the frames alone
typedef struct
{
	uint16_t seen;					// frames of this list
	uint16_t expected;				// ... and how many it should have, from what came so far
	bool hasHeader;					// a data header has set expected, the preambles no longer count
	bool preambles;					// nothing but preamble CSBKs so far
	uint8_t follow;					// the last preamble's blocks to follow
	uint8_t addr[6];				// ... and its target and source
	uint32_t lastMs;
} hotspotDataTrack_t;

// The burst begins another list: the last one is complete, its last frame is HOTSPOT_DATA_GAP_MS ago, or it is a header or
// CSBK that can't be part of it. A block never does. When in doubt the burst is taken as part of the last list
bool hotspotDataTrackStarts(const hotspotDataTrack_t *t, uint8_t dataType, const uint8_t *payload, uint32_t nowMs);
// Counts the burst; a list's first one after *t was zeroed
void hotspotDataTrackAdd(hotspotDataTrack_t *t, uint8_t dataType, const uint8_t *payload, uint32_t nowMs);

// No hardware dependencies, so it can be unit tested on a host (see tests/host).
// storage: DMR_DATA_MAX_BURSTS bursts
void hotspotDataReset(dmrBurst_t *storage);

// The host's abort, or a retune: every list is dropped, the one on air too. If one wasn't complete, or was stale, what
// still comes of it goes nowhere; a header or CSBK begins another list at once
void hotspotDataAbort(void);

// A 33 byte frame with data sync from the host. 0 if it was taken, else the MMDVM NAK reason
// mark: hotspot_press_mark as the frame came. A list whose frames came under different ones, or under 0, is dropped, and
// so is the rest of it, until another list begins (hotspotDataTrackStarts) or HOTSPOT_DATA_GAP_MS pass without a frame
uint8_t hotspotDataQueue(uint8_t dataType, const uint8_t *frame, uint32_t mark, uint32_t nowMs);

// Starts a list that is ready, when canStart (the radio is idle on receive), and frees the one that has gone out
void hotspotDataTick(uint32_t nowMs, bool canStart);

// Anything queued or on air, so the host must not retune
bool hotspotDataIsBusy(void);

// Bursts the host can still send
int hotspotDataSpace(void);

// A host may write every frame to the modem with control byte 0; only some hosts (BlueDV, the SDR bench tools) set DMR_SYNC_DATA | data type / DMR_SYNC_AUDIO.
// The control byte the frame should have had: as given if it has a sync flag, else from the burst's own sync (data or
// voice, BS, MS or direct mode TS1 / TS2) and slot type. Voice B-F keep the control byte given
#define HOTSPOT_NET_SYNC_DATA		0x40U
#define HOTSPOT_NET_SYNC_AUDIO		0x20U
uint8_t hotspotNetFrameControl(uint8_t control, const uint8_t *frame);

// Provided by the user of the module
uint32_t hotspot_press_mark(void);	// the current one: a list of another never starts
bool hotspotDataTxStart(const dmrBurst_t *bursts, int count, uint32_t mark);	// false if the radio can't start now
bool hotspotDataTxDone(void);									// the transmission started is over, sent or failed

#endif
