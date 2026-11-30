// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 David Behnke
// Pass-scan and tracking request coordination without RTOS or radio-state-machine dependencies.
#include <string.h>
#include "config.h"
#include "position/position.h"
#include "satellite/frequency.h"
#include "satellite/pass.h"
#include "satellite/service.h"

#define SERVICE_TICK_MS 10u
#define SERVICE_TRACKING_PERIOD_MS 1000u

static void (*service_lock)(bool locked);

void satellite_service_set_lock(void (*set_locked)(bool locked))
{
	service_lock = set_locked;
}

static void lock(void)
{
	if (service_lock != NULL)
		service_lock(true);
}

static void unlock(void)
{
	if (service_lock != NULL)
		service_lock(false);
}

static void satellite_stop(satellite_service_t *service, satellite_service_update_t *update)
{
	service->tracking_requested = false;
	satellite_tracking_stop(&service->tracking);
	update->tracking = false;
	update->record_index = 0u;
	update->status = SATELLITE_TRACKING_OFF;
	update->nominal_rx_hz = 0u;
	update->nominal_tx_hz = 0u;
	update->tx_tone_tenths = 0u;
	update->override_active = false;
	memset(&update->targets, 0, sizeof(update->targets));
}

static void satellite_update(const satellite_service_t *service, uint8_t status, uint16_t tone_tenths,
			     satellite_service_update_t *update)
{
	update->tracking = service->tracking_requested;
	update->record_index = service->record_index;
	update->status = status;
	update->nominal_rx_hz = service->tracking.nominal_rx_hz;
	update->nominal_tx_hz = service->tracking.nominal_tx_hz;
	update->tx_tone_tenths = tone_tenths;
	update->override_active = service->tracking.override_active;
	update->targets = service->tracking.targets;
}

static bool satellite_channel_matches(const satellite_service_t *service,
				      const satellite_service_channel_t *channel)
{
	return channel != NULL && channel->vfo == service->channel_vfo &&
	       channel->vfo_index == service->channel_vfo_index && channel->zone_index == service->channel_zone &&
	       channel->zone_pos == service->channel_pos && channel->channel_number == service->channel_number;
}

static void satellite_capture_channel(satellite_service_t *service,
				      const satellite_service_channel_t *channel)
{
	service->channel_vfo = channel->vfo;
	service->channel_vfo_index = channel->vfo_index;
	service->channel_zone = channel->zone_index;
	service->channel_pos = channel->zone_pos;
	service->channel_number = channel->channel_number;
}

static bool satellite_refresh_inventory(satellite_service_t *service, uint32_t generation)
{
	uint8_t count = satellite_store_count();
	lock();
	service->scan_total = 0u;
	memset(service->scan_summary_names, 0, sizeof(service->scan_summary_names));
	service->scan_oldest_tle_epoch = 0u;
	unlock();
	for (uint8_t i = 0u; i < count; i++) {
		satellite_record_summary_t summary;
		if (!satellite_store_summary_get(i, &summary))
			goto unavailable;
		uint8_t length = summary.name_length;
		if (length > SATELLITE_RECORD_BRIEF_NAME_MAX) {
			length = SATELLITE_RECORD_BRIEF_NAME_MAX;
			while (length > 0u && ((uint8_t)summary.name[length] & 0xC0u) == 0x80u)
				length--;
		}
		lock();
		memcpy(service->scan_summary_names[i], summary.name, length);
		if (i == 0u || summary.epoch < service->scan_oldest_tle_epoch)
			service->scan_oldest_tle_epoch = summary.epoch;
		unlock();
	}
	if (satellite_store_generation() != generation)
		goto unavailable;
	lock();
	service->scan_total = count;
	unlock();
	return true;

unavailable:
	lock();
	memset(service->scan_summary_names, 0, sizeof(service->scan_summary_names));
	service->scan_oldest_tle_epoch = 0u;
	service->scan_total = count;
	service->list_valid = false;
	service->list_count = 0u;
	service->scan_status = SATELLITE_SERVICE_SCAN_UNAVAILABLE;
	unlock();
	return false;
}

