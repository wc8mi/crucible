// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// The debug link's mdc.* keys (core/debuglink/debuglink_view_mdc.c), built three ways: send and decode, send only,
// neither. MDC_RX and MDC are the build's CONFIG_MDC1200_RX and CONFIG_MDC1200.
#include <stdio.h>
#include <string.h>
#include "debuglink/debuglink.h"
#include "codeplug/codeplug.h"

static int failures;
#define CHECK(cond) do { if (!(cond)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); failures++; } } while (0)

static const char *render(const radio_view_t *v, const radio_settings_t *rs, uint32_t now_ms)
{
	static char text[512];
	dl_text_t t;
	dl_text_init(&t, text, sizeof text);
	debuglink_view_mdc(v, rs, now_ms, &t);
	text[t.len] = '\0';
	return text;
}

int main(void)
{
	static radio_view_t v;
	radio_settings_t rs = { 0 };
#if CONFIG_MDC1200
	rs.fm_mdc_id = 0x0A2B;
	rs.fm_mdc_when = 3;
	rs.fm_mdc_roger = true;
	const char *text = render(&v, &rs, 5000);
	CHECK(strstr(text, "mdc.built=1\nmdc.id=0A2B\nmdc.when=3\nmdc.roger=1\n") != NULL);
#if CONFIG_MDC1200_RX
	// Nothing heard yet: both IDs empty, no age
	CHECK(strstr(text, "mdc.rx_built=1\nmdc.decode=0\nmdc.src=\nmdc.last=\nmdc.last_age_ms=-1\n") != NULL);
	// An FM channel set to decode; an FM channel with the ID but no decode
	v.ch.mode = RADIO_MODE_FM;
	v.ch.ani_type = CODEPLUG_ANI_MDC1200;
	v.ch.ani_opts = CODEPLUG_ANI_DECODE | CODEPLUG_ANI_PRE;
	CHECK(strstr(render(&v, &rs, 5000), "mdc.decode=1\n") != NULL);
	v.ch.ani_opts = CODEPLUG_ANI_PRE;
	CHECK(strstr(render(&v, &rs, 5000), "mdc.decode=0\n") != NULL);
	// A burst in this reception
	v.mdc.source = v.mdc.last_source = 0x0644;
	v.mdc.last_ms = 4000;
	text = render(&v, &rs, 5250);
	CHECK(strstr(text, "mdc.src=0644\nmdc.last=0644\nmdc.last_age_ms=1250\n") != NULL);
	// The reception ended: the last ID stays
	v.mdc.source = 0;
	text = render(&v, &rs, 9000);
	CHECK(strstr(text, "mdc.src=\nmdc.last=0644\nmdc.last_age_ms=5000\n") != NULL);
	// The clock wrapped between the burst and now
	v.mdc.last_ms = 0xFFFFFF00u;
	text = render(&v, &rs, 0x100);
	CHECK(strstr(text, "mdc.last_age_ms=512\n") != NULL);
#else
	CHECK(strstr(text, "mdc.rx_built=0\n") != NULL && strstr(text, "mdc.src") == NULL);
#endif
#else
	CHECK(strcmp(render(&v, &rs, 0), "mdc.built=0\n") == 0);
#endif
	printf("%s: %s\n", __FILE__, failures ? "FAILED" : "PASSED");
	return failures != 0;
}
