// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// The memory D-STAR's voice and engine run in (radio_dstar.h), as M17's (radio_m17_mem.c)
#include "config.h"
#if CONFIG_DSTAR	// the whole file
#include <stdint.h>

#include "board.h"
#include "radio/radio_dstar.h"
#include "dstar/dstar_engine.h"
#include "imbe/imbeVoice.h"

// The voice: P25's voice path (CONFIG_DSTAR needs P25), in what the board's vocoder lends where it lends (the DMR
// side's codec is stopped), else P25's memory while P25 idles
#if defined(HAL_VOCODER_LEND_BYTES)
_Static_assert(sizeof(imbe_voice_mem_t) <= HAL_VOCODER_LEND_BYTES, "D-STAR voice does not fit the vocoder's lend");

void *radio_dstar_voice_mem(size_t *len)
{
	*len = 0;
	return board.vocoder != NULL && board.vocoder->lend != NULL ? board.vocoder->lend(len) : NULL;
}
#else
#include "radio/radio_p25.h"

void *radio_dstar_voice_mem(size_t *len)
{
	return radio_p25_idle_mem(len);
}
#endif

// The engine. Where the voice takes P25's idle memory, the engine can't share it: YSF's own block where VW is built
// (idle while D-STAR runs), else one of D-STAR's own. Elsewhere the block the NXDN and YSF engines share, which holds
// D-STAR's too (radio_air_mem.c), or one of its own in a build with neither
#if !defined(HAL_VOCODER_LEND_BYTES) && CONFIG_YSF_VW
#include "radio/radio_air.h"
#include "ysf/ysf_engine.h"
_Static_assert(sizeof(dstar_engine_t) <= sizeof(ysf_engine_t), "the D-STAR engine does not fit YSF's block");

void *radio_dstar_engine_mem(size_t *len)
{
	return radio_air_ysf_mem(len);
}
#elif (CONFIG_NXDN || CONFIG_YSF) && defined(HAL_VOCODER_LEND_BYTES)
#include "radio/radio_air.h"

void *radio_dstar_engine_mem(size_t *len)
{
	return radio_air_engine_mem(len);
}
#else
static dstar_engine_t eng_mem __attribute__((aligned(8)));

void *radio_dstar_engine_mem(size_t *len)
{
	*len = sizeof eng_mem;
	return &eng_mem;
}
#endif
#endif	// CONFIG_DSTAR
