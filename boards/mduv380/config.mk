# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The RadioFoundry Authors
# Copyright (c) 2026 David Behnke
# Enable the staged DMR TX chain on this board.
BOARD_DMR_TX_AUDIO_STAGE := y
# MD-UV380 feature defaults (config/features.mk lists them all). 720 KB for code and read-only data: flash sectors 3-9;
# the codec sectors 10 and 11 are never linked into (boards/mduv380/memory.ld, docs/spec/codec-placement.md).
# 160x128 display, every row visible. The fault trace, the large font and LTO follow the platform
# (platform/stm32f4/config.mk)
# APRS receive takes the HR_C6000's FM receive audio from the I2S stream (docs/spec/aprs.md 5.3). The iGate (RF to
# APRS-IS through tools/aprs_gate.py, 1.9 KB) is off by default
CONFIG_APRS_IGATE ?= n
# SNMP (about 7 KB), rig control over the network (rigctld, about 4 KB) and the split duplex repeater (about 18 KB) are
# off by default: since P25 trunking and Phase 2 came in, the app region holds YSF, the soft modem's receive options and
# the single frequency repeater only without them. Web control stays. A build that wants one turns it on and makes room
# elsewhere, CONFIG_YSF=n or CONFIG_LANG_ES=n (docs/user/23-radios.md)
CONFIG_SNMP ?= n
CONFIG_NET_RIGCTL ?= n
# Mic test (about 3.5 KB) leaves the default image so Quick Watch's big-callsign layout fits the 720 KB app region
# (Dave, 2026-12-19). The roomier boards keep it. CONFIG_MIC_TEST=y turns it back on where it fits.
CONFIG_MIC_TEST ?= n
# Split duplex stays off in Normal / maximal (flash budget after P25 trunking). The Hotspot image keeps it on: ADR 013
# and the published v0.15.9 Hotspot manifest list HOTSPOT_SPLIT, and config/features.mk defaults it to HOTSPOT when this
# board does not force it off (VARIANT=hotspot is read before this file)
ifneq ($(VARIANT),hotspot)
CONFIG_HOTSPOT_SPLIT ?= n
endif
MAXIMAL_VARS := LTO=1 CONFIG_CRASH_SCREEN=n CONFIG_TASK_STACKS=n CONFIG_BATTERY_GRAPH=n
# Left out of tools/ci.sh's maximal configuration: PPP stands in for the USB network adapter on UART-only radios
# (docs/spec/ppp.md), and this one has the adapter; the APRS iGate is off by default (above); French, off by default,
# and Italian, off by default too, for YSF and the soft modem's options (about 20 KB; the HR_C7000 radios' maximal
# builds keep Italian); Chinese stays out too (its glyph table does not fit beside the rest); SNMP, rig control and
# split duplex, off by default (above), stay out as well. Voice prompts stay out of maximal too: with Quick Watch on
# they overflow the 720 KB app region by 7,060 B. Mic test stays out of maximal as well: with the Quick Watch
# big-callsign layout and Mic test on, maximal overflowed by 1,368 B (738,648 B, Mac ARM GCC 15.2)
MAXIMAL_SKIP := NET_PPP APRS_IGATE LANG_FR LANG_IT LANG_DEFAULT_IT LANG_ZH LANG_DEFAULT_ZH SNMP NET_RIGCTL HOTSPOT_SPLIT \
	VOICE_PROMPTS MIC_TEST CRASH_SCREEN TASK_STACKS BATTERY_GRAPH
# Quick Watch opt-in is in config/crucible.mk. Voice prompts (8,048 B on this image: 7,060 B overflow + 988 B free)
# leave the default image so Quick Watch fits the 720 KB app region (Mac ARM GCC 15.2).
# Dave, 2026-12-17 standing rule: voice prompts are the first drop on an overflowing board. Off here;
# CONFIG_VOICE_PROMPTS=y still builds when something else is dropped.
# The variant file is read before this file. Hotspot sets CONFIG_QUICK_WATCH ?= n, so prompts stay on there (no scan).
# A CONFIG_QUICK_WATCH=n build keeps prompts the same way. Default leaves the switch unset here; crucible.mk then
# follows SCAN, so prompts stay off on the default and maximal images.
ifneq ($(CONFIG_QUICK_WATCH),n)
CONFIG_VOICE_PROMPTS ?= n
endif
# The Last heard list (4.2 KB) overflowed the 720 KB app region by 1,956 B (10 W: 1,984 B; Mac ARM GCC 15.2). The crash
# log screen (3,448 B) leaves the default, 10 W and maximal images; the crash log itself stays, read over the debug link
# (Dave, 2026-12-22). Answering and tuning a call from the list need the debug link's task stacks section and the
# battery graph out of the same images too (Dave, 2026-12-24)
# The hotspot image has the room, and a CONFIG_LAST_HEARD=n build keeps all three
ifeq ($(filter hotspot,$(VARIANT))$(filter n,$(CONFIG_LAST_HEARD)),)
CONFIG_CRASH_SCREEN ?= n
CONFIG_TASK_STACKS ?= n
CONFIG_BATTERY_GRAPH ?= n
endif

# What the radio's hardware can't do, one switch per line with the reason (tools/boards.py checks there is one;
# docs/build-config.md, "Unsupported, not written, unconfirmed"): ci's maximal configuration leaves these off
BOARD_UNSUPPORTED += FONT_XL	# the 160x128 panel is too small for the large font (it is for 240 px and wider)
BOARD_UNSUPPORTED += FONT_BIG	# the 9x18 font is drawn only on panels 220 px and wider; this one is 160x128
CONFIG_AM_RX ?= n
BOARD_UNSUPPORTED += AM_RX	# no air band receiver: the AT1846S is FM only (docs/spec/airband-and-broadcast.md)
CONFIG_BCAST_FM ?= n
BOARD_UNSUPPORTED += BCAST_FM	# no broadcast receiver (docs/spec/airband-and-broadcast.md)
BOARD_UNSUPPORTED += NAND_STORAGE	# the data flash is a 16 MB SPI NOR (docs/spec/hardware-mduv380.md, the overview)
BOARD_UNSUPPORTED += VIBRATE	# no vibration motor (docs/user/23-radios.md, What the MD-UV380 lacks)
BOARD_UNSUPPORTED += SPEAKER_SELECT	# no speaker besides the one in the radio
BOARD_UNSUPPORTED += BT_PTT	# no Bluetooth module
BOARD_UNSUPPORTED += FAULT_TRACE	# needs a host UART: the host port is USB, and the one UART is the G models' GPS line

# Chinese (CONFIG_LANG_ZH): a 160x128 panel is the 160 px class, whose layout moves its words up to the 8x16 font while
# a wide language is in use (core/ui/ui_screens.c, docs/spec/ui.md 2.5), so a 16 px CJK glyph fits; Home then has no
# zone line and a list shows 5 rows instead of 7. Off by default like on every radio. Its glyph table (about 27 KB,
# docs/feature-matrix.md) is far smaller than the old GB2312 one: the `chinese` CI extra builds it beside the default build
BOARD_UNSUPPORTED += LCD_CLOCK	# the display and data flash do not share an SPI bus
