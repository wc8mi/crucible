// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 David Behnke
// DM-32UV debug link view keys (the `board` section, docs/spec/debuglink.md 3.7; key list in
// docs/spec/hardware-dm32.md 9): what a HIL test needs to see of the speaker path, the receiver, and the FM squelch
// value's inputs (hardware-dm32.md 8.4), so a bench session compares them without a debugger
#include "config.h"
#if CONFIG_DEBUGLINK	// the whole file
#include "dm32.h"
#include <pins.h>
#include "debuglink/dl_fmt.h"

bool dm32_view_line(uint8_t i, char *buf, uint8_t len)
{
#if CONFIG_P25 && CONFIG_AIR && defined(BOARD_FD6818_B_C4FM_BW)
	// First, so the lines that end the list early (the FM squelch's, below) cannot hide it: the 0x43 word a P25
	// Phase 1 receive selects, which a HIL test reads to know that this firmware has the filter (hardware-dm36.md 8.6)
	if (i == 0) {
		dl_fmt(buf, len, "p25_rx_word=0x%04x", (unsigned)BOARD_FD6818_B_C4FM_BW);
		return true;
	}
	i--;
#endif
	switch (i) {
	case 0:		// who keeps the speaker amplifier on (dm32_amp_users): 0 while nothing plays
		dl_fmt(buf, len, "amp_users=0x%02x", (unsigned)dm32_amp_users());
		return true;
	case 1: {	// the FD6818's receive gain word in force (0x13, hardware-dm32.md 8.4), read from the chip
		uint32_t v = 0;
		if (!dm32_chip_reg(0, 0, 0x13, &v, false)) {
			return false;
		}
		dl_fmt(buf, len, "rx_gain=0x%04x", (unsigned)v);
		return true;
	}
	case 2: {	// FD6818 0x65 bits 7:0 at the last status poll
		dm32_fm_sql_view_t v;
		dm32_fm_sql_view(&v);
		dl_fmt(buf, len, "fd_noise_raw=%u", (unsigned)v.noise_raw);
		return true;
	}
	case 3: {	// 1: FM reports fd6818_fm_sql_noise (BOARD_FD6818_FM_SQL_RSSI), 0: fd6818_noise_dev
		dm32_fm_sql_view_t v;
		dm32_fm_sql_view(&v);
		dl_fmt(buf, len, "fm_sql=%u", v.on ? 1u : 0u);
		return true;
	}
	case 4:		// the learned floors, dBm (none: the band has had no idle poll, the start value is in force)
	case 5: {
		dm32_fm_sql_view_t v;
		dm32_fm_sql_view(&v);
		if (!v.on) {
			return false;
		}
		uint8_t b = (uint8_t)(i - 4u);
		if (v.learned[b]) {
			dl_fmt(buf, len, "fm_sql_floor_%s=%d", b ? "uhf" : "vhf", (int)v.floor_dbm[b]);
		} else {
			dl_fmt(buf, len, "fm_sql_floor_%s=none", b ? "uhf" : "vhf");
		}
		return true;
	}
	case 6: {	// the RSSI credit the last FM poll took off the value, dB
		dm32_fm_sql_view_t v;
		dm32_fm_sql_view(&v);
		if (!v.on) {
			return false;
		}
		dl_fmt(buf, len, "fm_sql_credit=%u", (unsigned)v.credit);
		return true;
	}
	default:
		return false;
	}
}

#endif
