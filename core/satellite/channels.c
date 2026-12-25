// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 David Behnke
#include <string.h>
#include "codeplug/codeplug_got.h"
#include "codeplug/zone_edit.h"
#include "radio/radio.h"
#include "satellite/channels.h"
#include "satellite/frequency.h"
#include "satellite/store.h"
#include "storage/storage.h"

#define SATELLITE_ZONE_NAME "Satellites"

static void apply_fm_profile(uint32_t catalog_id, channel_t *channel)
{
	satellite_frequency_profile_t profile;
	if (!satellite_frequency_profile(catalog_id, &profile))
		return;
	channel->rx_hz = profile.rx_hz;
	// A listen-only profile (TX 0) makes a receive-only channel; the codeplug wants a TX frequency all the same
	channel->tx_hz = profile.tx_hz != 0u ? profile.tx_hz : profile.rx_hz;
	channel->rx_only = profile.tx_hz == 0u;
	if (profile.tx_tone_tenths != 0u)
		channel->tx_tone = (subtone_t){ TONE_CTCSS, profile.tx_tone_tenths };
}

static uint8_t channel_name(const satellite_record_summary_t *record, char out[CODEPLUG_NAME_LEN + 1])
{
	uint8_t length = record->name_length;
	if (length > CODEPLUG_NAME_LEN)
		length = CODEPLUG_NAME_LEN;
	while (length > 0u && ((uint8_t)record->name[length] & 0xC0u) == 0x80u)
		length--;
	memcpy(out, record->name, length);
	out[length] = '\0';
	return length;
}

static int satellite_zone(void)
{
	zone_t zone;
	for (uint16_t i = 0; i < codeplug_zone_count(); i++) {
		int got = codeplug_zone_got(i, &zone);
		if (got == CODEPLUG_UNREAD)
			return got;	// it may be this one: a second one must not be made
		if (got >= 0 && strcmp(zone.name, SATELLITE_ZONE_NAME) == 0)
			return i;
	}
	return CODEPLUG_ABSENT;
}

// 0, CODEPLUG_ABSENT or CODEPLUG_UNREAD
static int has_channel(const zone_t *zone, const char *name)
{
	channel_t channel;
	for (uint16_t i = 0; i < zone->count; i++) {
		int got = codeplug_channel_got(zone->channels[i], &channel);
		if (got == CODEPLUG_UNREAD || (got >= 0 && strcmp(channel.name, name) == 0))
			return got;
	}
	return CODEPLUG_ABSENT;
}

typedef struct {
	const char *name;
	uint16_t number;
} channel_lookup_t;

static bool find_channel(uint16_t number, const char *name, void *ctx)
{
	channel_lookup_t *lookup = ctx;
	if (name != NULL && strcmp(name, lookup->name) == 0) {
		lookup->number = number;
		return false;
	}
	return true;
}

bool satellite_channels_sync(void)
{
	uint8_t count = satellite_store_count();
	if (count == 0u)
		return true;
	if (!codeplug_refresh() || !codeplug_zones_known())
		return false;
	int index = satellite_zone();
	if (index == CODEPLUG_UNREAD)
		return false;
	if (index < 0) {
		uint16_t created;
		if (zone_edit_new(SATELLITE_ZONE_NAME, &created) != ZONE_EDIT_OK)
			return false;
		index = created;
	}
	zone_t zone;
	if (codeplug_zone_got((uint16_t)index, &zone) < 0)
		return false;
	for (uint8_t i = 0; i < count; i++) {
		satellite_record_summary_t record;
		char name[CODEPLUG_NAME_LEN + 1];
		if (!satellite_store_summary_get(i, &record) || channel_name(&record, name) == 0u)
			return false;
		int has = has_channel(&zone, name);
		if (has == CODEPLUG_UNREAD)
			return false;
		if (has >= 0)
			continue;
		channel_lookup_t lookup = { .name = name };
		if (!codeplug_channel_names_each(find_channel, &lookup, true))
			return false;
		if (lookup.number != 0u) {
			if (zone_edit_insert((uint16_t)index, zone.count, lookup.number) != ZONE_EDIT_OK ||
			    codeplug_zone_got((uint16_t)index, &zone) < 0)
				return false;
			continue;
		}
		channel_t channel;
		radio_get_channel_profile(&channel);
		if (channel.rx_hz == 0u || channel.tx_hz == 0u || channel.rx_hz >= 1000000000u ||
		    channel.tx_hz >= 1000000000u || zone.count >= codeplug_zone_capacity())
			return false;
		strcpy(channel.name, name);
		channel.mode = RADIO_MODE_FM;
		channel.bw = RADIO_BW_12K5;
		// the radio's default level, as a new VFO; not the current channel's (Dave, 2026-12-02, Regula u68)
		channel.power = CODEPLUG_POWER_DEFAULT;
		channel.rx_tone = (subtone_t){ 0 };
		channel.tx_tone = (subtone_t){ 0 };
		channel.rx_only = false;
		apply_fm_profile(record.catalog_id, &channel);
		channel.contact = 0u;
		channel.listen_list = 0u;
		channel.dmr_id = 0u;
		channel.alias_tx = 0u;
		uint16_t number = codeplug_free_channel();
		if (number == 0u || zone_edit_add_new((uint16_t)index, zone.count, number, &channel) != ZONE_EDIT_OK)
			return false;
		if (codeplug_zone_got((uint16_t)index, &zone) < 0)
			return false;
	}
	return true;
}

static volatile uint8_t sync_status;

static void satellite_channels_sync_job(void *ctx)
{
	(void)ctx;
	sync_status = satellite_channels_sync() ? SATELLITE_CHANNELS_SYNC_COMPLETE :
		SATELLITE_CHANNELS_SYNC_FAILED;
}

bool satellite_channels_sync_schedule(void)
{
	if (sync_status == SATELLITE_CHANNELS_SYNC_RUNNING)
		return false;
	sync_status = SATELLITE_CHANNELS_SYNC_RUNNING;
	if (!storage_job_post(satellite_channels_sync_job, NULL)) {
		sync_status = SATELLITE_CHANNELS_SYNC_IDLE;
		return false;
	}
	return true;
}

satellite_channels_sync_status_t satellite_channels_sync_status(void)
{
	return (satellite_channels_sync_status_t)sync_status;
}
