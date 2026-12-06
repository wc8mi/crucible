# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The RadioFoundry Authors
# Copyright (c) 2026 David Behnke
# This board's host tests, included by tests/host/Makefile and run from there. HERE is this directory, read while the
# file is included; recipes use $< (the test, first) and $^ instead, which keep the paths they were given
HERE := $(dir $(lastword $(MAKEFILE_LIST)))

# The speaker source, path pin and FD6818 AF output by radio state, with the shared and the stock-usage options
TESTS   += audioRouteTest
audioRouteTest: $(HERE)audioRouteTest.c $(HERE)../audio_route.h
	$(CC) $(CFLAGS) -I$(dir $<).. -Wshadow -o $@ $<

run-boards:: audioRouteTest
	./audioRouteTest

# The power levels on the radio's calibration rows (hardware-dm32.md 11.4)
TESTS   += dm32PowerTest
dm32PowerTest: $(HERE)dm32PowerTest.c $(HERE)../power_levels.h $(ROOT)/drivers/cal/baofeng/baofeng_cal.c \
		$(ROOT)/drivers/cal/baofeng/baofeng_cal.h $(ROOT)/core/radio/apc_ramp.h
	$(CC) $(CFLAGS) -I$(ROOT)/hal -I$(dir $<).. -Wshadow -o $@ $(filter %.c,$^)

run-boards:: dm32PowerTest
	./dm32PowerTest

# Transmit power tuning (pa_tune_dm32.c) on the calibration reader and a RAM flash: no cap of its own, with one, and
# the switch off
DM32_PAT = $(HERE)dm32PaTuneTest.c $(HERE)../pa_tune_dm32.c $(ROOT)/drivers/cal/baofeng/baofeng_cal.c \
	$(CORE)/storage/record_sector.c $(HERE)../pa_tune_dm32.h $(HERE)../power_levels.h \
	$(ROOT)/drivers/cal/baofeng/baofeng_cal.h $(ROOT)/hal/hal_pa_tune.h $(CORE)/storage/record_sector.h
DM32_PAT_FLAGS = -I$(ROOT)/hal -I$(dir $<).. -Wshadow
TESTS   += dm32PaTuneTest dm32PaTuneTestCap dm32PaTuneTestBench dm32PaTuneTestOff
dm32PaTuneTest: $(DM32_PAT)
	$(CC) $(CFLAGS) $(DM32_PAT_FLAGS) -o $@ $(filter %.c,$^)
dm32PaTuneTestCap: $(DM32_PAT)
	$(CC) $(CFLAGS) -DTEST_CAP=1 -DDM32_PA_TUNE_MAX_VHF=180u -DDM32_PA_TUNE_MAX_UHF=170u $(DM32_PAT_FLAGS) -o $@ $(filter %.c,$^)
dm32PaTuneTestBench: $(DM32_PAT)
	$(CC) $(CFLAGS) -DDM32_PA_BENCH=1 $(DM32_PAT_FLAGS) -o $@ $(filter %.c,$^)
dm32PaTuneTestOff: $(DM32_PAT)
	$(CC) $(CFLAGS) -DCONFIG_PA_TUNE=0 $(DM32_PAT_FLAGS) -o $@ $(filter %.c,$^)

run-boards:: dm32PaTuneTest dm32PaTuneTestCap dm32PaTuneTestBench dm32PaTuneTestOff
	./dm32PaTuneTest
	./dm32PaTuneTestCap
	./dm32PaTuneTestBench
	./dm32PaTuneTestOff
