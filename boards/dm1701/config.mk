# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The RadioFoundry Authors
# Copyright (c) 2026 David Behnke
# Enable the staged DMR TX chain on this board.
BOARD_DMR_TX_AUDIO_STAGE := y
# DM-1701 feature defaults (config/features.mk lists them all). 720 KB for code and read-only data: flash sectors 3-9,
# 0x0800C000 to 0x080BFFFF; the codec runs in place in sectors 10 and 11, which the app never links into
# (boards/dm1701/memory.ld, docs/spec/codec-dm1701.md). docs/feature-matrix.md has the image's size
# 160x120 display. The fault trace, the large font and LTO follow the platform (platform/stm32f4/config.mk)
# APRS receive takes the HR_C6000's FM receive audio from the I2S stream (docs/spec/aprs.md 5.3). The iGate (RF to
# APRS-IS through tools/aprs_gate.py, 1.9 KB) is off by default
CONFIG_APRS_IGATE ?= n
# SNMP (about 7 KB), rig control over the network (rigctld, about 4 KB) and the split duplex repeater (about 18 KB) are
# off by default: since P25 trunking and Phase 2 came in, the app region holds YSF, the soft modem's receive options and
# the single frequency repeater only without them. Web control stays. A build that wants one turns it on and makes room
# elsewhere, CONFIG_YSF=n or CONFIG_LANG_ES=n (docs/user/23-radios.md)
CONFIG_SNMP ?= n
CONFIG_NET_RIGCTL ?= n
# Mic test (about 4 KB) is off on the radios whose app region is full. The roomier boards keep it
# (docs/feature-matrix.md has its size). CONFIG_MIC_TEST=y turns it back on where it fits
CONFIG_MIC_TEST ?= n
# Split duplex stays off in Normal / maximal (flash budget after P25 trunking). The Hotspot image keeps it on: ADR 013
# and the published v0.15.9 Hotspot manifest list HOTSPOT_SPLIT, and config/features.mk defaults it to HOTSPOT when this
# board does not force it off (VARIANT=hotspot is read before this file)
ifneq ($(VARIANT),hotspot)
CONFIG_HOTSPOT_SPLIT ?= n
endif
MAXIMAL_VARS := LTO=1 CONFIG_TASK_STACKS=n CONFIG_CRASH_SCREEN=n CONFIG_MIC_TEST=n
# Left out of tools/ci.sh's maximal configuration: PPP stands in for the USB network adapter on UART-only radios
# (docs/spec/ppp.md), and this one has the adapter; the APRS iGate is off by default (above); French, off by default, so
# that the maximal build keeps satellite tracking and still fits the app region, and Italian, off by default too, for
# YSF and the soft modem's options (about 20 KB; the HR_C7000 radios' maximal builds keep Italian); Chinese stays out
# too (its glyph table does not fit beside the rest); SNMP, rig control and split duplex, off by default (above), stay
# out as well. Voice prompts stay out of maximal too: they already overflowed that image before Quick Watch
MAXIMAL_SKIP := NET_PPP APRS_IGATE LANG_FR LANG_IT LANG_DEFAULT_IT LANG_ZH LANG_DEFAULT_ZH SNMP NET_RIGCTL HOTSPOT_SPLIT \
	VOICE_PROMPTS TASK_STACKS CRASH_SCREEN MIC_TEST
