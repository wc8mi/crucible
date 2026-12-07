// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// The standard sounds of the talk permit and the call end (docs/spec/radio-features.md 4.3): the one table both the
// fixed beeps (beep.c) and a signaling tone chain with no step (sigtone.c sig_chain) play. The Codeplug Editor reads
// the same steps from site/static/js/codeplug/sigdefaults.js, which tools/sig_defaults.py writes from this file (CI
// checks it with --check): change a step here and run the tool, never the JS by hand.
//
// One {Hz, ms} step a line inside each list (0 Hz = a pause), at most SIG_STEPS steps, each length a multiple of
// SIG_MS_UNIT and each frequency of SIG_HZ_UNIT, so a chain can hold them as they are (sigToneTest checks it).
#ifndef RADIO_SIG_DEFAULTS_H
#define RADIO_SIG_DEFAULTS_H

// The owner's pick from a commercial radio's alert tone page (2026-12-03). The talk permit: four quick notes after a
// pause (200 ms)
#define SIG_DEFAULT_PERMIT \
	{ 0, 40 }, \
	{ 1570, 40 }, \
	{ 1050, 40 }, \
	{ 1570, 40 }, \
	{ 1320, 40 }

// The call end: a low note, then a higher one (150 ms). Also a transmission's end tone when its chain has no step
#define SIG_DEFAULT_CALL_END \
	{ 640, 100 }, \
	{ 950, 50 }

#endif
