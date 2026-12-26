// SPDX-License-Identifier: MIT AND GPL-3.0-or-later
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 Henri Lavikainen OH6HL (changes)
// Copyright (c) 2026 David Behnke
// The simplex DMR hotspot engine: between the MMDVM host's 33-byte DMR frames and the DMR modem (hal_dmr_modem.h).
//
//   host -> RF   DMR_DATA2 frames are typed from the burst itself (docs/spec/gotchas.md 8.2), voice is buffered and
//                sent as one transmission per call, ended by the host's terminator (8.1); a new call waits behind the
//                old one and keys again with its own headers (8.3); data goes out as whole lists (hotspotData.c).
//   RF -> host   every header, late entry with a header made from the embedded LC, silence fill for missed bursts,
//                one terminator, DMR_LOST 500 ms after the last burst (8.5, hotspotUplink.c).
//
// While the hotspot runs it owns the modem: the radio core has stopped its DMR call stack and handed the modem over
// (hotspot_radio_ops_t.enter). No RTOS and no board globals here, so it runs in the host tests; the host link task
// calls everything except hotspot_modem_event(), which the modem driver calls from its own task.
#ifndef RFOUNDRY_HOTSPOT_H
#define RFOUNDRY_HOTSPOT_H

#include "config.h"	// CONFIG_HOTSPOT_AIR is derived there
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include "hal_dmr_modem.h"
#include "hotspot/hotspotData.h"

// ---- What the radio core implements for the hotspot (registered with hotspot_set_radio) ----
//
// Every op is called from the host link task, between MMDVM frames: none may block. GET_STATUS must be answered
// within tens of milliseconds and a host resets the modem after 2 s without a status reply
// (docs/spec/mmdvm-protocol.md 2.4, 3.4), so an op that has slow work to do posts it to the radio core and returns.
typedef struct {
	// Leave normal operation for the hotspot: stop FM and the DMR call stack, release the DMR modem (no events to
	// the call stack any more), put the RF side in DMR mode and receive on rx_hz (0 = stay on the current
	// frequency until set_freq). True only once the modem is handed over and may be started now.
	// MUST NOT BLOCK: if the handover takes time, post the request to the radio core and return false; false also
	// when the radio can't now (no DMR, transmitting, in a menu that owns the radio ...). The engine calls it again
	// at most once per HOTSPOT_ENTER_RETRY_MS while the host keeps talking, and answers the host meanwhile (the
	// status shows no space until the hotspot runs). Calling it again while a request is pending must be harmless
	bool (*enter)(uint32_t rx_hz);
	// Optional: the radio is in hotspot mode now. An enter that returned false because its request was still being
	// handled (a radio whose retune waits for its synthesizer) has finished since: the engine tries again at once,
	// instead of HOTSPOT_ENTER_RETRY_MS after the last try (a host's first commands, such as SEND_CWID, find it running)
	bool (*active)(void);
	// Tune for the hotspot: receive on rx_hz, transmit on tx_hz (simplex: equal). Called with the modem idle.
	// Hotspot frequencies may lie outside the amateur bands (docs/spec/gotchas.md 8.7): only the board's band
	// limits apply. False if out of range (the host gets a NAK). A few register writes; must not block for long
	bool (*set_freq)(uint32_t rx_hz, uint32_t tx_hz);
	// Transmit power from the MMDVM RF level: 0-254 map to a board power step, 255 keeps the radio's own power
	void (*set_power)(uint8_t rf_level);
	// Back to normal operation; the modem is stopped already and the call stack gets it back (may be posted)
	void (*leave)(void);
	// Optional: a carrier on the channel (receiver noise / RSSI as the squelch sees it), for the host's
	// listen-before-talk (GET_STATUS carrier detect, docs/spec/gotchas.md 8.6). Called only while not transmitting
	bool (*carrier)(void);
	// Optional: the hotspot state changed (for the UI's hotspot screen); called from the host link task
	void (*changed)(void);
	// Optional: the received signal strength now in dBm (0 = unknown), a cached reading. Used for the RSSI bytes
	// after an uplink burst when the modem's burst has no rssi_dbm of its own (docs/spec/mmdvm-protocol.md 2.8, 5.4)
	int16_t (*rssi_dbm)(void);
	// Optional: SEND_CWID. Start sending the callsign in Morse on FM (about 20 wpm), then restore the DMR setup fully
	// (docs/spec/gotchas.md 8.13). Non-blocking: start it and return; false if it can't. Without it (or when it
	// returns false) the hotspot still ACKs the request, so the host's CW ID schedule doesn't fail, and counts it
	// in hotspot_stats_t.cwid_unsent: no ID goes out (see SEND_CWID in mmdvm.h)
	bool (*cw_id)(const char *callsign, uint8_t len);
	// Optional, with cw_id: true while the CW ID is keyed (the GET_STATUS TX flag stays set meanwhile)
	bool (*cw_busy)(void);
	// Optional, with cw_id: cut the ID short (non-blocking). cw_busy turns false once the DMR setup is fully back.
	// False if the request could not be handed over (ask again)
	bool (*cw_abort)(void);
	// Optional: when a host's call came, as the radio core counts it (radio_press_mark): 0 while TX inhibit is on,
	// another number after it. Any task, never waits. A call starts only while its number is still the current one
	uint32_t (*press_mark)(void);
} hotspot_radio_ops_t;

