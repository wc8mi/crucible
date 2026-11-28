// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 David Behnke
// The debug-link satellite TLE store on simulated NOR: bounded capacity, merged commits, input validation and aborts.
#include <stdio.h>
#include <string.h>
#include "debuglink/debuglink.h"
#include "debuglink/debuglink_proto.h"
#include "clock/clock.h"
#include "hal_time.h"
#include "satellite/channels.h"
#include "satellite/frequency.h"
#include "satellite/store.h"
#include "storage/storage.h"
#include "sim/sim_flash.h"

static int failures, checks;

#define CHECK(cond)                                                                                                \
	do {                                                                                                       \
		checks++;                                                                                          \
		if (!(cond)) {                                                                                     \
			failures++;                                                                                \
			printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);                                     \
		}                                                                                                  \
	} while (0)

void storage_lock(void) { }
void storage_unlock(void) { }
void storage_quick_lock(void) { }
void storage_quick_unlock(void) { }

#define FLASH_SIZE 0x13000u
#define TEST_RECORD_MAX (4u + 1u + 48u + 2u * 69u)
// A profile ID list that fits one PROFILE_SET request (the protocol-v7 clients' maximum)
#define V7_PROFILES 10u
#define INFO_LEN 7u	// protocol v9: status, version, capacity u16, count u16, profile capacity
static band_t test_band = { .lo_hz = 10000000u, .hi_hz = 999999999u, .tx = true };
static const hal_flash_map_t map = {
	.settings_addr = 0x01000u, .settings_size = 0x02000u, .journal_addr = 0x03000u,
	.openfw_eeprom = 0, .openfw_flash = 0x08000u, .openfw_end = 0x10000u,
	.satellite_addr = 0x10000u, .satellite_size = 0x03000u,
};
const board_t board = { .name = "satellite-test", .bands = &test_band, .band_count = 1u, .flash = &sim_flash };

static uint8_t output[256];
static bool channel_sync_result = true;
static satellite_channels_sync_status_t channel_sync_status;

bool satellite_channels_sync(void)
{
	return channel_sync_result;
}

bool satellite_channels_sync_schedule(void)
{
	if (channel_sync_status == SATELLITE_CHANNELS_SYNC_RUNNING)
		return false;
	channel_sync_status = SATELLITE_CHANNELS_SYNC_RUNNING;
	return true;
}

satellite_channels_sync_status_t satellite_channels_sync_status(void)
{
	return channel_sync_status;
}

static uint16_t get16(const uint8_t *p)
{
	return (uint16_t)((uint16_t)p[0] | (uint16_t)((uint16_t)p[1] << 8));
}