static bool satellite_refresh_store_if_changed(satellite_service_t *service, bool *inventory_ok)
{
	uint32_t generation = satellite_store_generation();
	*inventory_ok = true;
	if (generation == service->store_generation)
		return false;
	lock();
	service->store_generation = generation;
	service->scan_status = SATELLITE_SERVICE_SCAN_IDLE;
	service->scan_completed = 0u;
	service->scan_total = 0u;
	service->scan_result_count = 0u;
	service->scan_search_started = false;
	service->list_valid = false;	// its record indexes belong to the old store
	service->list_count = 0u;
	unlock();
	*inventory_ok = satellite_refresh_inventory(service, generation);
	return true;
}
void satellite_service_init(satellite_service_t *service)
{
	if (service == NULL)
		return;
	lock();
	memset(service, 0, sizeof(*service));
	service->scan_status = SATELLITE_SERVICE_SCAN_IDLE;
	satellite_tracking_stop(&service->tracking);
	unlock();
	uint32_t generation = satellite_store_generation();
	lock();
	service->store_generation = generation;
	unlock();
	(void)satellite_refresh_inventory(service, generation);
}

// A scan that stops before it finishes leaves the last list as the result, so the pass list keeps showing it
static void satellite_scan_cancel(satellite_service_t *service)
{
	service->scan_search_started = false;
	if (service->scan_status == SATELLITE_SERVICE_SCAN_RUNNING)
		service->scan_status = service->list_valid ? SATELLITE_SERVICE_SCAN_COMPLETE : SATELLITE_SERVICE_SCAN_IDLE;
}

void satellite_service_tracking_request(satellite_service_t *service, bool enabled, uint8_t record_index,
					uint32_t now_ms, const satellite_service_channel_t *channel,
					satellite_service_update_t *update)
{
	if (service == NULL || update == NULL)
		return;
	bool inventory_ok;
	(void)satellite_refresh_store_if_changed(service, &inventory_ok);
	lock();
	satellite_scan_cancel(service);
	if (!enabled || !inventory_ok) {
		satellite_stop(service, update);
		unlock();
		return;
	}
	satellite_stop(service, update);
	unlock();
	satellite_record_summary_t record;
	satellite_frequency_profile_t profile;
	if (!satellite_store_summary_get(record_index, &record) ||
	    !satellite_store_profile_get(record.catalog_id, &profile) ||
	    !satellite_store_get(record_index, &service->tracking.record_scratch) ||
	    satellite_store_generation() != service->store_generation)
		return;
	lock();
	service->record_index = record_index;
	if (channel != NULL)
		satellite_capture_channel(service, channel);
	if (channel == NULL || channel->hotspot || channel->scan != 0u ||
	    !satellite_tracking_start_record(&service->tracking, record_index, profile.rx_hz, profile.tx_hz,
					     &service->tracking.record_scratch)) {
		satellite_stop(service, update);
		unlock();
		return;
	}
	service->tracking_requested = true;
	satellite_update(service, SATELLITE_TRACKING_UNAVAILABLE, profile.tx_tone_tenths, update);
	service->next_tracking_ms = now_ms;
	unlock();
}

static void satellite_scan_finish(satellite_service_t *service)
{
	memcpy(service->list_passes, service->scan_passes, sizeof(service->list_passes));
	service->list_count = service->scan_result_count;
	service->list_utc_s = service->scan_start_utc_s;
	service->list_ms = service->scan_start_ms;
	service->list_valid = true;
	service->scan_status = SATELLITE_SERVICE_SCAN_COMPLETE;
}