#define HOTSPOT_ENTER_RETRY_MS	1000	// enter() refused: tried again at most this often

void hotspot_set_radio(const hotspot_radio_ops_t *ops);

// ---- Engine ----

// Frame output to the host: MMDVM command (DMR_DATA2, DMR_LOST2) and payload; mmdvm.c frames and sends it
typedef void (*hotspot_send_fn)(uint8_t command, const uint8_t *payload, uint8_t len);

void hotspot_init(const hal_dmr_modem_t *modem, hotspot_send_fn send);

// Take the modem (radio ops enter + modem start). False if the radio or the modem refused, or if the last refused
// attempt was less than HOTSPOT_ENTER_RETRY_MS ago (then nothing is called)
bool hotspot_start(uint32_t now_ms);
// Give the modem back to the radio core
void hotspot_stop(void);
bool hotspot_running(void);

// SET_CONFIG: color code, simplex flag (MMDVMHost Duplex=0) and the TX delay (ms)
void hotspot_config(uint8_t cc, bool simplex, uint16_t tx_delay_ms);
// SET_FREQ: drops anything in flight (the host should wait for idle first, docs/spec/gotchas.md 8.6); an uplink call
// that was open gets its DMR_LOST2 first, and nothing heard before the retune goes up after it. False: refused
bool hotspot_set_freq(uint32_t rx_hz, uint32_t tx_hz, uint8_t rf_level);
// SET_MODE idle: end the call on air with its terminator, drop everything queued behind it
void hotspot_net_idle(void);
// Pass what is heard up to the host (true), or keep receiving without passing it up (false: POCSAG state)
void hotspot_set_uplink(bool on);
// SEND_CWID accepted (the caller checked the state and ACKed): hand it to the radio's cw_id. True if it is sent
bool hotspot_cwid(const uint8_t *callsign, uint8_t len);
// The CW ID is keyed or still to be keyed (the radio's cw_busy): from hotspot_cwid until the DMR set-up is back
bool hotspot_cw_busy(void);
// Cut the CW ID short (the radio's cw_abort): hotspot_cw_busy turns false once the DMR set-up is back. False if the
// radio couldn't take the request now (or has no cw_abort): ask again
bool hotspot_cw_abort(void);

// A DMR_DATA2 frame from the host (control byte, 33 bytes). 0 if taken, else the MMDVM NAK reason
uint8_t hotspot_net_frame(uint8_t control, const uint8_t *frame, uint32_t now_ms);
// DMR_ABORT: drop what the host sent that is not on air yet, and stop transmitting
void hotspot_net_abort(void);

// The modem driver's event callback (dmr_event_cb_t); copies the event into a small queue for hotspot_poll()
void hotspot_modem_event(const dmr_event_t *ev, void *ctx);

// Run often (every few ms) from the host link task: modem events, the TX feed, data lists, uplink timers
void hotspot_poll(uint32_t now_ms);

