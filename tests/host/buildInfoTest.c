// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// The power calibration features VERSION reports (core/hostlink/build_info.c, debuglink.md 3.31): PA_TUNE where the
// Codeplug Editor offers Power tuning, and PA_LEVEL_MENU where the radio calibrates itself in its own menu, so the
// Editor leaves Power tuning out (site/static/js/editor/patune.js offersPowerTuning). Built without the menu
// (buildInfoPaTest) and with it (buildInfoPaMenuTest)

#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "config.h"
#include "hostlink/build_info.h"
#include "ui/i18n.h"

static int failures, checks;
#define CHECK(c) do { checks++; if (!(c)) { failures++; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

// build_start_now's language, not under test
const char *lang_code(uint8_t i) { (void)i; return "en"; }
uint8_t lang_find(int32_t value) { (void)value; return 0; }

// A feature in the comma list, as the Editor splits it
static int has(const char *list, const char *name)
{
	size_t n = strlen(name);
	for (const char *p = list; (p = strstr(p, name)) != NULL; p += n) {
		if ((p == list || p[-1] == ',') && (p[n] == ',' || p[n] == '\0'))
			return 1;
	}
	return 0;
}

int main(void)
{
	const char *f = build_features_now();
	CHECK(has(f, "PA_TUNE") == (CONFIG_PA_TUNE || CONFIG_PA_LEVEL_GUIDE));
	CHECK(has(f, "PA_LEVEL_MENU") == CONFIG_PA_LEVEL_MENU);
	printf("# %s %s (%d checks, %d failures)\n", CONFIG_PA_LEVEL_MENU ? "buildInfoPaMenuTest" : "buildInfoPaTest",
	       failures ? "FAILED" : "PASSED", checks, failures);
	return failures != 0;
}