bool satellite_service_scan_request(satellite_service_t *service, bool enabled, uint32_t now_ms,
				    satellite_service_update_t *update)
{
	if (service == NULL)
		return false;
	bool inventory_ok;
	bool store_changed = satellite_refresh_store_if_changed(service, &inventory_ok);
	bool stopped_tracking = false;
	lock();
	if (store_changed && service->tracking_requested) {
		if (update != NULL)
			satellite_stop(service, update);
		else {
			service->tracking_requested = false;
			satellite_tracking_stop(&service->tracking);
		}
		stopped_tracking = true;
	}
	if (!enabled) {
		satellite_scan_cancel(service);
		unlock();
		return stopped_tracking;
	}
	if (!inventory_ok) {
		unlock();
		return stopped_tracking;
	}
	// Every request predicts again (the list's countdowns age, and a satellite's next pass is only found by a new
	// scan), except while one runs, or while a satellite is tracked: the scan would take the tracking session's
	// record workspace. The list from the last scan stays shown either way
	if (service->scan_status == SATELLITE_SERVICE_SCAN_RUNNING || service->tracking_requested) {
		unlock();
		return stopped_tracking;
	}
	service->scan_search_started = false;

	service->scan_start_ms = now_ms;
	service->scan_completed = 0u;
	service->scan_result_count = 0u;
	service->scan_status = SATELLITE_SERVICE_SCAN_RUNNING;
	unlock();
	if (!store_changed)
		(void)satellite_refresh_inventory(service, service->store_generation);
	lock();
	if (service->scan_status == SATELLITE_SERVICE_SCAN_UNAVAILABLE) {
		unlock();
		return stopped_tracking;
	}
	if (service->scan_total == 0u) {
		satellite_scan_finish(service);
		unlock();
		return stopped_tracking;
	}
	unlock();

	position_fix_t fix;
	int64_t utc_s;
#if CONFIG_POSITION
	uint8_t source = position_fix_for_satellite(&fix, now_ms);
	bool have_time = satellite_utc_now(&utc_s, now_ms);
	if (source == POSITION_SRC_NONE || fix.alt_m == POSITION_ALT_NONE || !have_time) {
		// Which one is missing, so the pass list can open the screen that sets it
		lock();
		service->scan_status = source == POSITION_SRC_NONE || fix.alt_m == POSITION_ALT_NONE ?
			SATELLITE_SERVICE_SCAN_NO_POSITION : SATELLITE_SERVICE_SCAN_NO_TIME;
		unlock();
		return stopped_tracking;
	}
#else
	(void)fix;
	(void)utc_s;
	lock();
	service->scan_status = SATELLITE_SERVICE_SCAN_NO_POSITION;
	unlock();
	return stopped_tracking;
#endif
	lock();
	service->scan_start_utc_s = utc_s;
	service->scan_latitude_e7 = fix.lat;
	service->scan_longitude_e7 = fix.lon;
	service->scan_altitude_m = (int16_t)fix.alt_m;
	service->scan_status = SATELLITE_SERVICE_SCAN_RUNNING;
	service->next_scan_ms = now_ms;
	unlock();
	return stopped_tracking;
}

#if CONFIG_POSITION
static void satellite_scan_add_result(satellite_service_t *service, uint8_t index, const satellite_pass_t *pass)
{
	uint32_t maximum_elevation = (pass->maximum_elevation_tenths_deg + 5u) / 10u;
	if (maximum_elevation > 90u)
		maximum_elevation = 90u;
	// The search starts at the snapshot and looks back at most 30 minutes, and ends within its horizon
	int64_t aos_offset_s = pass->aos_s - service->scan_start_utc_s;
	int64_t duration_s = pass->los_s - pass->aos_s;
	if (aos_offset_s < INT32_MIN || aos_offset_s > INT32_MAX || duration_s <= 0)
		return;
	satellite_service_pass_t entry = {
		.aos_offset_s = (int32_t)aos_offset_s,
		.duration_s = duration_s > UINT16_MAX ? UINT16_MAX : (uint16_t)duration_s,
		.record_index = index,
		.maximum_elevation_deg = (uint8_t)maximum_elevation,
	};
	// In AOS order; a full list (it holds one pass per record, so it never is) keeps the earliest
	uint8_t count = service->scan_result_count;
	uint8_t at = 0u;
	while (at < count && service->scan_passes[at].aos_offset_s <= entry.aos_offset_s)
		at++;
	if (at >= SATELLITE_SERVICE_SCAN_MAX_RECORDS)
		return;
	if (count < SATELLITE_SERVICE_SCAN_MAX_RECORDS)
		count++;
	for (uint8_t move = (uint8_t)(count - 1u); move > at; move--)
		service->scan_passes[move] = service->scan_passes[move - 1u];
	service->scan_passes[at] = entry;
	service->scan_result_count = count;
}

static void satellite_scan_advance_record(satellite_service_t *service)
{
	if (service->scan_completed < service->scan_total)
		service->scan_completed++;
	service->scan_search_started = false;
}
#endif