static uint32_t get32(const uint8_t *p)
{
	return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static void put16(uint8_t *p, uint16_t v)
{
	p[0] = (uint8_t)v;
	p[1] = (uint8_t)(v >> 8);
}

static void put32(uint8_t *p, uint32_t v)
{
	p[0] = (uint8_t)v;
	p[1] = (uint8_t)(v >> 8);
	p[2] = (uint8_t)(v >> 16);
	p[3] = (uint8_t)(v >> 24);
}

static size_t command(const uint8_t *req, uint16_t len)
{
	memset(output, 0xEE, sizeof(output));
	return debuglink_cmd_satellite(req, len, output, sizeof(output));
}

static void make_line(uint8_t *line, char number, uint32_t id, const char *epoch)
{
	memset(line, ' ', 69);
	line[0] = (uint8_t)number;
	line[1] = ' ';
	static const char alpha5[] = "ABCDEFGHJKLMNPQRSTUVWXYZ";	// 10 to 33: Alpha-5 skips I and O
	line[2] = (uint8_t)(id < 100000u ? (char)('0' + id / 10000u) : alpha5[id / 10000u - 10u]);
	line[3] = (uint8_t)('0' + id / 1000u % 10u);
	line[4] = (uint8_t)('0' + id / 100u % 10u);
	line[5] = (uint8_t)('0' + id / 10u % 10u);
	line[6] = (uint8_t)('0' + id % 10u);
	if (number == '1') {
		line[7] = 'U';
		memcpy(line + 9, "98067A  ", 8u);
		line[17] = ' ';
		memcpy(line + 18, epoch, 14);
		line[32] = ' ';
		memcpy(line + 33, " .00016717", 10u);
		line[43] = ' ';
		memcpy(line + 44, " 00000-0", 8u);
		line[52] = ' ';
		memcpy(line + 53, " 00000-0", 8u);
		line[61] = ' ';
		line[62] = '0';
		line[63] = ' ';
		memcpy(line + 64, "0001", 4u);
	} else {
		memcpy(line + 8, " 51.6400", 8u);
		memcpy(line + 17, " 15.0000", 8u);
		memcpy(line + 26, "0005000", 7u);
		memcpy(line + 34, " 20.0000", 8u);
		memcpy(line + 43, " 30.0000", 8u);
		memcpy(line + 52, "15.50000000", 11u);
		memcpy(line + 63, "00001", 5u);
	}
	unsigned sum = 0;
	for (uint8_t i = 0; i < 68u; i++) {
		if (line[i] >= '0' && line[i] <= '9') sum += line[i] - '0';
		else if (line[i] == '-') sum++;
	}
	line[68] = (uint8_t)('0' + sum % 10u);
}

static void set_revolution_field(uint8_t *line, const char field[5])
{
	memcpy(line + 63u, field, 5u);
	unsigned sum = 0u;
	for (uint8_t i = 0u; i < 68u; i++) {
		if (line[i] >= '0' && line[i] <= '9') sum += line[i] - '0';
		else if (line[i] == '-') sum++;
	}
	line[68] = (uint8_t)('0' + sum % 10u);
}

static uint16_t make_record(uint8_t *out, uint32_t id, const char *name, const char *epoch)
{
	uint8_t name_len = (uint8_t)strlen(name);
	put32(out, id);
	out[4] = name_len;
	memcpy(out + 5, name, name_len);
	uint8_t *line1 = out + 5 + name_len;
	uint8_t *line2 = line1 + 69;
	make_line(line1, '1', id, epoch);
	make_line(line2, '2', id, "00000.00000000");
	return (uint16_t)(5u + name_len + 138u);
}

static bool install_operation(const uint8_t *data, uint16_t data_len, uint16_t count, bool bad_crc, bool bad_tle,
			     bool bad_orbit, uint8_t begin_operation)
{
	uint8_t transfer_data[SATELLITE_STORE_MAX_RECORDS * TEST_RECORD_MAX];
	memcpy(transfer_data, data, data_len);
	if (bad_tle) transfer_data[5u + transfer_data[4] + 68u] ^= 1u;
	if (bad_orbit) {
		uint8_t *line2 = transfer_data + 5u + transfer_data[4] + 69u;
		memcpy(line2 + 52u, "00.00000000", 11u);
		unsigned sum = 0;
		for (uint8_t i = 0; i < 68u; i++) {
			if (line2[i] >= '0' && line2[i] <= '9') sum += line2[i] - '0';
			else if (line2[i] == '-') sum++;
		}
		line2[68] = (uint8_t)('0' + sum % 10u);
	}
	uint32_t crc = storage_crc32(0, transfer_data, data_len);
	uint8_t req[64];
	req[0] = begin_operation;
	put16(req + 1, count);
	put16(req + 3, data_len);
	put32(req + 5, crc);
	CHECK(command(req, 9) == 3 && output[0] == DL_ST_OK);
	if (output[0] != DL_ST_OK) return false;
	uint16_t transaction = get16(output + 1);
	for (uint16_t off = 0; off < data_len;) {
		uint16_t remaining = (uint16_t)(data_len - off);
		uint16_t n = remaining > 59u ? 59u : remaining;
		req[0] = DL_SAT_OP_DATA;
		put16(req + 1, transaction);
		put16(req + 3, off);
		memcpy(req + 5, transfer_data + off, n);
		CHECK(command(req, (uint16_t)(5u + n)) == 3 && output[0] == DL_ST_OK && get16(output + 1) == off + n);
		off = (uint16_t)(off + n);
	}
	req[0] = DL_SAT_OP_COMMIT;
	put16(req + 1, transaction);
	put32(req + 3, crc ^ (bad_crc ? 1u : 0u));
	command(req, 7);
	if (bad_crc || bad_tle || bad_orbit) {
		CHECK(output[0] == DL_ST_REFUSED);
		req[0] = DL_SAT_OP_ABORT;
		put16(req + 1, transaction);
		CHECK(command(req, 3) == 1 && output[0] == DL_ST_OK);
		return false;
	}
	CHECK(output[0] == DL_ST_OK);
	return output[0] == DL_ST_OK;
}

static bool install(const uint8_t *data, uint16_t data_len, uint16_t count, bool bad_crc, bool bad_tle,
		    bool bad_orbit)
{
	return install_operation(data, data_len, count, bad_crc, bad_tle, bad_orbit, DL_SAT_OP_BEGIN);
}

static bool install_replace(const uint8_t *data, uint16_t data_len, uint16_t count)
{
	return install_operation(data, data_len, count, false, false, false, DL_SAT_OP_REPLACE_BEGIN);
}

static bool install_replace_profile(const uint8_t *data, uint16_t data_len, satellite_frequency_profile_t profile)
{
	uint8_t req[64];
	uint32_t crc = storage_crc32(0u, data, data_len);
	req[0] = DL_SAT_OP_REPLACE_BEGIN;
	put16(req + 1u, 1u);
	put16(req + 3u, data_len);
	put32(req + 5u, crc);
	CHECK(command(req, 9u) == 3u && output[0] == DL_ST_OK);
	if (output[0] != DL_ST_OK)
		return false;
	uint16_t transaction = get16(output + 1u);
	for (uint16_t offset = 0u; offset < data_len;) {
		uint16_t remaining = (uint16_t)(data_len - offset);
		uint16_t n = remaining > 59u ? 59u : remaining;
		req[0] = DL_SAT_OP_DATA;
		put16(req + 1u, transaction);
		put16(req + 3u, offset);
		memcpy(req + 5u, data + offset, n);
		CHECK(command(req, (uint16_t)(5u + n)) == 3u && output[0] == DL_ST_OK);
		if (output[0] != DL_ST_OK)
			return false;
		offset = (uint16_t)(offset + n);
	}
	uint8_t stage[18] = { DL_SAT_OP_PROFILE_STAGE };
	put16(stage + 1u, transaction);
	stage[3] = 1u;
	put32(stage + 4u, profile.catalog_id);
	put32(stage + 8u, profile.rx_hz);
	put32(stage + 12u, profile.tx_hz);
	put16(stage + 16u, profile.tx_tone_tenths);
	CHECK(command(stage, sizeof(stage)) == 1u && output[0] == DL_ST_OK);
	if (output[0] != DL_ST_OK)
		return false;
	req[0] = DL_SAT_OP_COMMIT;
	put16(req + 1u, transaction);
	put32(req + 3u, crc);
	CHECK(command(req, 7u) == 1u && output[0] == DL_ST_OK);
	return output[0] == DL_ST_OK;
}

static bool install_replace_profile_chunks(const uint8_t *data, uint16_t data_len, uint8_t count,
					  const satellite_frequency_profile_t *profiles)
{
	uint8_t req[64] = { DL_SAT_OP_REPLACE_BEGIN };
	uint32_t crc = storage_crc32(0u, data, data_len);
	put16(req + 1u, count);
	put16(req + 3u, data_len);
	put32(req + 5u, crc);
	CHECK(command(req, 9u) == 3u && output[0] == DL_ST_OK);
	if (output[0] != DL_ST_OK)
		return false;
	uint16_t transaction = get16(output + 1u);
	for (uint16_t offset = 0u; offset < data_len;) {
		uint16_t remaining = (uint16_t)(data_len - offset);
		uint16_t n = remaining > 59u ? 59u : remaining;
		req[0] = DL_SAT_OP_DATA;
		put16(req + 1u, transaction);
		put16(req + 3u, offset);
		memcpy(req + 5u, data + offset, n);
		CHECK(command(req, (uint16_t)(5u + n)) == 3u && output[0] == DL_ST_OK);
		offset = (uint16_t)(offset + n);
	}
	for (uint8_t start = 0u; start < count; start = (uint8_t)(start + 4u)) {
		uint8_t chunk = (uint8_t)(count - start);
		if (chunk > 4u)
			chunk = 4u;
		req[0] = DL_SAT_OP_PROFILE_STAGE_CHUNK;
		put16(req + 1u, transaction);
		req[3] = count;
		req[4] = start;
		req[5] = chunk;
		for (uint8_t i = 0u; i < chunk; i++) {
			uint8_t *p = req + 6u + (uint16_t)i * 14u;
			put32(p, profiles[start + i].catalog_id);
			put32(p + 4u, profiles[start + i].rx_hz);
			put32(p + 8u, profiles[start + i].tx_hz);
			put16(p + 12u, profiles[start + i].tx_tone_tenths);
		}
		uint16_t request_len = (uint16_t)(6u + (uint16_t)chunk * 14u);
		uint32_t reads_before = sim_flash_reads();
		CHECK(request_len <= 64u && command(req, request_len) == 1u && output[0] == DL_ST_OK);
		if (start + chunk == count)
			CHECK(sim_flash_reads() - reads_before == 4u * count + 1u);
		if (start == 0u) {
			req[0] = DL_SAT_OP_COMMIT;
			put16(req + 1u, transaction);
			put32(req + 3u, crc);
			CHECK(command(req, 7u) == 1u && output[0] == DL_ST_REFUSED);
		}
	}
	req[0] = DL_SAT_OP_COMMIT;
	put16(req + 1u, transaction);
	put32(req + 3u, crc);
	CHECK(command(req, 7u) == 1u && output[0] == DL_ST_OK);
	return output[0] == DL_ST_OK;
}

static void test_inventory_transactions(void)
{
	uint8_t req[9] = { DL_SAT_OP_INFO };
	CHECK(command(req, 1) == INFO_LEN && output[0] == DL_ST_OK && output[1] == 9 &&
	      get16(output + 2) == SATELLITE_STORE_MAX_RECORDS && get16(output + 4) == 0 &&
	      output[6] == SATELLITE_PROFILE_MAX);
	uint8_t profile_req = DL_SAT_OP_PROFILE_GET;
	CHECK(command(&profile_req, 1u) == 14u && output[0] == DL_ST_OK && output[1] == 3u &&
	      get32(output + 2u) == 25544u && get32(output + 6u) == 27607u && get32(output + 10u) == 43017u);
	CHECK(satellite_store_count() == 0u);
	uint8_t sync_req = DL_SAT_OP_SYNC_CHANNELS;
	CHECK(command(&sync_req, 1u) == 1u && output[0] == DL_ST_OK);
	channel_sync_result = false;
	uint8_t sync_status_req = DL_SAT_OP_SYNC_CHANNELS_STATUS;
	CHECK(command(&sync_status_req, 1u) == 2u && output[0] == DL_ST_OK &&
	      output[1] == SATELLITE_CHANNELS_SYNC_RUNNING);
	channel_sync_status = channel_sync_result ? SATELLITE_CHANNELS_SYNC_COMPLETE :
		SATELLITE_CHANNELS_SYNC_FAILED;
	CHECK(command(&sync_status_req, 1u) == 2u && output[0] == DL_ST_OK &&
	      output[1] == SATELLITE_CHANNELS_SYNC_FAILED);
	channel_sync_result = true;

	uint8_t data[SATELLITE_STORE_MAX_RECORDS * TEST_RECORD_MAX];
	uint16_t first_len = make_record(data, 25544u, "ISS", "26315.50000000");
	CHECK(install(data, first_len, 1, false, false, false));
	uint16_t second_len = make_record(data + first_len, 20580u, "HST", "26315.50000000");
	CHECK(install(data + first_len, second_len, 1, false, false, false));
	satellite_record_t satellite;
	CHECK(satellite_store_count() == 2u);
	CHECK(satellite_store_get(0, &satellite));
	CHECK(satellite.catalog_id == 20580u && satellite.name_length == 3u && strcmp(satellite.name, "HST") == 0);
	CHECK(memcmp(satellite.line1, data + first_len + 8u, 69u) == 0);
	CHECK(memcmp(satellite.line2, data + first_len + 8u + 69u, 69u) == 0);
	satellite_record_summary_t summary;
	CHECK(satellite_store_summary_get(0u, &summary));
	CHECK(summary.catalog_id == satellite.catalog_id && summary.name_length == satellite.name_length &&
	      strcmp(summary.name, satellite.name) == 0);
	CHECK(!satellite_store_summary_get(2u, &summary));
	CHECK(!satellite_store_get(2, &satellite));
	uint32_t selected_profiles[SATELLITE_PROFILE_MAX] = {
		40908u, 40931u, 43678u, 61781u, 63213u, 63214u, 63215u, 67291u, 63217u, 63218u
	};
	CHECK(satellite_store_profiles_set(V7_PROFILES, selected_profiles));
	uint8_t selected_count = 0u;
	uint32_t selected_readback[SATELLITE_PROFILE_MAX] = { 0 };
	CHECK(satellite_store_profiles_get(&selected_count, selected_readback) &&
	      selected_count == V7_PROFILES && memcmp(selected_readback, selected_profiles, V7_PROFILES * 4u) == 0);
	satellite_frequency_profile_t frequency_profile;
	CHECK(satellite_frequency_profile(40908u, &frequency_profile) && frequency_profile.rx_hz == 437200000u);
	CHECK(!satellite_frequency_profile(25544u, &frequency_profile));
	uint32_t invalid_profiles[SATELLITE_PROFILE_MAX] = { 25544u, 25544u };
	CHECK(!satellite_store_profiles_set(2u, invalid_profiles));
	invalid_profiles[1] = 20580u;
	CHECK(!satellite_store_profiles_set(2u, invalid_profiles));

	char replacement_line1[70] = {0}, replacement_line2[70] = {0};
	make_line((uint8_t *)replacement_line1, '1', satellite.catalog_id, "26316.50000000");
	make_line((uint8_t *)replacement_line2, '2', satellite.catalog_id, "00000.00000000");
	CHECK(satellite_store_replace(0u, replacement_line1, replacement_line2));
	CHECK(satellite_store_count() == 2u && satellite_store_get(0u, &satellite));
	CHECK(satellite.catalog_id == 20580u && strcmp(satellite.name, "HST") == 0 &&
	      memcmp(satellite.line1, replacement_line1, 69u) == 0);
	CHECK(satellite_store_profiles_get(&selected_count, selected_readback) &&
	      selected_count == V7_PROFILES && memcmp(selected_readback, selected_profiles, V7_PROFILES * 4u) == 0);
	replacement_line1[68] = replacement_line1[68] == '9' ? '0' : (char)(replacement_line1[68] + 1);
	CHECK(!satellite_store_replace(0u, replacement_line1, replacement_line2));
	CHECK(satellite_store_get(0u, &satellite) && memcmp(satellite.line1, replacement_line1, 68u) == 0 &&
	      satellite.line1[68] != replacement_line1[68]);
	make_line((uint8_t *)replacement_line1, '1', 99999u, "26316.50000000");
	CHECK(!satellite_store_replace(0u, replacement_line1, replacement_line2));

	req[0] = DL_SAT_OP_INFO;
	CHECK(command(req, 1) == INFO_LEN && output[0] == DL_ST_OK && get16(output + 4) == 2);
	uint8_t list_req[3] = { DL_SAT_OP_LIST, 0, 0 };
	CHECK(command(list_req, sizeof(list_req)) == 18 && output[0] == DL_ST_OK && output[1] == 2);
	CHECK(get32(output + 2) == 20580u && get32(output + 10) == 25544u && get32(output + 6) != 0u);

	uint16_t replacement_len = make_record(data, 25544u, "ISS UPDATED", "26316.50000000");
	CHECK(!install(data, replacement_len, 1, true, false, false));
	CHECK(command(req, 1) == INFO_LEN && output[0] == DL_ST_OK && get16(output + 4) == 2);
	CHECK(command(list_req, sizeof(list_req)) == 18 && output[0] == DL_ST_OK && output[1] == 2);
	CHECK(get32(output + 2) == 20580u && get32(output + 10) == 25544u);
	uint32_t old_epoch = get32(output + 14);
	CHECK(install(data, replacement_len, 1, false, false, false));
	CHECK(command(list_req, sizeof(list_req)) == 18 && output[0] == DL_ST_OK && output[1] == 2);
	CHECK(get32(output + 2) == 20580u && get32(output + 10) == 25544u && get32(output + 14) != old_epoch);
	uint32_t committed_epoch = get32(output + 14);
	CHECK(!install(data, replacement_len, 1, false, true, false));
	CHECK(!install(data, replacement_len, 1, false, false, true));
	CHECK(command(req, 1) == INFO_LEN && output[0] == DL_ST_OK && get16(output + 4) == 2);

	uint16_t interrupted_len = make_record(data, 25544u, "ISS INTERRUPTED", "26317.50000000");
	uint32_t interrupted_crc = storage_crc32(0, data, interrupted_len);
	uint8_t transfer[64] = { DL_SAT_OP_BEGIN };
	put16(transfer + 1, 1);
	put16(transfer + 3, interrupted_len);
	put32(transfer + 5, interrupted_crc);
	CHECK(command(transfer, 9) == 3 && output[0] == DL_ST_OK);
	uint16_t transaction = get16(output + 1);
	for (uint16_t off = 0; off < interrupted_len;) {
		uint16_t remaining = (uint16_t)(interrupted_len - off);
		uint16_t n = remaining > 59u ? 59u : remaining;
		transfer[0] = DL_SAT_OP_DATA;
		put16(transfer + 1, transaction);
		put16(transfer + 3, off);
		memcpy(transfer + 5, data + off, n);
		CHECK(command(transfer, (uint16_t)(5u + n)) == 3 && output[0] == DL_ST_OK);
		off = (uint16_t)(off + n);
	}
	sim_flash_cut_after(1);
	transfer[0] = DL_SAT_OP_COMMIT;
	put16(transfer + 1, transaction);
	put32(transfer + 3, interrupted_crc);
	CHECK(command(transfer, 7) == 1 && output[0] == DL_ST_REFUSED);
	sim_flash_power_on();
	transfer[0] = DL_SAT_OP_ABORT;
	put16(transfer + 1, transaction);
	CHECK(command(transfer, 3) == 1 && output[0] == DL_ST_OK);
	CHECK(command(req, 1) == INFO_LEN && output[0] == DL_ST_OK && get16(output + 4) == 2);
	CHECK(command(list_req, sizeof(list_req)) == 18 && output[0] == DL_ST_OK && get32(output + 14) == committed_epoch);
	list_req[1] = 2;
	CHECK(command(list_req, sizeof(list_req)) == 2 && output[0] == DL_ST_OK && output[1] == 0);
	uint8_t begin[9] = { DL_SAT_OP_BEGIN };
	put16(begin + 1, SATELLITE_STORE_MAX_RECORDS + 1u);
	put16(begin + 3, (SATELLITE_STORE_MAX_RECORDS + 1u) * 144u);
	CHECK(command(begin, sizeof(begin)) == 1 && output[0] == DL_ST_BAD_ARG);
	uint16_t keep_len = make_record(data, 25544u, "ISS", "26318.50000000");
	CHECK(install_replace(data, keep_len, 1u));
	CHECK(command(req, 1u) == INFO_LEN && output[0] == DL_ST_OK && get16(output + 4u) == 1u);
	list_req[1] = 0u;
	CHECK(command(list_req, sizeof(list_req)) == 10u && output[0] == DL_ST_OK && output[1] == 1u &&
	      get32(output + 2u) == 25544u);
	CHECK(satellite_store_profiles_get(&selected_count, selected_readback) &&
	      selected_count == V7_PROFILES && memcmp(selected_readback, selected_profiles, V7_PROFILES * 4u) == 0);
	static const uint32_t chunked_ids[SATELLITE_PROFILE_MAX] = {
		25544u, 27607u, 40908u, 40931u, 43017u, 43678u, 61781u, 63213u, 63214u, 63215u
	};
	satellite_frequency_profile_t chunked_profiles[SATELLITE_PROFILE_MAX] = { 0 };
	uint16_t chunked_len = 0u, five_record_len = 0u;
	for (uint8_t i = 0u; i < V7_PROFILES; i++) {
		chunked_profiles[i].catalog_id = chunked_ids[i];
		chunked_profiles[i].rx_hz = 145900000u;
		chunked_profiles[i].tx_hz = 435100000u;
		chunked_profiles[i].tx_tone_tenths = 885u;
		uint16_t record_offset = chunked_len;
		uint16_t record_length = make_record(data + record_offset, chunked_ids[i], "SAT", "26318.50000000");
		if (i >= 5u)
			set_revolution_field(data + record_offset + 5u + 3u + 69u, " 1234");
		chunked_len = (uint16_t)(chunked_len + record_length);
		if (i == 4u)
			five_record_len = chunked_len;
	}
	CHECK(install_replace_profile_chunks(data, five_record_len, 5u, chunked_profiles));
	CHECK(install_replace_profile_chunks(data, chunked_len, V7_PROFILES, chunked_profiles));
	CHECK(satellite_store_count() == V7_PROFILES);
	CHECK(satellite_frequency_profile(63215u, &frequency_profile) && frequency_profile.rx_hz == 145900000u &&
	      frequency_profile.tx_hz == 435100000u && frequency_profile.tx_tone_tenths == 885u);
}

static void test_corrupt_empty_area_recovers(void)
{
	uint8_t req = DL_SAT_OP_INFO;
	sim_flash_create(FLASH_SIZE, &map);
	CHECK(storage_init());
	for (uint8_t bank = 0u; bank < 3u; bank++)
		sim_flash_data[map.satellite_addr + (uint32_t)bank * STORAGE_SECTOR] = 0u;
	CHECK(command(&req, 1) == INFO_LEN && output[0] == DL_ST_OK && get16(output + 4u) == 0u);
	uint8_t record[TEST_RECORD_MAX];
	uint16_t length = make_record(record, 25544u, "ISS", "26315.50000000");
	CHECK(install(record, length, 1u, false, false, false));
	CHECK(satellite_store_count() == 1u);
}

static void test_commit_power_cuts(void)
{
	static const uint32_t cuts[] = { 1u, 100u, 170u, 174u, 300u, 400u, 430u };
	for (unsigned cut = 0; cut < sizeof(cuts) / sizeof(cuts[0]); cut++) {
		sim_flash_create(FLASH_SIZE, &map);
		CHECK(storage_init());
		uint8_t record[TEST_RECORD_MAX];
		uint16_t length = make_record(record, 25544u, "ISS", "26315.50000000");
		CHECK(install(record, length, 1, false, false, false));
		length = make_record(record, 25544u, "ISS UPDATED", "26316.50000000");
		uint32_t crc = storage_crc32(0, record, length);
		uint8_t req[64] = { DL_SAT_OP_BEGIN };
		put16(req + 1, 1u);
		put16(req + 3, length);
		put32(req + 5, crc);
		CHECK(command(req, 9u) == 3u && output[0] == DL_ST_OK);
		uint16_t transaction = get16(output + 1);
		for (uint16_t offset = 0; offset < length;) {
			uint16_t remaining = (uint16_t)(length - offset);
			uint16_t n = remaining > 59u ? 59u : remaining;
			req[0] = DL_SAT_OP_DATA;
			put16(req + 1, transaction);
			put16(req + 3, offset);
			memcpy(req + 5, record + offset, n);
			CHECK(command(req, (uint16_t)(5u + n)) == 3u && output[0] == DL_ST_OK);
			offset = (uint16_t)(offset + n);
		}
		sim_flash_cut_after(cuts[cut]);
		req[0] = DL_SAT_OP_COMMIT;
		put16(req + 1, transaction);
		put32(req + 3, crc);
		command(req, 7u);
		CHECK(output[0] == DL_ST_REFUSED);
		sim_flash_power_on();
		CHECK(storage_init());
		uint8_t info = DL_SAT_OP_INFO;
		CHECK(command(&info, 1u) == INFO_LEN && output[0] == DL_ST_OK && get16(output + 4) == 1u);
		uint8_t list[3] = { DL_SAT_OP_LIST, 0, 0 };
		CHECK(command(list, sizeof(list)) == 10u && output[0] == DL_ST_OK && output[1] == 1u);
		CHECK(get32(output + 2) == 25544u &&
		      (get32(output + 6) == 1794398400u || get32(output + 6) == 1794484800u));
		req[0] = DL_SAT_OP_ABORT;
		put16(req + 1, transaction);
		command(req, 3u);
	}
}

static void test_replace_power_cuts(void)
{
	static const uint32_t cuts[] = { 1u, 100u, 170u, 174u, 300u, 400u, 430u };
	for (unsigned cut = 0; cut < sizeof(cuts) / sizeof(cuts[0]); cut++) {
		sim_flash_create(FLASH_SIZE, &map);
		CHECK(storage_init());
		uint8_t initial[TEST_RECORD_MAX];
		uint16_t initial_len = make_record(initial, 25544u, "ISS", "26315.50000000");
		CHECK(install(initial, initial_len, 1u, false, false, false));
		char line1[70], line2[70];
		make_line((uint8_t *)line1, '1', 25544u, "26316.50000000");
		make_line((uint8_t *)line2, '2', 25544u, "00000.00000000");
		line1[69] = '\0';
		line2[69] = '\0';
		sim_flash_cut_after(cuts[cut]);
		CHECK(!satellite_store_replace(0u, line1, line2));
		sim_flash_power_on();
		CHECK(storage_init());
		satellite_record_t satellite;
		CHECK(satellite_store_count() == 1u && satellite_store_get(0u, &satellite));
		CHECK(satellite.catalog_id == 25544u && satellite.epoch == 1794398400u &&
		      memcmp(satellite.line1, initial + 8u, 69u) == 0);
	}
}

static void test_custom_frequency_profiles(void)
{
	sim_flash_create(FLASH_SIZE, &map);
	CHECK(storage_init());
	uint8_t record[TEST_RECORD_MAX];
	uint16_t length = make_record(record, 99001u, "MANUAL SAT", "26315.50000000");
	satellite_frequency_profile_t profile = {
		.catalog_id = 99001u, .name = "MANUAL SAT", .rx_hz = 145900000u, .tx_hz = 435100000u,
		.tx_tone_tenths = 885u,
	};
	CHECK(install_replace_profile(record, length, profile));
	satellite_frequency_profile_t readback;
	CHECK(satellite_frequency_profile(99001u, &readback) && readback.rx_hz == profile.rx_hz &&
	      readback.tx_hz == profile.tx_hz && readback.tx_tone_tenths == profile.tx_tone_tenths);
	uint8_t get_profiles = DL_SAT_OP_PROFILE_VALUES_GET;
	CHECK(command(&get_profiles, 1u) == 16u && output[0] == DL_ST_OK && output[1] == 1u &&
	      get32(output + 2u) == profile.catalog_id && get32(output + 6u) == profile.rx_hz &&
	      get32(output + 10u) == profile.tx_hz && get16(output + 14u) == profile.tx_tone_tenths);
	length = make_record(record, 99001u, "MANUAL SAT 2", "26316.50000000");
	CHECK(install_replace_profile(record, length, profile));
	satellite_record_t replacement;
	CHECK(satellite_store_count() == 1u && satellite_store_get(0u, &replacement) &&
	      replacement.catalog_id == 99001u && strcmp(replacement.name, "MANUAL SAT 2") == 0);
	CHECK(satellite_frequency_profile(99001u, &readback) && readback.rx_hz == profile.rx_hz &&
	      readback.tx_hz == profile.tx_hz && readback.tx_tone_tenths == profile.tx_tone_tenths);

	uint8_t bad_begin[9] = { DL_SAT_OP_REPLACE_BEGIN };
	put16(bad_begin + 1u, 1u);
	put16(bad_begin + 3u, length);
	uint32_t crc = storage_crc32(0u, record, length);
	put32(bad_begin + 5u, crc);
	CHECK(command(bad_begin, sizeof(bad_begin)) == 3u && output[0] == DL_ST_OK);
	uint16_t transaction = get16(output + 1u);
	uint8_t transfer[64];
	for (uint16_t offset = 0u; offset < length;) {
		uint16_t remaining = (uint16_t)(length - offset);
		uint16_t n = remaining > 59u ? 59u : remaining;
		transfer[0] = DL_SAT_OP_DATA;
		put16(transfer + 1u, transaction);
		put16(transfer + 3u, offset);
		memcpy(transfer + 5u, record + offset, n);
		CHECK(command(transfer, (uint16_t)(5u + n)) == 3u && output[0] == DL_ST_OK);
		offset = (uint16_t)(offset + n);
	}
	uint8_t invalid[18] = { DL_SAT_OP_PROFILE_STAGE };
	put16(invalid + 1u, transaction);
	invalid[3] = 1u;
	put32(invalid + 4u, profile.catalog_id);
	put32(invalid + 8u, 1000000000u);
	put32(invalid + 12u, profile.tx_hz);
	put16(invalid + 16u, profile.tx_tone_tenths);
	CHECK(command(invalid, sizeof(invalid)) == 1u && output[0] == DL_ST_BAD_ARG);
	invalid[3] = 1u;
	put32(invalid + 4u, 99002u);
	put32(invalid + 8u, profile.rx_hz);
	CHECK(command(invalid, sizeof(invalid)) == 1u && output[0] == DL_ST_BAD_ARG);
	uint8_t abort[3] = { DL_SAT_OP_ABORT };
	put16(abort + 1u, transaction);
	CHECK(command(abort, sizeof(abort)) == 1u && output[0] == DL_ST_OK);
	CHECK(satellite_frequency_profile(99001u, &readback) && readback.rx_hz == profile.rx_hz);
}

// The command's working arrays are one static buffer (debuglink_satellite.c: one debug link command runs at a time): what
// an earlier command left in it, longer or of another kind, never reaches the next
static void test_working_buffer_reuse(void)
{
	sim_flash_create(FLASH_SIZE, &map);
	CHECK(storage_init());
	static const uint32_t ten[SATELLITE_PROFILE_MAX] = {
		40908u, 40931u, 43678u, 61781u, 63213u, 63214u, 63215u, 67291u, 63217u, 63218u
	};
	uint8_t set[2u + 4u * V7_PROFILES] = { DL_SAT_OP_PROFILE_SET };
	uint8_t get_ids = DL_SAT_OP_PROFILE_GET, get_values = DL_SAT_OP_PROFILE_VALUES_GET;
	uint8_t list[3] = { DL_SAT_OP_LIST };
	uint8_t record[TEST_RECORD_MAX];

	CHECK(install(record, make_record(record, 25544u, "ISS", "26315.50000000"), 1, false, false, false));
	CHECK(command(list, 3u) == 2u + 8u && output[0] == DL_ST_OK && output[1] == 1u);	// the list buffer holds a record
	set[1] = V7_PROFILES;
	for (uint8_t i = 0u; i < V7_PROFILES; i++)
		put32(set + 2u + 4u * i, ten[i]);
	CHECK(command(set, sizeof(set)) == 1u && output[0] == DL_ST_OK);
	CHECK(command(&get_values, 1u) == 2u + 14u * V7_PROFILES && output[0] == DL_ST_OK &&
	      output[1] == V7_PROFILES && get32(output + 2u) == ten[0] &&
	      get32(output + 2u + 14u * 9u) == ten[9]);		// the buffer now holds ten profiles
	set[1] = 2u;
	CHECK(command(set, 2u + 4u * 2u) == 1u && output[0] == DL_ST_OK);
	CHECK(command(&get_ids, 1u) == 2u + 4u * 2u && output[1] == 2u && get32(output + 2u) == ten[0] &&
	      get32(output + 6u) == ten[1]);			// two ids, none of the ten profiles' bytes
	CHECK(command(&get_values, 1u) == 2u + 14u * 2u && output[1] == 2u && get32(output + 2u) == ten[0] &&
	      get32(output + 16u) == ten[1] && get32(output + 6u) != 0u);
	CHECK(command(list, 3u) == 2u + 8u && output[0] == DL_ST_OK && output[1] == 1u && get32(output + 2u) == 25544u);
	CHECK(command(&get_ids, 1u) == 2u + 4u * 2u && output[1] == 2u && get32(output + 2u) == ten[0] &&
	      get32(output + 6u) == ten[1]);
	set[1] = V7_PROFILES;
	CHECK(command(set, sizeof(set)) == 1u && output[0] == DL_ST_OK);
	CHECK(command(&get_ids, 1u) == 2u + 4u * V7_PROFILES && output[1] == V7_PROFILES &&
	      get32(output + 2u + 4u * 9u) == ten[9]);
}

static void test_arm_capability(void)
{
	sim_flash_create(FLASH_SIZE, &map);
	CHECK(storage_init());
	uint8_t data[2 * TEST_RECORD_MAX];
	uint16_t first = make_record(data, 25544u, "ISS", "26315.50000000");
	uint16_t second = make_record(data + first, 27607u, "CUSTOM NAME", "26315.50000000");
	CHECK(install(data, (uint16_t)(first + second), 2u, false, false, false));
	satellite_record_t record;
	satellite_record_summary_t summaries[2];
	uint8_t count = 0u;
	CHECK(satellite_store_list(0u, 2u, summaries, &count) && count == 2u);
	CHECK(summaries[0].flags == 0u && summaries[1].flags == SATELLITE_RECORD_NEEDS_ARM);
	CHECK(satellite_store_get(1u, &record) && record.flags == SATELLITE_RECORD_NEEDS_ARM &&
	      strcmp(record.name, "CUSTOM NAME") == 0);
	sim_flash_power_on();
	CHECK(storage_init());
	CHECK(satellite_store_summary_get(1u, &summaries[1]) &&
	      summaries[1].flags == SATELLITE_RECORD_NEEDS_ARM);
	CHECK(satellite_store_get(0u, &record) && record.flags == 0u);
}

static void test_first_install_recovery(void)
{
	sim_flash_create(FLASH_SIZE, &map);
	CHECK(storage_init());
	uint8_t record[TEST_RECORD_MAX];
	uint16_t length = make_record(record, 25544u, "ISS", "26315.50000000");
	uint32_t crc = storage_crc32(0, record, length);
	uint8_t req[64] = { DL_SAT_OP_BEGIN };
	put16(req + 1, 1u);
	put16(req + 3, length);
	put32(req + 5, crc);
	CHECK(command(req, 9u) == 3u && output[0] == DL_ST_OK);
	uint16_t transaction = get16(output + 1);
	for (uint16_t offset = 0; offset < length;) {
			uint16_t remaining = (uint16_t)(length - offset);
			uint16_t n = remaining > 59u ? 59u : remaining;
		req[0] = DL_SAT_OP_DATA;
		put16(req + 1, transaction);
		put16(req + 3, offset);
		memcpy(req + 5, record + offset, n);
		CHECK(command(req, (uint16_t)(5u + n)) == 3u && output[0] == DL_ST_OK);
		offset = (uint16_t)(offset + n);
	}
	sim_flash_cut_after(100u);
	req[0] = DL_SAT_OP_COMMIT;
	put16(req + 1, transaction);
	put32(req + 3, crc);
	CHECK(command(req, 7u) == 1u && output[0] == DL_ST_REFUSED);
	sim_flash_power_on();
	CHECK(storage_init());
	uint8_t info = DL_SAT_OP_INFO;
	CHECK(command(&info, 1u) == INFO_LEN && output[0] == DL_ST_OK && get16(output + 4) == 0u);
	req[0] = DL_SAT_OP_ABORT;
	put16(req + 1, transaction);
	CHECK(command(req, 3u) == 1u && output[0] == DL_ST_OK);
	CHECK(install(record, length, 1u, false, false, false));
	CHECK(command(&info, 1u) == INFO_LEN && output[0] == DL_ST_OK && get16(output + 4) == 1u);
}

// Six-digit catalog numbers arrive as Alpha-5 TLEs; listen-only profiles carry TX 0 and no tone
static void test_alpha5_and_listen_only_profiles(void)
{
	sim_flash_create(FLASH_SIZE, &map);
	CHECK(storage_init());
	uint8_t record[TEST_RECORD_MAX];
	uint16_t length = make_record(record, 101102u, "HADES-L", "26315.50000000");
	CHECK(record[5 + 7 + 2] == 'A' && record[5 + 7 + 69 + 2] == 'A');
	satellite_frequency_profile_t profile = {
		.catalog_id = 101102u, .name = "SO-132", .rx_hz = 436665000u, .tx_hz = 0u, .tx_tone_tenths = 0u,
	};
	CHECK(install_replace_profile(record, length, profile));
	satellite_record_t installed;
	CHECK(satellite_store_count() == 1u && satellite_store_get(0u, &installed) &&
	      installed.catalog_id == 101102u && strncmp(installed.line1 + 2, "A1102", 5u) == 0);
	satellite_frequency_profile_t readback;
	CHECK(satellite_frequency_profile(101102u, &readback) && readback.rx_hz == 436665000u &&
	      readback.tx_hz == 0u && readback.tx_tone_tenths == 0u && strcmp(readback.name, "SO-132") == 0);
	uint8_t list[3] = { DL_SAT_OP_LIST };
	CHECK(command(list, sizeof(list)) == 10u && output[0] == DL_ST_OK && output[1] == 1u &&
	      get32(output + 2u) == 101102u);

	// Full-size arrays: the store's prototypes declare [SATELLITE_PROFILE_MAX], and GCC checks a call against it
	satellite_frequency_profile_t listen[SATELLITE_PROFILE_MAX] = {
		{ 59112u, "SONATE-2", 145880000u, 0u, 0u },
		{ 101101u, "SO-131", 436888000u, 145925000u, 0u },
	};
	CHECK(satellite_store_frequency_profiles_set(2u, listen));
	listen[0].tx_tone_tenths = 670u;	// a tone with no uplink is a malformed profile
	CHECK(!satellite_store_frequency_profiles_set(2u, listen));
	listen[0].tx_tone_tenths = 0u;
	listen[0].catalog_id = SATELLITE_CATALOG_ID_MAX + 1u;
	CHECK(!satellite_store_frequency_profiles_set(2u, listen));
	static const uint32_t catalog_ids[SATELLITE_PROFILE_MAX] = { 59112u, 101101u, 101102u, 43770u };
	CHECK(satellite_store_profiles_set(4u, catalog_ids));
	CHECK(satellite_frequency_profile(43770u, &readback) && readback.tx_hz == 0u);

	length = make_record(record, SATELLITE_CATALOG_ID_MAX, "Z9999", "26315.50000000");
	CHECK(strncmp((const char *)record + 5 + 5 + 2, "Z9999", 5u) == 0);
	profile.catalog_id = SATELLITE_CATALOG_ID_MAX;
	CHECK(install_replace_profile(record, length, profile));
	CHECK(satellite_store_get(0u, &installed) && installed.catalog_id == SATELLITE_CATALOG_ID_MAX);
}

static void test_cross_band_profiles_install(void)
{
	static const satellite_frequency_profile_t profiles[SATELLITE_PROFILE_MAX] = {
		{ 25544u, "ISS", 437800000u, 145990000u, 670u },
		{ 27607u, "SO-50", 436795000u, 145850000u, 670u },
		{ 43017u, "AO-91", 145960000u, 435250000u, 0u },
	};
	static const uint32_t band_limits[][2] = {
		{ 136000000u, 174000000u },
		{ 400000000u, 480000000u },
	};
	sim_flash_create(FLASH_SIZE, &map);
	test_band.lo_hz = 10000000u;
	test_band.hi_hz = 999999999u;
	CHECK(storage_init());
	for (uint8_t band = 0u; band < sizeof(band_limits) / sizeof(band_limits[0]); band++) {
		test_band.lo_hz = band_limits[band][0];
		test_band.hi_hz = band_limits[band][1];
		CHECK(!satellite_store_frequency_profiles_set(3u, profiles));
	}
	test_band.lo_hz = 10000000u;
	test_band.hi_hz = 999999999u;
}


// Every catalog FM satellite (17) plus one of the user's own: the full 18 records and profiles in one 4 KiB sector,
// at the 48-byte name limit, staged in profile chunks; a 19th is refused
static const uint32_t all_ids[SATELLITE_STORE_MAX_RECORDS] = {
	25544u, 27607u, 40908u, 40931u, 43017u, 43678u, 61781u, 63213u, 63214u,
	63215u, 63217u, 63218u, 63219u, 63237u, 63238u, 63239u, 67291u, 99001u,
};

static void test_eighteen_records(void)
{
	static uint8_t data[SATELLITE_STORE_MAX_RECORDS * TEST_RECORD_MAX];
	static satellite_frequency_profile_t profiles[SATELLITE_PROFILE_MAX];
	static const char long_name[] = "A SATELLITE NAME FORTY EIGHT BYTES LONG ........";
	sim_flash_create(FLASH_SIZE, &map);
	CHECK(storage_init());
	CHECK(sizeof(long_name) - 1u == 48u);
	uint16_t len = 0u;
	for (uint8_t i = 0u; i < SATELLITE_STORE_MAX_RECORDS; i++) {
		len = (uint16_t)(len + make_record(data + len, all_ids[i], long_name, "26318.50000000"));
		profiles[i].catalog_id = all_ids[i];
		profiles[i].rx_hz = 436000000u + i * 5000u;
		profiles[i].tx_hz = 145900000u;
		profiles[i].tx_tone_tenths = 670u;
	}
	CHECK(len == SATELLITE_STORE_MAX_RECORDS * TEST_RECORD_MAX);
	CHECK(install_replace_profile_chunks(data, len, SATELLITE_STORE_MAX_RECORDS, profiles));
	CHECK(satellite_store_count() == SATELLITE_STORE_MAX_RECORDS);
	uint8_t list[3] = { DL_SAT_OP_LIST, 0, 0 };
	CHECK(command(list, 3u) == 2u + 8u * SATELLITE_STORE_MAX_RECORDS && output[1] == SATELLITE_STORE_MAX_RECORDS &&
	      get32(output + 2u + 8u * 17u) == 99001u);
	uint8_t values = DL_SAT_OP_PROFILE_VALUES_GET;
	CHECK(command(&values, 1u) == 2u + 14u * SATELLITE_PROFILE_MAX && output[1] == SATELLITE_PROFILE_MAX &&
	      get32(output + 2u + 14u * 17u) == 99001u && get32(output + 6u + 14u * 17u) == 436085000u);
	sim_flash_power_on();
	CHECK(storage_init());
	satellite_record_t record;
	satellite_frequency_profile_t readback;
	CHECK(satellite_store_count() == SATELLITE_STORE_MAX_RECORDS && satellite_store_get(17u, &record) &&
	      record.catalog_id == 99001u && strcmp(record.name, long_name) == 0);
	CHECK(satellite_store_profile_get(99001u, &readback) && readback.rx_hz == 436085000u);
	uint8_t begin[9] = { DL_SAT_OP_REPLACE_BEGIN };
	put16(begin + 1u, SATELLITE_STORE_MAX_RECORDS + 1u);
	put16(begin + 3u, (SATELLITE_STORE_MAX_RECORDS + 1u) * 144u);
	CHECK(command(begin, sizeof(begin)) == 1u && output[0] == DL_ST_BAD_ARG);
	CHECK(satellite_store_count() == SATELLITE_STORE_MAX_RECORDS);
}

// Protocol v9's PROFILE_SET_CHUNK: a catalog ID list longer than one request, in order, applied with its last chunk
static void test_profile_set_chunk(void)
{
	sim_flash_create(FLASH_SIZE, &map);
	CHECK(storage_init());
	uint8_t record[TEST_RECORD_MAX];
	CHECK(install(record, make_record(record, 25544u, "ISS", "26315.50000000"), 1, false, false, false));
	const uint8_t total = SATELLITE_STORE_MAX_RECORDS - 1u;	// the 17 catalog satellites
	uint8_t req[64] = { DL_SAT_OP_PROFILE_SET_CHUNK, total, 0u, 15u };
	for (uint8_t i = 0u; i < 15u; i++)
		put32(req + 4u + 4u * i, all_ids[i]);
	CHECK(command(req, 4u + 4u * 15u) == 1u && output[0] == DL_ST_OK);
	uint8_t get_ids = DL_SAT_OP_PROFILE_GET;
	CHECK(command(&get_ids, 1u) == 2u + 4u * 3u && output[1] == 3u);	// not applied until the list is whole
	req[2] = 16u;	// a gap: refused, the list dropped
	req[3] = 1u;
	put32(req + 4u, all_ids[16]);
	CHECK(command(req, 8u) == 1u && output[0] == DL_ST_BAD_ARG);
	req[2] = 15u;
	req[3] = 2u;
	put32(req + 4u, all_ids[15]);
	put32(req + 8u, all_ids[16]);
	CHECK(command(req, 12u) == 1u && output[0] == DL_ST_BAD_ARG);	// the dropped list needs its start again
	req[2] = 0u;
	req[3] = 15u;
	for (uint8_t i = 0u; i < 15u; i++)
		put32(req + 4u + 4u * i, all_ids[i]);
	CHECK(command(req, 4u + 4u * 15u) == 1u && output[0] == DL_ST_OK);
	req[2] = 15u;
	req[3] = 2u;
	put32(req + 4u, all_ids[15]);
	put32(req + 8u, all_ids[16]);
	CHECK(command(req, 12u) == 1u && output[0] == DL_ST_OK);
	CHECK(command(&get_ids, 1u) == 2u + 4u * total && output[1] == total && get32(output + 2u) == all_ids[0] &&
	      get32(output + 2u + 4u * 16u) == all_ids[16]);
	req[3] = 16u;	// more than a request holds
	CHECK(command(req, 4u + 4u * 16u) == 1u && output[0] == DL_ST_BAD_ARG);
	req[1] = 2u;	// a non-catalog ID: the whole list refused, the old one kept
	req[2] = 0u;
	req[3] = 2u;
	put32(req + 4u, 25544u);
	put32(req + 8u, 99001u);
	CHECK(command(req, 12u) == 1u && output[0] == DL_ST_REFUSED);
	CHECK(command(&get_ids, 1u) == 2u + 4u * total && output[1] == total);
}

// A bank written by version 4 (172-byte header, 10 profile slots) still reads, records and profiles; the next commit
// writes version 5 and keeps both
static void test_v4_bank_reads(void)
{
	sim_flash_create(FLASH_SIZE, &map);
	CHECK(storage_init());
	uint8_t *bank = sim_flash_data + map.satellite_addr;
	uint8_t record[TEST_RECORD_MAX];
	uint16_t len = make_record(record, 25544u, "ISS", "26315.50000000");
	uint8_t profiles[141] = { 2u };
	put32(profiles + 1u, 25544u);
	put32(profiles + 5u, 437800000u);
	put32(profiles + 9u, 145990000u);
	put16(profiles + 13u, 670u);
	put32(profiles + 15u, 27607u);
	put32(profiles + 19u, 436795000u);
	put32(profiles + 23u, 145850000u);
	put16(profiles + 27u, 670u);
	put32(bank, 0x31544653u);
	bank[4] = 4u;
	bank[5] = 1u;
	put16(bank + 6u, len);
	put32(bank + 8u, 7u);
	put32(bank + 12u, storage_crc32(0u, record, len));
	put32(bank + 16u, 0u);
	put32(bank + 20u, 0x54494D43u);
	memcpy(bank + 24u, profiles, sizeof(profiles));
	put32(bank + 165u, storage_crc32(0u, profiles, sizeof(profiles)));
	memcpy(bank + 172u, record, len);
	CHECK(storage_init());
	CHECK(satellite_store_count() == 1u && satellite_store_generation() == 7u);
	satellite_record_t satellite;
	CHECK(satellite_store_get(0u, &satellite) && satellite.catalog_id == 25544u && strcmp(satellite.name, "ISS") == 0);
	satellite_frequency_profile_t profile;
	CHECK(satellite_store_profile_get(27607u, &profile) && profile.rx_hz == 436795000u);
	uint8_t count = 0u;
	uint32_t ids[SATELLITE_PROFILE_MAX];
	CHECK(satellite_store_profiles_get(&count, ids) && count == 2u && ids[1] == 27607u);
	bank[24u + 140u] ^= 1u;	// a damaged v4 profile table: the bank is not valid
	CHECK(storage_init());
	CHECK(satellite_store_count() == 0u);
	bank[24u + 140u] ^= 1u;
	CHECK(storage_init());
	char line1[70], line2[70];
	make_line((uint8_t *)line1, '1', 25544u, "26316.50000000");
	make_line((uint8_t *)line2, '2', 25544u, "00000.00000000");
	line1[69] = line2[69] = '\0';
	CHECK(satellite_store_replace(0u, line1, line2));	// commits a version-5 bank
	sim_flash_power_on();
	CHECK(storage_init());
	CHECK(satellite_store_count() == 1u && satellite_store_generation() == 8u);
	CHECK(satellite_store_get(0u, &satellite) && memcmp(satellite.line1, line1, 69u) == 0);
	CHECK(satellite_store_profiles_get(&count, ids) && count == 2u && ids[0] == 25544u && ids[1] == 27607u);
	CHECK(satellite_store_profile_get(27607u, &profile) && profile.rx_hz == 436795000u);
	bool v5 = false;
	for (uint8_t b = 0u; b < 3u; b++) {
		const uint8_t *h = sim_flash_data + map.satellite_addr + (uint32_t)b * STORAGE_SECTOR;
		v5 = v5 || (get32(h) == 0x31544653u && h[4] == 5u && get32(h + 8u) == 8u);
	}
	CHECK(v5);
	// An additive install merges with the records the v4 bank had
	uint8_t second[TEST_RECORD_MAX];
	CHECK(install(second, make_record(second, 27607u, "SO-50", "26315.50000000"), 1, false, false, false));
	CHECK(satellite_store_count() == 2u);
}

static uint32_t fake_ms = 1000u;
uint32_t hal_millis(void)
{
	return fake_ms;
}

// CLOCK_SET: the site's computer time, taken as HOST; a time before 2020 is refused and the clock keeps its own
static void test_clock_set(void)
{
	clock_init(fake_ms);
	uint8_t req[5] = { DL_SAT_OP_CLOCK_SET };
	put32(req + 1u, 1795824000u);		// 2026-11-28 00:00:00 UTC
	CHECK(command(req, 5u) == 1u && output[0] == DL_ST_OK);
	int64_t utc = 0;
	uint8_t src = CLOCK_SRC_NONE;
	fake_ms += 2500u;
	CHECK(clock_now(&utc, &src, fake_ms) && utc == 1795824002 && src == CLOCK_SRC_HOST);
	put32(req + 1u, 1500000000u);		// 2017
	CHECK(command(req, 5u) == 1u && output[0] == DL_ST_REFUSED);
	CHECK(clock_now(&utc, NULL, fake_ms) && utc == 1795824002);
	CHECK(command(req, 4u) == 1u && output[0] == DL_ST_BAD_ARG);
}

int main(void)
{
	sim_flash_create(FLASH_SIZE, &map);
	CHECK(storage_init());
	test_inventory_transactions();
	CHECK(sim_flash_violations() == 0);
	test_corrupt_empty_area_recovers();
	test_commit_power_cuts();
	test_replace_power_cuts();
	test_custom_frequency_profiles();
	test_working_buffer_reuse();
	test_arm_capability();
	test_first_install_recovery();
	test_cross_band_profiles_install();
	test_eighteen_records();
	test_profile_set_chunk();
	test_v4_bank_reads();
	test_alpha5_and_listen_only_profiles();
	test_clock_set();
	CHECK(sim_flash_violations() == 0);
	sim_flash_free();
	if (failures != 0) {
		printf("# satelliteStoreTest FAILED (%d checks, %d failures)\n", checks, failures);
		return 1;
	}
	printf("# satelliteStoreTest PASSED (%d checks, 0 failures)\n", checks);
	return 0;
}