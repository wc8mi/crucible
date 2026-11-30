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
// (the caller clears *dead): a gone host costs one wait, not one per packet of every record still to come
static inline bool f4stub_tx(bool *dead, f4stub_packet_fn packet, const uint8_t *buf, uint32_t n)
{
	if (*dead) {
		return false;
	}
	for (uint32_t off = 0; off < n; off += F4STUB_IN_PACKET) {
		if (!packet(buf + off, n - off < F4STUB_IN_PACKET ? n - off : F4STUB_IN_PACKET)) {
			*dead = true;
			return false;
		}
	}
	if (n > 0 && n % F4STUB_IN_PACKET == 0 && !packet(NULL, 0)) {
		*dead = true;
		return false;
	}
	return true;
}

#endif