__attribute__((noinline)) void satellite_service_scan_step(satellite_service_t *service, uint32_t now_ms)
{
	if (service == NULL || service->scan_status != SATELLITE_SERVICE_SCAN_RUNNING ||
	    (int32_t)(now_ms - service->next_scan_ms) < 0)
		return;
	bool have_record = true;
#if CONFIG_POSITION
	if (!service->scan_search_started && service->scan_completed < service->scan_total) {
		have_record = satellite_store_get(service->scan_completed, &service->tracking.record_scratch);
		if (satellite_store_generation() != service->store_generation) {
			lock();
			service->list_valid = false;
			service->list_count = 0u;
			service->scan_result_count = 0u;
			service->scan_status = SATELLITE_SERVICE_SCAN_UNAVAILABLE;
			unlock();
			return;
		}
	}
#endif
	lock();
	if (!service->scan_search_started) {
		if (service->scan_completed >= service->scan_total) {
			satellite_scan_finish(service);
			unlock();
			return;
		}
#if CONFIG_POSITION
		if (!have_record ||
		    !satellite_tracking_start_record(&service->tracking, service->scan_completed, 0u, 0u,
						     &service->tracking.record_scratch)) {
			satellite_scan_advance_record(service);
			service->next_scan_ms = now_ms + SERVICE_TICK_MS;
			unlock();
			return;
		}
		service->tracking.enabled = false;
		if (!satellite_pass_search_begin(&service->tracking.pass_search, &service->tracking.orbit,
						 service->scan_start_utc_s, SATELLITE_PASS_MAX_HORIZON_HOURS,
						 service->scan_latitude_e7, service->scan_longitude_e7,
						 service->scan_altitude_m)) {
			satellite_scan_advance_record(service);
			service->next_scan_ms = now_ms + SERVICE_TICK_MS;
			unlock();
			return;
		}
		service->scan_search_started = true;
		service->next_scan_ms = now_ms + SERVICE_TICK_MS;
		unlock();
		return;
#else
		(void)have_record;
		service->scan_status = SATELLITE_SERVICE_SCAN_UNAVAILABLE;
		unlock();
		return;
#endif
	}
#if CONFIG_POSITION
	satellite_pass_status_t pass_status = satellite_pass_search_step(&service->tracking.pass_search,
		&service->tracking.orbit, service->scan_latitude_e7, service->scan_longitude_e7,
		service->scan_altitude_m, SATELLITE_PASS_SCAN_SAMPLES_PER_STEP);
	service->next_scan_ms = now_ms + SERVICE_TICK_MS;
	if (pass_status == SATELLITE_PASS_PENDING) {
		unlock();
		return;
	}
	if (pass_status == SATELLITE_PASS_COMPLETE && service->tracking.pass_search.pass_valid)
		satellite_scan_add_result(service, service->scan_completed, &service->tracking.pass_search.pass);
	satellite_scan_advance_record(service);
#endif
	unlock();
}

bool satellite_service_tick(satellite_service_t *service, uint32_t now_ms,
			    const satellite_service_channel_t *channel, satellite_service_update_t *update)
{
	if (service == NULL || update == NULL || !service->tracking_requested)
		return false;
	lock();
	if (!satellite_channel_matches(service, channel) || channel->hotspot || channel->scan != 0u) {
		satellite_stop(service, update);
		unlock();
		return true;
	}
	if (service->tracking.enabled && service->tracking.pass_search_started &&
	    service->tracking.pass_search.status == SATELLITE_PASS_PENDING)
		satellite_tracking_forecast_step(&service->tracking);
	if ((int32_t)(now_ms - service->next_tracking_ms) < 0) {
		unlock();
		return false;
	}
	service->next_tracking_ms = now_ms + SERVICE_TRACKING_PERIOD_MS;
	satellite_tracking_status_t status = service->tracking.enabled ?
		satellite_tracking_tick(&service->tracking, now_ms, 10u) : SATELLITE_TRACKING_UNAVAILABLE;
	satellite_update(service, status, 0u, update);
	unlock();
	return true;
}

void satellite_service_live_view(const satellite_service_t *service, satellite_service_live_view_t *view)
{
	if (service == NULL || view == NULL)
		return;
	memset(view, 0, sizeof(*view));
	if (!service->tracking_requested)
		return;
	const satellite_tracking_t *tracking = &service->tracking;
	const satellite_pass_t *next_pass = satellite_tracking_next_pass(tracking);
	view->pass_valid = service->tracking_requested && tracking->enabled && next_pass != NULL;
	view->pass_los_known = view->pass_valid && next_pass->los_s != 0;
	view->pass_horizon_clipped = view->pass_valid && next_pass->horizon_clipped;
	satellite_service_path_view(service, &view->path);
	if (view->pass_valid) {
		if (next_pass->aos_s > tracking->last_utc_s) {
			int64_t seconds = next_pass->aos_s - tracking->last_utc_s;
			view->aos_in_s = seconds > UINT32_MAX ? UINT32_MAX : (uint32_t)seconds;
		}
		if (next_pass->los_s > tracking->last_utc_s) {
			int64_t seconds = next_pass->los_s - tracking->last_utc_s;
			view->los_in_s = seconds > UINT32_MAX ? UINT32_MAX : (uint32_t)seconds;
		}
		view->pass_visible_now = tracking->observation.elevation_tenths_deg >= 0 &&
			tracking->last_utc_s >= next_pass->aos_s &&
			(next_pass->los_s == 0 || tracking->last_utc_s <= next_pass->los_s);
		view->maximum_elevation_tenths = next_pass->maximum_elevation_tenths_deg;
	}
	view->elevation_tenths = tracking->enabled ? tracking->observation.elevation_tenths_deg : 0;
}

