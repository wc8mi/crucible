// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 David Behnke
// Zone editing (zone_edit.h): read the zone, change it in RAM, write it back, all under the storage lock (recursive:
// the codeplug calls take it too). The codeplug format is unchanged: these are codeplug_set_zone / _delete_zone.
#include <string.h>
#include "codeplug/zone_edit.h"
#include "codeplug/codeplug_got.h"
#include "codeplug/codeplug_tag.h"
#include "settings/settings.h"
#include "storage/storage.h"

int zone_list_find(const zone_t *z, uint16_t channel)
{
	for (uint16_t i = 0; i < z->count; i++) {
		if (z->channels[i] == channel) {
			return i;
		}
	}
	return -1;
}

zone_edit_result_t zone_list_insert(zone_t *z, uint16_t pos, uint16_t channel, uint16_t cap)
{
	if (pos > z->count || channel == 0) {
		return ZONE_EDIT_NO_CHANNEL;
	}
	if (zone_list_find(z, channel) >= 0) {
		return ZONE_EDIT_IN_ZONE;
	}
	if (z->count >= cap || z->count >= CODEPLUG_ZONE_MAX) {
		return ZONE_EDIT_FULL;
	}
	memmove(&z->channels[pos + 1u], &z->channels[pos], (size_t)(z->count - pos) * sizeof(z->channels[0]));
	z->channels[pos] = channel;
	z->count++;
	return ZONE_EDIT_OK;
}

zone_edit_result_t zone_list_remove(zone_t *z, uint16_t pos)
{
	if (pos >= z->count) {
		return ZONE_EDIT_NO_CHANNEL;
	}
	z->count--;
	memmove(&z->channels[pos], &z->channels[pos + 1u], (size_t)(z->count - pos) * sizeof(z->channels[0]));
	return ZONE_EDIT_OK;
}

zone_edit_result_t zone_list_move(zone_t *z, uint16_t pos, int dir)
{
	if (pos >= z->count) {
		return ZONE_EDIT_NO_CHANNEL;
	}
	int to = (int)pos + (dir < 0 ? -1 : 1);
	if (to < 0 || to >= (int)z->count) {
		return ZONE_EDIT_EDGE;
	}
	uint16_t c = z->channels[pos];
	z->channels[pos] = z->channels[to];
	z->channels[to] = c;
	return ZONE_EDIT_OK;
}

void zone_copy_name(char out[CODEPLUG_NAME_LEN + 1], const char *name)
{
	size_t n = strlen(name);
	if (n > CODEPLUG_NAME_LEN - 2u) {
		n = CODEPLUG_NAME_LEN - 2u;
	}
	memcpy(out, name, n);
	memcpy(out + n, " 2", 3);
}

// The zone every call works on: one at a time (the storage lock), off the callers' stacks
static zone_t work;
// A channel read only to see that it is there, as work: off the storage job's stack, which runs the editor
static channel_t probe;

static zone_edit_result_t write_back(uint16_t zone)
{
	return codeplug_set_zone(zone, &work) ? ZONE_EDIT_OK : ZONE_EDIT_FAILED;
}

// What a read says of an edit that needs it: absent is the edit's own answer for that, unread is a failure
static zone_edit_result_t need(int got, zone_edit_result_t absent)
{
	return got >= 0 ? ZONE_EDIT_OK : got == CODEPLUG_ABSENT ? absent : ZONE_EDIT_FAILED;
}

// Read zone into work; the caller holds the storage lock
static zone_edit_result_t load(uint16_t zone)
{
	if (!codeplug_refresh()) {
		return ZONE_EDIT_FAILED;	// the zones are others than those the edit was made from
	}
	return need(zone == CODEPLUG_ZONE_ALL ? CODEPLUG_ABSENT : codeplug_zone_got(zone, &work), ZONE_EDIT_NO_ZONE);
}

// That number holds no channel, so that a new one can go there
static zone_edit_result_t need_free(uint16_t number)
{
	int got = number == 0 ? 0 : codeplug_channel_got(number, &probe);
	return got == CODEPLUG_ABSENT ? ZONE_EDIT_OK : got == CODEPLUG_UNREAD ? ZONE_EDIT_FAILED : ZONE_EDIT_NO_FREE;
}