// ---- Another mode on the same modem (the SFR, core/hotspot/hotspotSfr.c) ----
// While active() it gets the modem's events, the host's DMR frames for either slot and DMR_ABORT, and the simplex
// engine above stays idle. poll() runs on every hotspot_poll(), active or not (it decides when to become active)
struct hotspot_view;
typedef struct {
	bool (*active)(void);
	void (*poll)(uint32_t now_ms);
	void (*event)(uint8_t kind, const dmr_burst_t *burst, uint32_t now_ms);
	uint8_t (*net_frame)(uint8_t command, uint8_t control, const uint8_t *frame, uint32_t now_ms);	// 0 or NAK
	void (*net_abort)(void);
	bool (*transmitting)(void);
	void (*stopped)(void);		// the modem is being given back, or retuned: drop everything, inactive
#if CONFIG_HOTSPOT_AIR
	// Optional (the raw air modes): its own fields of the screen's view while it holds the radio (receiving, its last
	// call); true when the call shown changed. Called from hotspot_poll()
	bool (*view)(struct hotspot_view *v);
#endif
#if CONFIG_HOTSPOT_SPLIT
	// Optional: event() with the event's arg (DMR_EV_BURST_RX: the slot counter it was heard in), called instead
	void (*event_arg)(uint8_t kind, const dmr_burst_t *burst, uint32_t arg, uint32_t now_ms);
#endif
	// Optional: keyed on the air now, for the transmit guard's duty bucket below (a split TX half) and hotspot_on_air
	bool (*on_air)(void);
	// Optional: hotspot_tx_mark of its transmission
	uint32_t (*tx_mark)(void);
} hotspot_alt_t;
void hotspot_set_alt(const hotspot_alt_t *alt);

// ---- TX inhibit: a call the host sent before or under it doesn't start after it ----
uint32_t hotspot_press_mark(void);	// the radio's press_mark now; 1 without that op
// The mark as the driver reported the modem event being handled (alt event, event_arg): it waited in a queue since
uint32_t hotspot_event_mark(void);
// The mark of the transmission going out: the one that was current as it started. Radio task
uint32_t hotspot_tx_mark(void);
// Another mode is on the air (hotspot_alt_t.on_air); the DMR modem's is_transmitting doesn't cover all of them
bool hotspot_on_air(void);

// The call a stream of host frames belongs to: it goes on until its end frame, the header of another call or
// HOTSPOT_CALL_GAP_MS without a frame, and counts from its first frame. Frames of a call from before go nowhere, not
// even as a late entry. A host may repeat a call's header: the same one less than HOTSPOT_HEADER_GAP_MS after the last
// frame is still that call, unless the host has aborted it
#define HOTSPOT_CALL_GAP_MS	1000u
#define HOTSPOT_HEADER_GAP_MS	180u
typedef struct {
	uint32_t mark, last_ms;
	uint32_t header;		// its header's id, 0 before one
	bool open;
	bool aborted;
} hotspot_call_t;
// A header's id for hotspot_call_frame: never 0, the same for the same bytes
uint32_t hotspot_header_id(const uint8_t *p, uint8_t len);
// One more frame, which came at `mark` (header: its hotspot_header_id when it opens a call, else 0): returns its call's
// mark
uint32_t hotspot_call_frame(hotspot_call_t *c, uint32_t mark, uint32_t header, bool end, uint32_t now_ms);
// The host's abort, or a retune: the next header begins another call, whatever it says and however soon it comes. Frames
// without one are still the rest of the aborted call: it is no longer on the air, so they count for nothing (0) once
// TX inhibit has been on since it began
void hotspot_call_abort(hotspot_call_t *c);

// The same for a stream of DMR bursts: a voice call, and packet data, whose lists have no end frame (hotspotData.h tells
// where the next one begins). Apart, so a CSBK between a call's bursts leaves the call as it is
typedef struct {
	hotspot_call_t voice, data;
	hotspotDataTrack_t track;
} hotspot_dmr_call_t;
// kind: DMR_BURST_xxx; payload: a header's or data burst's info bytes
uint32_t hotspot_dmr_call_frame(hotspot_dmr_call_t *c, uint32_t mark, uint8_t kind, const uint8_t *payload,
				uint32_t now_ms);