# Quick Watch opt-in is in config/crucible.mk. With prompts still on, the default overflowed the 720 KB app region
# by 1,324 B (738,604 B, Mac ARM GCC 15.2). Voice prompts leave the default image so Quick Watch fits.
# Dave, 2026-12-17 standing rule: voice prompts are the first drop on an overflowing board. Off here;
# CONFIG_VOICE_PROMPTS=y still builds when something else is dropped.
# The variant file is read before this file. Hotspot sets CONFIG_QUICK_WATCH ?= n, so prompts stay on there (no scan).
# A CONFIG_QUICK_WATCH=n build keeps prompts the same way. Default leaves the switch unset here; crucible.mk then
# follows SCAN, so prompts stay off on the default and maximal images.
ifneq ($(CONFIG_QUICK_WATCH),n)
CONFIG_VOICE_PROMPTS ?= n
endif
# The Last heard list (4.3 KB) overflowed the 720 KB app region by 364 B (737,644 B, Mac ARM GCC 15.2). The debug link's
# task stacks section (956 B) and the crash log screen (3,680 B) leave the default image; the crash log itself stays (Dave,
# 2026-12-22 and 2026-12-23). Answering and tuning a call from the list needs the battery graph out too, in the default
# image only (Dave, 2026-12-24). The maximal image leaves out the mic test too (Dave, 2026-12-23). The bench-diag and
# debuglink-dmrip images leave the list out instead (board.toml; Dave, 2026-12-24)
# The hotspot image has the room, and a CONFIG_LAST_HEARD=n build keeps all three
ifeq ($(filter hotspot,$(VARIANT))$(filter n,$(CONFIG_LAST_HEARD)),)
CONFIG_TASK_STACKS ?= n
CONFIG_CRASH_SCREEN ?= n
CONFIG_BATTERY_GRAPH ?= n
endif

# What the radio's hardware can't do, one switch per line with the reason (tools/boards.py checks there is one;
# docs/build-config.md, "Unsupported, not written, unconfirmed"): ci's maximal configuration leaves these off
BOARD_UNSUPPORTED += FONT_XL	# the 160x120 panel is too small for the large font (it is for 240 px and wider)
BOARD_UNSUPPORTED += FONT_BIG	# the 9x18 font is drawn only on panels 220 px and wider; this one is 160x120
CONFIG_AM_RX ?= n
BOARD_UNSUPPORTED += AM_RX	# no air band receiver: the AT1846S is FM only (docs/spec/airband-and-broadcast.md)
CONFIG_BCAST_FM ?= n
BOARD_UNSUPPORTED += BCAST_FM	# no broadcast receiver (docs/spec/airband-and-broadcast.md)
BOARD_UNSUPPORTED += NAND_STORAGE	# the data flash is a 16 MB SPI NOR (docs/spec/hardware-dm1701.md, the overview)
BOARD_UNSUPPORTED += VIBRATE	# no vibration motor (docs/user/23-radios.md, What the DM-1701 lacks)
BOARD_UNSUPPORTED += SPEAKER_SELECT	# no speaker besides the one in the radio
BOARD_UNSUPPORTED += BT_PTT	# no Bluetooth module
BOARD_UNSUPPORTED += FAULT_TRACE	# needs a host UART: the host port is USB, and the one UART is the GPS line
# GPS stays on: no module from the factory, but owners fit one on PA10 / PA9 (hardware-dm1701.md 14.2). Detected at run
# time in the background: a radio without one stops listening after 5 s of silence

# Chinese (CONFIG_LANG_ZH, docs/build-config.md): a line of it needs 16 px, and this class draws its words in the 6x12
# font, so core/ui/ui_screens.c moves lists, labels, the strip, the hints and the text pages up to the 8x16 font while a
# wide language is in use; Home then has no room for the zone line and a list shows 5 rows instead of 7 on the 160x120
# panel (docs/spec/ui.md 2.5). Off by default like on every radio. Its glyph table (about 27 KB, docs/feature-matrix.md)
# is far smaller than the old GB2312 one: the `chinese` CI extra builds it beside the default build
#
#	make BOARD=dm1701 CONFIG_LANG_ZH=y CONFIG_LANG_DEFAULT_ZH=y CONFIG_SATELLITE_TLE=n CONFIG_NXDN=n CONFIG_SNMP=n
#
# board.toml's "chinese" ci extra builds exactly that. The web flasher offers Chinese to a browser that asks for it
# (docs/user/02-installing.md); the build keeps Spanish, and leaves out satellite tracking, NXDN and SNMP to make room for
# the glyph table beside YSF (docs/user/23-radios.md)
BOARD_UNSUPPORTED += LCD_CLOCK	# the display and data flash do not share an SPI bus