void satellite_service_path_view(const satellite_service_t *service, satellite_path_view_t *path)
{
	if (path == NULL)
		return;
	memset(path, 0, sizeof(*path));
	if (service == NULL)
		return;
	const satellite_tracking_t *tracking = &service->tracking;
	if (!service->tracking_requested || !tracking->enabled ||
	    satellite_tracking_next_pass(tracking) == NULL)
		return;
	path->count = tracking->pass_search.path_count;
	memcpy(path->points, tracking->pass_search.path,
	       (size_t)path->count * sizeof(path->points[0]));
	path->azimuth_deg = (uint16_t)((tracking->observation.azimuth_tenths_deg + 5u) / 10u);
	if (path->azimuth_deg >= 360u)
		path->azimuth_deg = 0u;
}

void satellite_service_scan_state(const satellite_service_t *service, uint8_t *status, uint8_t *completed,
				  uint8_t *total, uint8_t *passes, int64_t *start_utc_s, uint32_t *start_ms)
{
	if (service == NULL)
		return;
	if (status != NULL)
		*status = service->scan_status;
	if (completed != NULL)
		*completed = service->scan_completed;
	if (total != NULL)
		*total = service->scan_total;
	if (passes != NULL)
		*passes = service->scan_result_count;
	if (start_utc_s != NULL)
		*start_utc_s = service->scan_start_utc_s;
	if (start_ms != NULL)
		*start_ms = service->scan_start_ms;
}

// The list as of now_ms: a pass is Now from its AOS and gone at its LOS, timed from the list's snapshot
static int64_t list_elapsed_s(const satellite_service_t *service, uint32_t now_ms)
{
	return (int64_t)((uint32_t)(now_ms - service->list_ms) / 1000u);
}

static bool list_entry_shown(const satellite_service_t *service, const satellite_service_pass_t *entry,
			     int64_t elapsed_s)
{
	return entry->record_index < service->scan_total &&
		(int64_t)entry->aos_offset_s + entry->duration_s > elapsed_s;
}

uint8_t satellite_service_list_count(const satellite_service_t *service, uint32_t now_ms)
{
	if (service == NULL || !service->list_valid)
		return 0u;
	int64_t elapsed_s = list_elapsed_s(service, now_ms);
	uint8_t shown = 0u;
	for (uint8_t i = 0u; i < service->list_count; i++)
		if (list_entry_shown(service, &service->list_passes[i], elapsed_s))
			shown++;
	return shown;
}

bool satellite_service_list_pass(const satellite_service_t *service, uint8_t rank, uint32_t now_ms,
				 satellite_service_list_pass_t *pass)
{
	if (service == NULL || pass == NULL || !service->list_valid)
		return false;
	int64_t elapsed_s = list_elapsed_s(service, now_ms);
	for (uint8_t i = 0u; i < service->list_count; i++) {
		const satellite_service_pass_t *entry = &service->list_passes[i];
		if (!list_entry_shown(service, entry, elapsed_s))
			continue;
		if (rank-- != 0u)
			continue;
		pass->record_index = entry->record_index;
		pass->maximum_elevation_deg = entry->maximum_elevation_deg;
		pass->visible_now = entry->aos_offset_s <= elapsed_s;
		pass->aos_s = service->list_utc_s + entry->aos_offset_s;
		return true;
	}
	return false;
}

bool satellite_service_summary(const satellite_service_t *service, uint8_t record_index,
			       satellite_record_brief_t *summary)
{
	if (service == NULL || summary == NULL || record_index >= service->scan_total ||
	    service->scan_summary_names[record_index][0] == '\0')
		return false;
	memset(summary, 0, sizeof(*summary));
	memcpy(summary->name, service->scan_summary_names[record_index], SATELLITE_RECORD_BRIEF_NAME_MAX);
	while (summary->name_length < SATELLITE_RECORD_BRIEF_NAME_MAX &&
	       summary->name[summary->name_length] != '\0')
		summary->name_length++;
	return true;
}

bool satellite_service_oldest_tle_epoch(const satellite_service_t *service, uint32_t *epoch)
{
	if (service == NULL || epoch == NULL || service->scan_total == 0u ||
	    service->scan_summary_names[0][0] == '\0')
		return false;
	*epoch = service->scan_oldest_tle_epoch;
	return true;
}