void hotspot_dmr_call_abort(hotspot_dmr_call_t *c);	// the call and the data list
#if CONFIG_HOTSPOT_SPLIT
// A second other mode ahead of the first (the split duplex roles, core/hotspot/hotspotSplit.c): while it is active it
// gets everything above, and the first is stopped and not polled
void hotspot_set_alt_priority(const hotspot_alt_t *alt);
// A cap on SET_FREQ's RF level (the split duplex TX half's power cap); 0 or 255: none. The guard's cap below
// still applies
void hotspot_set_power_cap(uint8_t cap);
#endif
#if CONFIG_HOTSPOT_SPLIT || CONFIG_HOTSPOT_AIR
// The second RSSI byte after an uplink burst (the AT1846S raw scale, docs/spec/mmdvm-protocol.md 5.4); false: unknown
bool hotspot_rssi_byte(int16_t rssi_dbm, uint8_t *raw);
#endif
#if CONFIG_HOTSPOT_AIR
// The raw air modes (core/hotspot/hotspotAir.c), ahead of the others: they run on the air interface instead of the modem.
// While it holds the radio (hotspot_dmr_release to hotspot_dmr_resume, or hotspot_stop) it is the other mode above:
// it gets the host's DMR frames (to refuse), DMR_ABORT and SET_MODE idle, and gives the TX flag. Its poll() runs on
// every hotspot_poll(), holding or not (it decides when to take the radio). stopped(): the hotspot stops or retunes;
// its air session closes (and opens again after a retune while it still holds the radio)
void hotspot_set_alt_air(const hotspot_alt_t *alt);
// A raw air mode takes the radio: the simplex engine drops what it has (an uplink call gets its DMR_LOST2), the SFR
// and the DMR modem stop. Returns the engine's data list memory (HOTSPOT_DMR_LEND_BYTES, aligned for any type), the
// mode's until it gives the radio back; the same memory when it holds the radio already. NULL when the hotspot
// doesn't run or DMR traffic is still going out (asked again later)
void *hotspot_dmr_release(void);
// ... and gives it back: the DMR modem started again as hotspot_start starts it (refused: still held, asked again on
// the mode's next poll)
void hotspot_dmr_resume(void);
bool hotspot_dmr_held(void);
// The data list: DMR_DATA_MAX_BURSTS bursts of 27 bytes; with YSF's 120-byte frames built in (an 8-frame ring and
// the frame buffers), up to 192 bytes more, which the list's memory grows by
#if CONFIG_HOTSPOT_YSF
#define HOTSPOT_DMR_LEND_BYTES	1920
#else
#define HOTSPOT_DMR_LEND_BYTES	1728
#endif
#endif

// ---- The transmit guard (docs/spec/mmdvm-protocol.md 2.15) ----
// A radio made for push-to-talk heats up as a hotspot or repeater. The simplex engine, the SFR and the raw air modes
// are held to the same limits (a split duplex TX half times its own key-up and caps its own level, split-duplex.md 5.6,
// but its air time fills the same duty bucket, and it unkeys and keys nothing in a cool-down): SET_FREQ's RF level
// capped at power_cap; one key-up at most max_key_s long; and a duty budget, a bucket
// that fills while keyed and drains at duty_pct of the time, as big as duty_window_s of continuous transmission less
// what drains in that time. Either limit starts a cool-down: at least cooldown_s and until the bucket is half empty,
// with nothing keyed, host frames NAKed, no space, and no SFR repeat. The key-up defaults are the split guard's; a
// board may give its own (board_t.hotspot_*), from a test on a dummy load
#define HOTSPOT_GUARD_POWER_CAP		64	// about 25 %: the second step on most boards
#define HOTSPOT_GUARD_MAX_KEY_S		180
#define HOTSPOT_GUARD_COOLDOWN_S	20
#define HOTSPOT_GUARD_DUTY_PCT		50	// 100: no duty limit
#define HOTSPOT_GUARD_DUTY_WINDOW_S	600	// at most 3600
// 0 in any argument: its default. Set after hotspot_init()
void hotspot_set_guard(uint8_t power_cap, uint16_t max_key_s, uint8_t cooldown_s, uint8_t duty_pct,
		       uint16_t duty_window_s);
// The cool-down now: nothing of the hotspot may key up (the SFR, the raw air modes and a split TX half ask it)
bool hotspot_guard_cooling(void);