// Room for one more zone. Without stored zones the new one is the first: All channels is virtual and stays as it is.
// Refused while a detour holds the settings (before anything is written): the saved indexes couldn't move with the
// zones
static zone_edit_result_t make_room(void)
{
	if (settings_held() || !codeplug_refresh() || codeplug_zones_got() == CODEPLUG_UNREAD) {
		return ZONE_EDIT_FAILED;
	}
	return codeplug_zone_count() >= CODEPLUG_ZONES_MAX ? ZONE_EDIT_ZONES_FULL : ZONE_EDIT_OK;
}

// work, written as a new zone after make_room; logged as a shift unless it is the first zone (nothing moves)
static zone_edit_result_t create_locked(uint16_t *index)
{
	if (work.name[0] == '\0') {
		return ZONE_EDIT_NO_NAME;
	}
	if (work.count > codeplug_zone_capacity() || work.count > CODEPLUG_ZONE_MAX) {
		return ZONE_EDIT_FULL;
	}
	for (uint16_t i = 0; i < work.count; i++) {
		zone_edit_result_t r = need(codeplug_channel_got(work.channels[i], &probe), ZONE_EDIT_NO_CHANNEL);
		if (r != ZONE_EDIT_OK) {
			return r;
		}
		for (uint16_t j = 0; j < i; j++) {
			if (work.channels[j] == work.channels[i]) {
				return ZONE_EDIT_IN_ZONE;	// a zone holds a channel once
			}
		}
	}
	bool first = !codeplug_zones_stored();
	if (!first) {
		zone_settle_begin(false, codeplug_zone_add_index());	// the saved indexes, should the power go now
	}
	zone_edit_result_t r = write_back(first ? 0 : codeplug_zone_count());
	if (r == ZONE_EDIT_OK) {
		uint16_t at = codeplug_zone_written();
		if (!first) {
			zone_shift_note(false, at);
		}
		if (index != NULL) {
			*index = at;
		}
	}
	if (!first) {
		zone_edit_settle();
	}
	return r;
}

zone_edit_result_t zone_edit_create(const zone_t *z, uint16_t *index)
{
	storage_lock();
	zone_shift_busy(true);
	zone_edit_result_t r = make_room();
	if (r == ZONE_EDIT_OK) {
		work = *z;
		work.name[CODEPLUG_NAME_LEN] = '\0';
		r = create_locked(index);
	}
	zone_shift_busy(false);
	storage_unlock();
	return r;
}

zone_edit_result_t zone_edit_new(const char *name, uint16_t *index)
{
	storage_lock();
	zone_shift_busy(true);
	zone_edit_result_t r = make_room();
	if (r == ZONE_EDIT_OK) {
		memset(&work, 0, sizeof work);
		strncpy(work.name, name, CODEPLUG_NAME_LEN);
		r = create_locked(index);
	}
	zone_shift_busy(false);
	storage_unlock();
	return r;
}

zone_edit_result_t zone_edit_insert(uint16_t zone, uint16_t pos, uint16_t channel)
{
	storage_lock();
	zone_edit_result_t r = load(zone);
	if (r == ZONE_EDIT_OK) {
		r = need(codeplug_channel_got(channel, &probe), ZONE_EDIT_NO_CHANNEL);
	}
	if (r == ZONE_EDIT_OK) {
		r = zone_list_insert(&work, pos, channel, codeplug_zone_capacity());
	}
	if (r == ZONE_EDIT_OK) {
		r = write_back(zone);
	}
	storage_unlock();
	return r;
}

zone_edit_result_t zone_edit_remove(uint16_t zone, uint16_t pos)
{
	storage_lock();
	zone_edit_result_t r = load(zone);
	if (r == ZONE_EDIT_OK) {
		r = zone_list_remove(&work, pos);
	}
	if (r == ZONE_EDIT_OK) {
		r = write_back(zone);
	}
	storage_unlock();
	return r;
}

zone_edit_result_t zone_edit_move(uint16_t zone, uint16_t pos, int dir)
{
	storage_lock();
	zone_edit_result_t r = load(zone);
	if (r == ZONE_EDIT_OK) {
		r = zone_list_move(&work, pos, dir);
	}
	if (r == ZONE_EDIT_OK) {
		r = write_back(zone);
	}
	storage_unlock();
	return r;
}

