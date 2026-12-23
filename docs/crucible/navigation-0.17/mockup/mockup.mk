# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 David Behnke
# The mockup generator of docs/crucible/navigation-0.17.md. Not part of any firmware build or test: render.sh reads this
# after tests/host/Makefile, so the mockups use the UI simulator's own sources and flags
MOCKUP_DIR := $(ROOT)/docs/crucible/navigation-0.17/mockup
MOCKUP_OUT ?= $(MOCKUP_DIR)

$(MOCKUP_OUT)/navMockup: $(MOCKUP_DIR)/navmock.c $(UIDEPS) $(CJK)
	$(CC) $(UIFLAGS) $(UI_LANG_FLAG) -DCONFIG_SATELLITE_TLE=1 -DCONFIG_P25=1 -DCONFIG_TX_MIC_LIMITER=1 -DCONFIG_RSSI_GRAPH=1 \
		-DCONFIG_BATTERY_GRAPH=1 -DCONFIG_NXDN=1 -DCONFIG_YSF=1 -DCONFIG_YSF_POSITION=1 -DCONFIG_M17=1 -DCONFIG_MBE2400=1 \
		-DCONFIG_HOTSPOT_AIR=1 -DCONFIG_QUICK_WATCH=1 -o $@ $(MOCKUP_DIR)/navmock.c $(UIAPP) $(CJK) -lz
