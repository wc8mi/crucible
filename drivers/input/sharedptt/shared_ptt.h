// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 David Behnke
// PTT on a pin the programming cable's serial line shares (docs/spec/hardware-dm32.md 6.2). Every 0 bit the host sends
// pulls the pin low, so a pin read low while bytes are arriving is serial data, not a press. A real press holds the line
// low, which the UART sees as a break, never as a good byte. A low pin counts as pressed only once no good byte has
// arrived for SHARED_PTT_QUIET_MS, and it has read low (and not gated) for SHARED_PTT_HOLD_MS. The hold is time, not
// scans: a key scan that ran late catches up with scans back to back, and two of them in the same millisecond can land
// on the low bits of a host byte that starts a burst after a quiet gap, before the UART has reported it (seen during
// PPP, hardware-dm32.md 6.2). The hold also counts only quiet time: a held key grounds the line, so after its break and
// bounce the UART receives nothing more. Noise on the line (a square too slow for the UART's baud rate, in step with
// the key scan) reads low on scan after scan with flagged characters and no good byte, so each flagged character starts
// the hold over: noise never presses, and a bouncing key presses once its contact has settled (issue #877).
//
// The radio's own transmission can get into the cable (a coiled cable near the antenna): the line then reads low and
// the UART receives only flagged characters. A false press held a radio keyed for a minute with nothing touched.
// While the radio
// transmits, no new press starts on the line (one held when it keyed stays held). And a held press ends, keyed or
// not, at a good byte or at a flagged character after its own break and bounce: a finger on the key grounds the line,
// and a grounded line receives nothing. A good byte that ends a held press while the radio transmits is the radio's
// own RF as well. The press then counts as released until the pin reads high, so the radio neither keys again into its
// own RF nor reads the line as latched. A character therefore means the key is up and the line is picking up noise or
// data. After noise the pin counts as released until it reads high.
// RF that holds a released line steadily low, with no character, still reads as held: the TX time-out ends that.
//
// The line can also latch low: the radio starting to send while the host still sends clamps it until a power cycle, and
// a chip reset doesn't release it (docs/spec/gotchas.md 16.5). It reads just like a held key, but it starts differently:
// a key goes down on a line that has idled high, a latch at the end of the traffic. So a new press needs the pin to
// have idled high since start-up and to have read high since the last exchange (a good byte and a send of the radio's
// own, both after the last high read), and not to have gone low right after the radio's own serial send. A good byte
// alone doesn't count: a key's bounce as it closes can frame one (a short low pulse is a start bit followed by ones),
// and a hand mic can send one as its key goes down. Taken for a latch, such a press never keyed the radio and flashed
// the stuck LEDs 2 s later (hardware-db25d.md 3.3). A line that stays low that way is stuck (shared_ptt_stuck): no
// press, until the pin reads high. A key held from power-on reads the same way, and counts once it has been released.
//
// Idled high since start-up is the arm of drivers/input/plugptt (PLUG_PTT_ARM_MS high, after PLUG_PTT_SETTLE_MS): the
// line is often on a connector, and with a cable or a mic in it can read high while the pads and what is plugged in
// come up, then rest low. A press is a fall from idle high, never a level found at start-up (docs/spec/gotchas.md
// 16.3).
//
// A wired hand mic's speaker and its PTT line share a ground, so the radio's own sound (the start tone, a refusal, the
// sidetone) puts characters on the line and reads it high for 100 ms and more with the key held. Judged as above, the
// start tone ended the press that asked for it, and the radio never keyed (RadioFoundry issue 1764). So while the board
// says the radio's own sound plays (shared_ptt_line_t.sound), and SHARED_PTT_SOUND_TAIL_MS after, a press already
// reported stays, for at most SHARED_PTT_SOUND_MAX_MS since the key was last read. The gate can't tell then whether the
// key is still held: it says so (shared_ptt_unsure), and the radio doesn't key until the line reads low and quiet
// again. A key let go in that time is found when the sound ends and sends nothing. A line that doesn't hear the sound
// (the radio's own PTT key, another accessory) still releases during it. The sound never starts a press, and received
// audio isn't the radio's own sound: it can last for minutes.
#ifndef SHARED_PTT_H
#define SHARED_PTT_H

#include <stdbool.h>
#include <stdint.h>

#include "input/plugptt/plug_ptt.h"