zone_edit_result_t zone_edit_add_new(uint16_t zone, uint16_t pos, uint16_t number, const channel_t *ch)
{
	storage_lock();
	if (zone == CODEPLUG_ZONE_ALL) {
		// All channels lists every channel by itself: the channel is written and nothing else (pos is its number's)
		zone_edit_result_t r = codeplug_refresh() ? need_free(number) : ZONE_EDIT_FAILED;
		if (r == ZONE_EDIT_OK && !codeplug_set_channel(number, ch)) {
			r = ZONE_EDIT_FAILED;
		}
		storage_unlock();
		return r;
	}
	zone_edit_result_t r = load(zone);
	if (r == ZONE_EDIT_OK) {
		r = need_free(number);		// not a free number: never overwrite a channel
	}
	if (r == ZONE_EDIT_OK) {
		// The zone's checks first, so a full zone leaves no channel behind (a free number is in no zone)
		r = pos > work.count ? ZONE_EDIT_NO_CHANNEL : work.count >= codeplug_zone_capacity() ? ZONE_EDIT_FULL :
										      ZONE_EDIT_OK;
	}
	bool wrote = false;
	if (r == ZONE_EDIT_OK) {
		wrote = codeplug_set_channel(number, ch);
		r = wrote ? ZONE_EDIT_OK : ZONE_EDIT_FAILED;
	}
	if (r == ZONE_EDIT_OK) {
		// Read the zone again: writing the channel can turn the built-in set into a stored codeplug, and the virtual
		// zone (every channel) holds the new one already, at the end
		r = load(zone);
		int had = zone_list_find(&work, number);
		if (r == ZONE_EDIT_OK && had >= 0) {
			zone_list_remove(&work, (uint16_t)had);
		}
	}
	if (r == ZONE_EDIT_OK) {
		r = zone_list_insert(&work, pos <= work.count ? pos : work.count, number, codeplug_zone_capacity());
	}
	if (r == ZONE_EDIT_OK) {
		r = write_back(zone);
	}
	if (r != ZONE_EDIT_OK && wrote) {
		codeplug_delete_channel(number);	// the zone write failed: no channel left behind in no zone
	}
	storage_unlock();
	return r;
}

zone_edit_result_t zone_edit_copy(uint16_t zone, uint16_t *index)
{
	storage_lock();
	zone_shift_busy(true);
	zone_edit_result_t r = make_room();	// first: it can use work
	if (r == ZONE_EDIT_OK && zone == CODEPLUG_ZONE_ALL) {
		// All channels as a stored zone, when it fits in one (else ZONE_EDIT_FULL: no cut-short copy)
		r = need(codeplug_zone_got(zone, &work), ZONE_EDIT_NO_ZONE);
		uint16_t n = codeplug_all_count();
		if (r == ZONE_EDIT_OK && (n > codeplug_zone_capacity() || n > CODEPLUG_ZONE_MAX)) {
			r = ZONE_EDIT_FULL;
		}
		for (uint16_t i = 0; r == ZONE_EDIT_OK && i < n; i++) {
			work.channels[work.count++] = codeplug_all_channel(i);
		}
		work.all = false;
	} else if (r == ZONE_EDIT_OK) {
		r = load(zone);
	}
	if (r == ZONE_EDIT_OK) {
		char name[CODEPLUG_NAME_LEN + 1];
		zone_copy_name(name, work.name);
		strcpy(work.name, name);
		r = create_locked(index);
	}
	zone_shift_busy(false);
	storage_unlock();
	return r;
}

zone_edit_result_t zone_edit_rename(uint16_t zone, const char *name)
{
	if (name[0] == '\0') {
		return ZONE_EDIT_NO_NAME;
	}
	storage_lock();
	zone_edit_result_t r = load(zone);
	if (r == ZONE_EDIT_OK) {
		strncpy(work.name, name, CODEPLUG_NAME_LEN);
		work.name[CODEPLUG_NAME_LEN] = '\0';
		r = write_back(zone);
	}
	storage_unlock();
	return r;
}

#if CONFIG_ZONE_PRIORITY
zone_edit_result_t zone_edit_priority(uint16_t zone, uint16_t channel, bool on)
{
	storage_lock();
	zone_edit_result_t r = load(zone);
	if (r == ZONE_EDIT_OK && zone_list_find(&work, channel) < 0) {
		r = ZONE_EDIT_NO_CHANNEL;
	}
	// Clear only the channel's own mark: a clear queued behind another channel's set leaves that one
	if (r == ZONE_EDIT_OK && (on || work.priority == channel)) {
		work.priority = on ? channel : 0;
		r = write_back(zone);
	}
	storage_unlock();
	return r;
}
#endif

