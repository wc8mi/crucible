// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// The Last heard list's store (core/radio/last_heard.h): what makes two calls the same entry, the order, the 20
// entries, the serials and the ages. What gets recorded is in radioFeaturesTest.c.
#include <stdio.h>
#include <string.h>

#include "config.h"
#include "radio/last_heard.h"
#include "radio/radio.h"

static int failures;
static int checks;
#define CHECK(c) do { checks++; if (!(c)) { failures++; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

static last_heard_t list[LAST_HEARD_MAX];
static uint32_t next_serial;
static bool changed;

static void reset(void)
{
	memset(list, 0, sizeof list);
	next_serial = 0;
}

static last_heard_t dmr(uint32_t id, uint32_t tg, uint8_t ts)
{
	last_heard_t e;
	memset(&e, 0, sizeof e);
	e.mode = RADIO_MODE_DMR;
	e.id = id;
	e.dst = tg;
	e.ts = ts;
	e.code = 1;
	e.number = 1;
	e.rx_hz = 440000000u;
	return e;
}

static uint32_t note(const last_heard_t *e, uint32_t now)
{
	uint32_t s = last_heard_note(list, e, false, now, &next_serial, &changed);
	(void)last_heard_end(list, s, now);
	return s;
}

static void test_keys(void)
{
	reset();
	last_heard_t a = dmr(3112345, 91, 1), b;
	uint32_t s = note(&a, 1000);
	CHECK(s == 1 && last_heard_count(list) == 1);

	// the same caller and talkgroup on another channel, zone and color code: refreshed, and it points there
	b = a;
	b.number = 7; b.zone = 2; b.pos = 3; b.rx_hz = 441000000u; b.code = 4;
	CHECK(note(&b, 2000) == s && last_heard_count(list) == 1);
	CHECK(list[0].number == 7 && list[0].zone == 2 && list[0].pos == 3 && list[0].code == 4 && list[0].at_ms == 2000);

	b = a; b.dst = 310;
	CHECK(note(&b, 3000) != s);
	b = a; b.ts = 2;
	CHECK(note(&b, 3000) != s);
	b = a; b.flags = LAST_HEARD_PRIVATE;
	CHECK(note(&b, 3000) != s);
	b = a; b.id = 3112346;
	CHECK(note(&b, 3000) != s);
	b = a; b.mode = RADIO_MODE_P25;
	CHECK(note(&b, 3000) != s);
	CHECK(last_heard_count(list) == 6);

	// a timeslot is DMR's alone; an alias is not the caller
	last_heard_t p = b, q = b;
	q.ts = 2; q.code = 0x293;
	CHECK(last_heard_same(&p, &q));
	q = a;
	strcpy(q.call, "N0CALL");
	CHECK(last_heard_same(&a, &q));

	// YSF: callsign and DG-ID
	last_heard_t y;
	memset(&y, 0, sizeof y);
	y.mode = RADIO_MODE_YSF;
	strcpy(y.call, "N0CALL");
	y.code = 10;
	q = y; q.number = 9;
	CHECK(last_heard_same(&y, &q));
	q.code = 11;
	CHECK(!last_heard_same(&y, &q));
	q = y; strcpy(q.call, "N0CALM");
	CHECK(!last_heard_same(&y, &q));

	// M17: callsign and destination, not the CAN
	last_heard_t m = y;
	m.mode = RADIO_MODE_M17;
	strcpy(m.to, "@ALL");
	q = m; q.code = 3;
	CHECK(last_heard_same(&m, &q));
	strcpy(q.to, "#CLUB");
	CHECK(!last_heard_same(&m, &q));

	// FM: the channel, or the VFO and its frequency
	last_heard_t f;
	memset(&f, 0, sizeof f);
	f.mode = RADIO_MODE_FM;
	f.number = 5; f.rx_hz = 146520000u;
	q = f; q.rx_hz++; q.code = 1413;
	CHECK(last_heard_same(&f, &q));
	q.number = 6;
	CHECK(!last_heard_same(&f, &q));
	q = f; q.flags = LAST_HEARD_VFO;
	CHECK(!last_heard_same(&f, &q));
	p = q; p.number = 77;
	CHECK(last_heard_same(&p, &q));
	p.rx_hz += 5000;
	CHECK(!last_heard_same(&p, &q));
	p = q; p.flags |= LAST_HEARD_VFO_B;
	CHECK(!last_heard_same(&p, &q));
}

static void test_capacity(void)
{
	reset();
	for (uint32_t i = 1; i <= LAST_HEARD_MAX; i++) {
		last_heard_t e = dmr(i, 91, 1);
		CHECK(note(&e, i * 1000) == i);
	}
	CHECK(last_heard_count(list) == LAST_HEARD_MAX);
	CHECK(list[0].id == LAST_HEARD_MAX && list[LAST_HEARD_MAX - 1].id == 1);

	// refreshing the oldest of a full list drops nothing
	last_heard_t e = dmr(1, 91, 1);
	CHECK(note(&e, 50000) == 1);
	CHECK(last_heard_count(list) == LAST_HEARD_MAX);
	CHECK(list[0].id == 1 && list[1].id == LAST_HEARD_MAX && list[LAST_HEARD_MAX - 1].id == 2);

	// the 21st caller drops the oldest, whose serial is gone for good
	e = dmr(100, 91, 1);
	CHECK(note(&e, 51000) == LAST_HEARD_MAX + 1);
	CHECK(list[0].id == 100 && list[LAST_HEARD_MAX - 1].id == 3);
	CHECK(last_heard_find(list, 2) < 0);
	CHECK(last_heard_find(list, 1) == 1);
	CHECK(last_heard_find(list, 0) < 0);
}