bool hotspot_alt_active(void);
// The SFR mode (the other mode, not a split role) repeats right now. Read from its state each call, safe from an
// interrupt (the board asks it as it keys each burst: hal_radio_t.dmr_direct_query)
bool hotspot_sfr_repeating(void);
// A DMR_DATA1 / DMR_DATA2 frame while the other mode is active: 0 if taken, else the MMDVM NAK reason
uint8_t hotspot_alt_net_frame(uint8_t command, uint8_t control, const uint8_t *frame, uint32_t now_ms);
// The simplex engine drops what it has (a call going up gets its DMR_LOST2), before the other mode takes over
void hotspot_alt_takeover(void);
const hal_dmr_modem_t *hotspot_modem(void);
uint8_t hotspot_color_code(void);
// A host frame for the other mode: the control byte it should have had (hotspotNetFrameControl) and the voice bits
uint8_t hotspot_frame_control(uint8_t control, const uint8_t *frame);
void hotspot_frame_voice(const uint8_t *frame, uint8_t *voice);	// 27 bytes of AMBE from a 33-byte frame
// Bursts up to the host with the given command (DMR_DATA1 / DMR_DATA2), as the simplex uplink frames them: voice
// with the EMB of its position and the embedded LC of call_lc in B-E, headers and terminators from their LC, data
// from its info bits (checksum included). rssi_dbm 0: unknown / made by us (no RSSI bytes)
void hotspot_up_voice(uint8_t command, const uint8_t *ambe, uint8_t index, const uint8_t *call_lc, int16_t rssi_dbm);
void hotspot_up_lc(uint8_t command, uint8_t data_type, const uint8_t *lc, int16_t rssi_dbm);
void hotspot_up_data(uint8_t command, uint8_t data_type, const uint8_t *info, uint8_t len, int16_t rssi_dbm);
void hotspot_up_lost(uint8_t command);	// DMR_LOST1 / DMR_LOST2

// ---- Status for GET_STATUS ----
uint8_t hotspot_space(void);		// DMR frames the host may still send (the smaller of voice buffer and data list,
					// less a margin for frames already on their way, docs/spec/mmdvm-protocol.md 2.4)
bool hotspot_transmitting(void);	// from buffering until the last burst is on air, data queued and CW ID included
bool hotspot_carrier(void);		// a call or data is being heard
bool hotspot_rx_overflow(void);		// sticky until read: an RF burst was lost (event queue full)
bool hotspot_tx_overflow(void);		// sticky until read: a host frame was refused for lack of space

// ---- For the UI's hotspot screen (a snapshot; fields may be a poll apart) ----
#define HOTSPOT_AIR_CALL_LEN	10	// a call sign as text on the screen (M17: M17_CALL_TEXT, core/m17/m17.h)
typedef struct hotspot_view {
	bool running;
	bool transmitting;	// sending what the host sent
	bool receiving;		// a call or data heard on RF is going up
	uint32_t rx_hz, tx_hz;
	uint8_t cc;
	uint32_t src, dst;	// the last call's IDs (either direction), 0 = none yet
	bool group;		// that call was a group call
	bool from_net;		// that call came from the host
	bool cooling;		// the transmit guard's cool-down: nothing keys up
	uint8_t duty_fill;	// its duty bucket, 0-100 % full (100 starts a cool-down)
#if CONFIG_HOTSPOT_AIR
	// While a raw air mode holds the radio (hotspotAir.c) the screen shows its name and these instead of cc and the
	// DMR call. The mode fills in its last call (hotspot_air_mode_t.view)
	bool air;
	const char *air_name;	// the mode word ("M17")
	bool air_call;		// a call was noted since boot, either direction
	bool air_from_net;	// that call came from the host
	bool air_group;		// its destination is a group (NXDN), shown as DMR's talkgroup is
	const char *air_code_name;	// the name of the call's code ("CAN"), NULL for none
	uint8_t air_code;	// its value (M17: the channel access number from the LSF's TYPE)
	// Its call signs ("" for one not spelled), rewritten once per call: the last byte is never written, so even a
	// copy taken mid-write ends in a NUL
	char air_src[HOTSPOT_AIR_CALL_LEN], air_dst[HOTSPOT_AIR_CALL_LEN];
#endif
} hotspot_view_t;
void hotspot_get_view(hotspot_view_t *v);

// ---- Counters, for tests and a diagnostics page ----
typedef struct {
	uint32_t net_frames, net_dropped, net_calls, rf_bursts, rf_frames_up, rf_lost, events_dropped;
	uint32_t tx_rejected;
	uint32_t cwid_requests, cwid_unsent;	// SEND_CWID accepted; of those, not keyed (no cw_id op, or it refused)
	uint32_t enter_attempts;		// hotspot_start() calls that asked the radio (all sessions since boot)
	uint32_t starts, stops;			// the modem taken / given back (sessions since boot)
	uint32_t guard_trips;			// key-ups the transmit guard cut off at max_key_s
	uint32_t guard_duty_trips;		// ... and those cut off by the duty budget
} hotspot_stats_t;
void hotspot_get_stats(hotspot_stats_t *s);

#endif
