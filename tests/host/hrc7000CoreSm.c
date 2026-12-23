// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// The production radio core, compiled in this file so hrc7000CoreTest can reach what the core keeps static: the key-up
// decision of the roaming probe, the scheduler's side of it.
#include "../../core/radio/radio_sm.c"

void hrc7000_roam_probe_act(radio_sm_t *sm, roam_t *r)
{
	roam_probe_act(sm, r);
}
