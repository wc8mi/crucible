// SPDX-License-Identifier: MIT AND GPL-3.0-or-later
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 David Behnke
// How the STM32F4 stub hands a reply to the host: 64-byte packets, each one the host must take within
// F4STUB_IN_WAIT_MS. Shared by the USB driver (f4stub_usb.c) and the host simulator (tests/host/f4stubSim.c), so the
// SIL checks run the same rule. The packet loop is f4stub_usb.c's usb_write (MIT); the wait and the drop are
// Crucible's (GPL). docs/spec/stub-stm32f4.md 4.
#ifndef F4STUB_TX_H
#define F4STUB_TX_H

#include <stdbool.h>
#include <stdint.h>

#define F4STUB_IN_PACKET	64u	// the bulk IN endpoint's packet size

// How long one packet may wait for the host to take it. A host can pause in the middle of a reply: macOS with Chrome
// stopped taking packets for more than a second after 2-3 KB of a 4 KB record (2026-11-30), and the 1 s of stub
// versions 5 and older then cut the record short. The IWDG allows 22 s at least, and every wait feeds it
#define F4STUB_IN_WAIT_MS	10000u

// One packet of at most F4STUB_IN_PACKET bytes (n = 0: a zero-length packet); false when the host did not take it in time
typedef bool (*f4stub_packet_fn)(const uint8_t *data, uint32_t n);

// buf as packets, then a zero-length one if it ends on a full packet, so a host reading bigger blocks sees the end.
// A packet the host did not take ends this reply and every later one at once (*dead), until the host sends again
// (the caller clears *dead): a gone host costs one wait, not one per packet of every record still to come.
// escape (STUB_OP_ESCAPE, version 7): 0xFE and 0xFF go as 0xFE 0x00 and 0xFE 0x01, so no 0xFF reaches the wire. Chrome
// on macOS opens the port with PARMRK, its tty then queues each 0xFF twice, and past 1,020 queued slots the driver
// overfills it and drops bytes; without 0xFF its backpressure is exact (docs/spec/stub-stm32f4.md 4). The zero-length
// packet follows the escaped length
static inline bool f4stub_tx(bool *dead, f4stub_packet_fn packet, const uint8_t *buf, uint32_t n, bool escape)
{
	if (*dead) {
		return false;
	}
	uint8_t pkt[F4STUB_IN_PACKET];
	uint32_t k = 0;
	const uint8_t *end = buf + n;
	int esc = 0;	// 1: the byte at buf still owes its escaped value
	while (buf < end) {
		uint8_t b = *buf;
		if (esc) {
			b &= 1u;
			esc = 0;
			buf++;
		} else if (escape && b >= 0xFEu) {
			b = 0xFEu;
			esc = 1;
		} else {
			buf++;
		}
		pkt[k++] = b;
		if (k == F4STUB_IN_PACKET) {
			if (!packet(pkt, k)) {
				goto gone;
			}
			k = 0;
		}
	}
	if ((k > 0 || n > 0) && !packet(pkt, k)) {	// the last part, or a zero-length packet after a full one
		goto gone;
	}
	return true;
gone:
	*dead = true;
	return false;
}

#endif