// Longer than the gap between the debug link's requests while a host polls, short against a press
#define SHARED_PTT_QUIET_MS	50u
// Longer than a host byte (87 us at 115200) plus a late scan's catch-up, short against a press
#define SHARED_PTT_HOLD_MS	20u
// For this long after a press is reported, flagged characters still count as its own (the break and the key's bounce)
#define SHARED_PTT_SETTLE_MS	50u
// A low read this soon after the radio's own serial send may be the clamp: longer than a key scan plus the clamp's few ms
#define SHARED_PTT_TX_GUARD_MS	20u
// The radio's own sound counts as on the line for this long after it ends: the speaker's queue and the line settle.
// Measured on a hand mic, the line read low on the first scan after the sound (RadioFoundry pull request 1937)
#define SHARED_PTT_SOUND_TAIL_MS	100u
// A press the sound hides (no quiet low read) is given up after this long. Longer than the longest start tone (900 ms)
#define SHARED_PTT_SOUND_MAX_MS		1500u
// A press with this many characters from the sound is on a line that hears it: its high reads say nothing about the key
#define SHARED_PTT_SOUND_CHARS		4u
// On a line that hasn't heard the sound, the key is up once the pin has read high this long with no character
#define SHARED_PTT_SOUND_UP_MS		30u
// A release found after the sound hid the key stays unsure this long: the key scan's debounce and the way to the core
#define SHARED_PTT_REPORT_MS		50u
// Low this long without being able to count as a press: the line is stuck. Longer than a key held across a power-on
#define SHARED_PTT_STUCK_MS	2000u

// What the serial line has received, and whether the radio transmits, as of the scan
typedef struct {
	bool rx_seen;		// a good byte has ever arrived
	uint32_t rx_ms;		// when the last one did (the same millisecond clock as now_ms, wrapping)
	uint32_t flagged;	// characters the UART flagged (break, framing, parity, overrun), a running count
	bool keyed;		// the radio is transmitting
	bool tx_seen;		// the radio has sent on the line
	uint32_t tx_ms;		// when it last did (same clock): now while a send is under way
	bool sound;		// the speaker plays the radio's own sound (a beep, a sidetone), not received audio
} shared_ptt_line_t;

enum { SHARED_PTT_SURE, SHARED_PTT_HIDDEN, SHARED_PTT_RELEASED };	// shared_ptt_t.unsure
enum { SHARED_PTT_UP, SHARED_PTT_LOW, SHARED_PTT_PRESSED, SHARED_PTT_NOISE };

typedef struct {
	plug_ptt_t arm;		// armed: the pin has idled high since start-up
	uint32_t ignored;	// scans with the pin low inside the quiet time, while the radio transmitted, or with a flagged
				// character during the hold (diagnostics)
	uint32_t low_ms;	// LOW: when the pin was first read low outside the quiet time, or the last flagged character
				// since; PRESSED: when it was reported
	uint32_t high_rx_ms;	// the line's rx_ms at the last scan that read the pin high
	uint32_t high_tx_ms;	// the line's tx_ms at the same scan
	uint32_t stuck_ms;	// when the pin was first read low unable to count as a press (stuck_timing)
	uint16_t flagged;	// the line's flagged count (its low half) as of low_ms in LOW; at the press, moved on while it
				// settles
	uint8_t state;		// UP; LOW (held, not yet SHARED_PTT_HOLD_MS); PRESSED; NOISE (a held press ended by noise:
				// released until the pin reads high)
	uint8_t noise_releases;	// held presses ended by a flagged character, up to 255 (diagnostics)
	bool high_rx_seen;	// the line's rx_seen at the last scan that read the pin high
	bool high_tx_seen;	// the line's tx_seen at the same scan
	bool after_send;	// went low right after the radio's own serial send: no press until it reads high
	bool stuck_timing;	// stuck_ms is running
	bool sound_seen;	// sound_ms counts
	bool quiet_high;	// high_ms is running
	uint8_t sound_chars;	// characters the sound has put on the line during this press, up to 255
	volatile uint8_t unsure;	// SHARED_PTT_SURE, _HIDDEN, _RELEASED: another task reads it (shared_ptt_unsure)
	uint32_t sound_ms;	// the last scan with the radio's own sound
	uint32_t proven_ms;	// PRESSED: the last scan that read the pin low with nothing on the line
	uint32_t high_ms;	// PRESSED, during the sound: when the pin was first read high with no character since
	uint32_t release_ms;	// SHARED_PTT_RELEASED: when the release was found
} shared_ptt_t;

// pin_low: the PTT pin as read now
bool shared_ptt_pressed(shared_ptt_t *s, bool pin_low, const shared_ptt_line_t *line, uint32_t now_ms);
// The last scan reported a press it couldn't confirm because of the radio's own sound, or has just found such a press
// released: don't key on it now (hal_input_t.ptt_unsure). Any task
bool shared_ptt_unsure(const shared_ptt_t *s);
// The line has stayed low for SHARED_PTT_STUCK_MS without being able to count as a press, as of the last scan
bool shared_ptt_stuck(const shared_ptt_t *s, uint32_t now_ms);

#endif
