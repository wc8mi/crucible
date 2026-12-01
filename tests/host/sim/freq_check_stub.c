// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// The one estimator call the UI makes itself (radio/freq_check.h), for the UI simulator while core/radio/freq_check.c
// is not in the tree. The Makefile takes the real file once it is (FCHECK)
#include "radio/freq_check.h"
#include "radio/ref_trim.h"

int16_t freq_check_apply_ppb(int16_t trim_ppb, int32_t measured_ppb)
{
	return ref_trim_clamp((int32_t)trim_ppb + measured_ppb);
}