static void test_call(void)
{
	reset();
	last_heard_t e = dmr(3112345, 91, 1);
	uint32_t s = last_heard_note(list, &e, false, 1000, &next_serial, &changed);
	CHECK(changed && (list[0].flags & LAST_HEARD_LIVE) != 0);
	CHECK(last_heard_age(&list[0], 9000) == 0);

	// nothing new: no change, however long the call lasts
	CHECK(last_heard_note(list, &e, true, 2000, &next_serial, &changed) == s && !changed);
	e.flags = LAST_HEARD_PLAYED;
	CHECK(last_heard_note(list, &e, true, 2000, &next_serial, &changed) == s && changed);
	strcpy(e.call, "N0CALL");
	CHECK(last_heard_note(list, &e, true, 3000, &next_serial, &changed) == s && changed);
	e.flags = 0;
	e.call[0] = '\0';
	CHECK(last_heard_note(list, &e, true, 3500, &next_serial, &changed) == s && !changed);	// both stay

	CHECK(last_heard_end(list, s, 5000));
	CHECK(!last_heard_end(list, s, 6000));
	CHECK(!last_heard_end(list, 99, 6000));
	CHECK(last_heard_age(&list[0], 7000) == 2000);

	// the next call of the same caller that isn't played: the mark is that call's
	(void)last_heard_note(list, &e, false, 8000, &next_serial, &changed);
	CHECK(changed && (list[0].flags & LAST_HEARD_PLAYED) == 0 && strcmp(list[0].call, "N0CALL") == 0);
}

static void test_age_and_serial(void)
{
	reset();
	last_heard_t e = dmr(1, 91, 1);
	uint32_t t0 = 0xFFFFFF00u;	// just before the clock wraps
	(void)note(&e, t0);
	CHECK(last_heard_age(&list[0], t0 + 0x200u) == 0x200u);
	CHECK(!last_heard_clamp(list, t0 + LAST_HEARD_AGE_MAX_MS));
	uint32_t now = t0;
	for (int week = 0; week < 20; week++) {		// far past the 49.7 days
		now += 7u * 24u * 3600u * 1000u;
		(void)last_heard_clamp(list, now);
	}
	CHECK(last_heard_age(&list[0], now) == LAST_HEARD_AGE_MAX_MS);

	next_serial = 0xFFFFFFFFu;
	e = dmr(2, 91, 1);
	CHECK(note(&e, now) == 1);	// never 0, the empty entry's
}

// A DMR call whose slot and color code come after its caller
static void test_late_slot(void)
{
	reset();
	last_heard_t known = dmr(3112345, 91, 2), other = dmr(3112346, 91, 1), late = known, o;
	strcpy(known.call, "N0CALL");
	uint32_t s = note(&known, 1000), s2 = note(&other, 2000);
	late.ts = 0;
	late.code = LAST_HEARD_NO_CODE;
	uint32_t live = last_heard_note(list, &late, false, 3000, &next_serial, &changed);
	CHECK(live != s && last_heard_count(list) == 3 && list[0].ts == 0 && list[0].code == LAST_HEARD_NO_CODE);

	o = late;
	CHECK(last_heard_continues(&list[0], &o) && o.ts == 0 && o.code == LAST_HEARD_NO_CODE);
	o.ts = 2; o.code = 7;
	CHECK(last_heard_continues(&list[0], &o) && o.ts == 2 && o.code == 7);
	uint32_t now_live = last_heard_note(list, &o, true, 3100, &next_serial, &changed);
	CHECK(changed && now_live == s && last_heard_count(list) == 2);		// the older entry, not a second one
	CHECK(list[0].serial == s && list[0].ts == 2 && list[0].code == 7 && strcmp(list[0].call, "N0CALL") == 0);
	CHECK((list[0].flags & LAST_HEARD_LIVE) != 0 && list[1].serial == s2 && list[2].serial == 0);

	// Not known for a moment: still the same call, and nothing is lost
	o = late;
	CHECK(last_heard_continues(&list[0], &o) && o.ts == 2 && o.code == 7);
	CHECK(last_heard_note(list, &o, true, 3200, &next_serial, &changed) == s && !changed);
	// Another slot, caller or frequency is another call, and o stays as it was
	o = late; o.ts = 1;
	CHECK(!last_heard_continues(&list[0], &o) && o.ts == 1 && o.code == LAST_HEARD_NO_CODE);
	o = late; o.id = 5;
	CHECK(!last_heard_continues(&list[0], &o) && o.ts == 0);
	o = late; o.rx_hz += 12500u;
	CHECK(!last_heard_continues(&list[0], &o) && o.ts == 0);
	// The list full, and no older entry of the key
	reset();
	for (uint32_t i = 0; i < LAST_HEARD_MAX - 1u; i++) {
		last_heard_t e = dmr(100u + i, 91, 1);
		(void)note(&e, 1000 + i);
	}
	live = last_heard_note(list, &late, false, 3000, &next_serial, &changed);
	o = late; o.ts = 1; o.code = 1;
	CHECK(last_heard_note(list, &o, true, 3100, &next_serial, &changed) == live && changed);
	CHECK(last_heard_count(list) == LAST_HEARD_MAX && list[0].ts == 1);
}

int main(void)
{
	test_keys();
	test_late_slot();
	test_capacity();
	test_call();
	test_age_and_serial();
	printf("# lastHeardTest: %d checks, %d failures\n", checks, failures);
	return failures != 0;
}