zone_edit_result_t zone_edit_delete(uint16_t zone)
{
	storage_lock();
	zone_shift_busy(true);
	zone_edit_result_t r = !codeplug_refresh() || !codeplug_zones_known() ? ZONE_EDIT_FAILED :
		zone < codeplug_zone_count() && codeplug_zones_stored() ? ZONE_EDIT_OK : ZONE_EDIT_NO_ZONE;
	if (r == ZONE_EDIT_FAILED) {
		zone_shift_busy(false);
		storage_unlock();
		return r;
	}
	if (r == ZONE_EDIT_OK && settings_held()) {
		r = ZONE_EDIT_FAILED;	// a detour holds the settings: the saved indexes couldn't move with the zones
	}
	if (r == ZONE_EDIT_OK) {
		zone_settle_begin(true, zone);
		if (!codeplug_delete_zone(zone)) {
			r = ZONE_EDIT_FAILED;
		}
	}
	if (r == ZONE_EDIT_OK) {
		zone_shift_note(true, zone);
	}
	if (r != ZONE_EDIT_NO_ZONE) {
		zone_edit_settle();
	}
	zone_shift_busy(false);
	storage_unlock();
	return r;
}

// A new channel from a copy: one of a kind takes the source's tag (channel-modes.md 2.4), else it is a receive-only
// stand-in. When the tag could not be read the edit is refused, so the copy goes again
static zone_edit_result_t add_new(const zone_op_t *op)
{
	bool tagged = op->ch.kind != CODEPLUG_KIND_NONE && op->from != 0;
	storage_lock();
	uint32_t faults = codeplug_read_faults();
	zone_edit_result_t r = tagged && codeplug_tag_look(op->from) == CODEPLUG_UNREAD ? ZONE_EDIT_FAILED :
		zone_edit_add_new(op->zone, op->pos, op->channel, &op->ch);
	if (r == ZONE_EDIT_OK && tagged && !codeplug_tag_copy(op->from, op->channel, &op->ch)) {
		r = ZONE_EDIT_FAILED;
		if (codeplug_read_faults() != faults) {
			if (op->zone != CODEPLUG_ZONE_ALL && load(op->zone) == ZONE_EDIT_OK) {
				int at = zone_list_find(&work, op->channel);
				if (at >= 0) {
					(void)zone_edit_remove(op->zone, (uint16_t)at);
				}
			}
			(void)codeplug_delete_channel(op->channel);
		}
	}
	storage_unlock();
	return r;
}

static uint32_t applied;
static uint8_t last_result;

static zone_edit_result_t run(const zone_op_t *op, uint16_t *index)
{
	switch (op->kind) {
	case ZONE_OP_INSERT: return zone_edit_insert(op->zone, op->pos, op->channel);
	case ZONE_OP_REMOVE: return zone_edit_remove(op->zone, op->pos);
	case ZONE_OP_MOVE: return zone_edit_move(op->zone, op->pos, op->dir);
	case ZONE_OP_ADD_NEW: return add_new(op);
	case ZONE_OP_COPY: return zone_edit_copy(op->zone, index);
	case ZONE_OP_RENAME: return zone_edit_rename(op->zone, op->name);
	case ZONE_OP_DELETE: return zone_edit_delete(op->zone);
	case ZONE_OP_NEW: return zone_edit_new(op->name, index);
#if CONFIG_ZONE_PRIORITY
	case ZONE_OP_PRIORITY: return zone_edit_priority(op->zone, op->channel, op->dir != 0);
#endif
	default: return ZONE_EDIT_FAILED;
	}
}

zone_edit_result_t zone_edit_apply(const zone_op_t *op, uint16_t *index)
{
	if (index != NULL) {
		*index = op->zone;
	}
	zone_edit_result_t r = run(op, index);
	last_result = (uint8_t)r;
	if (r == ZONE_EDIT_OK) {
		applied++;
	}
	return r;
}

void zone_edit_stats(uint32_t *n, uint8_t *last)
{
	*n = applied;
	*last = last_result;
}
