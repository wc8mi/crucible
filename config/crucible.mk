# SPDX-License-Identifier: MIT
# Copyright (c) 2026 David Behnke
# Crucible's feature defaults, read after the board's and platform's config.mk and before config/features.mk, so a
# board's own setting or the command line still wins (CRUCIBLE.md). Nothing is removed from the tree: what Crucible
# doesn't ship is only off by default here, and upstream files stay untouched.

# Trunking (DMR Tier III, P25 trunked): not shipped. Off leaves the flash and RAM YSF needs on the smaller radios
CONFIG_DMR_TRUNK ?= n
CONFIG_P25_TRUNK ?= n
# ... and out of the maximal configuration, which CI builds with every switch on that the board supports
MAXIMAL_SKIP += DMR_TRUNK P25_TRUNK

# The MMDVM hotspot and the single frequency repeater go only where the flash allows (u121, KF8S 2026-12-04). The
# HR_C7000 radios' app region has room for the hotspot with split duplex (19 KB) and the single frequency repeater,
# standalone and the hotspot's mode (12 KB), and the hotspot's M17 (6 KB) and NXDN (1.2 KB) modes, and D-STAR transmit
# (5.8 KB): with link time optimization (on for the platform since u136) about 51 KB of flash and 11 KB of RAM stay
# free on the fullest of them (3.6 KB of flash with LTO=0). A board that can't run split duplex
# lists it in BOARD_NOT_WRITTEN, which keeps it off. The STM32F4 radios leave their flash to YSF VW and M17. Zone
# sharing over DMR data (18 KB) is off on every radio. CONFIG_<switch>=y on the command line builds one back.
# Both need DMR: a build without it (CONFIG_DMR=n, ci.sh's fm-minimal) skips the block, and the two lines after it
# turn them off
ifeq ($(PLATFORM)$(filter n,$(CONFIG_DMR)),hrc7000)
CONFIG_HOTSPOT ?= y
CONFIG_SFR ?= y
endif
CONFIG_HOTSPOT ?= n
CONFIG_SFR ?= n
CONFIG_ZONE_SHARE ?= n
# The hotspot's M17 mode (6 KB, u122) follows the hotspot: on with it where M17 is on (config/features.mk). Its NXDN
# mode (1.2 KB) and YSF mode (1 KB) likewise, where NXDN or YSF and the air interface are. The repeater image (ADR 013)
# leaves M17 out, so the M17 mode with it, and turns the NXDN and YSF modes off (the hotspot carries DMR only there).
# In the maximal configuration they keep the radio's default, split duplex and the air modes too (else they are turned
# on where the hotspot is): the maximal build checks what the radio ships, plus the rest
MAXIMAL_SKIP += HOTSPOT HOTSPOT_SPLIT HOTSPOT_M17 HOTSPOT_NXDN HOTSPOT_YSF HOTSPOT_DSTAR SFR ZONE_SHARE
# With the hotspot, an HR_C7000 radio's maximal configuration doesn't fit with every language: Chinese and its CJK
# glyphs (about 50 KB) and French (21 KB) stay out of it. With French and the hotspot's M17 mode, the fullest of them
# is about 9 KB over. No shipped build changes: no Crucible radio ships Chinese, so none builds
# it in CI either, and the STM32F4 radios' maximal builds still build French. A build that needs one turns it on
ifeq ($(PLATFORM),hrc7000)
MAXIMAL_SKIP += LANG_ZH LANG_DEFAULT_ZH CJK_GLYPHS LANG_FR LANG_DEFAULT_FR
endif
# The backlight test is a bench tool, off in every release; with it the smallest maximal build was over by 404 B
MAXIMAL_SKIP += BACKLIGHT_TEST

# M17 voice (docs/crucible/adr/006-m17.md 9): on in every Crucible build since its gate passed, a clean two-way call
# between an STM32F4 radio and a C-SKY one (7f5b1f5a, 2026-11-28). CONFIG_M17=n on the command line builds without
# it; CI builds that too (crucible.toml [ci] matrix)
CONFIG_M17 ?= y

# D-STAR DV (u101, docs/spec/dstar.md): on in every Crucible build where P25 is, since its voice runs through P25's
# voice path (the 2400 bit/s codec follows it). Transmit (CONFIG_DSTAR_TX, u130) follows it on every radio (KF8S
# 2026-12-04): about 4.8 KB of flash on STM32, 5.5 KB on HR_C7000. CONFIG_DSTAR=n or CONFIG_DSTAR_TX=n on the command line builds without; CI builds
# both (crucible.toml [ci] matrix). Recursive, so a board's own CONFIG_P25 is read at use
CONFIG_DSTAR ?= $(CONFIG_P25)

# Voice prompts from a voice pack (u80, ADR 011, docs/spec/voice-prompts.md): on in every Crucible build of a radio
# with a voice area; it speaks only once a pack is loaded. About 8.4 KB on the STM32F4 radios and 9 KB on the C-SKY one
# (2026-12-03). A board that lists it as not written (no voice area yet) keeps it off: this file is read before that
# list's defaults. CONFIG_VOICE_PROMPTS=n on the command line builds without it; CI builds that too. It plays through
# the beeper, so it follows CONFIG_BEEP (recursive: features.mk's default is read at use), as SIG_TONES does
ifeq ($(filter VOICE_PROMPTS,$(BOARD_NOT_WRITTEN) $(BOARD_UNSUPPORTED)),)
CONFIG_VOICE_PROMPTS ?= $(CONFIG_BEEP)
endif
# MDC-1200 PTT ID on FM (u87, from a GPL multi-mode fork, CREDITS.md): on wherever APRS on FM is built (its AFSK sender plays the burst;
# a variant without it has none). Receive follows APRS receive, so a radio without that only sends
CONFIG_MDC1200 ?= $(CONFIG_APRS_AFSK)

# The STM32F4 radios run M17 at the edge of their RAM: these network services, little used on a handheld, are off there
# to give M17 room (measured with CONFIG_M17=y: main RAM -8 KB and flash -31 KB on each; on one, the radio task's free
# stack 112 -> 512 B). The web control page, HTTP API, APRS-IS, KISS and the DMR IP gateway stay. They are out of the
# maximal build here too: no release turns them on, and with them that build no longer fits the smallest app region
# (0.8.0's tools). The C-SKY radios' maximal builds still compile them
ifeq ($(PLATFORM),stm32f4)
CONFIG_SNMP ?= n
CONFIG_DMR_CONTROL_STATION ?= n
CONFIG_NET_USRP ?= n
CONFIG_NET_RIGCTL ?= n
CONFIG_MDNS ?= n
CONFIG_TFTP ?= n
MAXIMAL_SKIP += SNMP DMR_CONTROL_STATION NET_USRP NET_RIGCTL MDNS TFTP
# Voice capture, a receive-test diagnostic no release ships (about 270 B), stays out of their maximal build: with
# every switch on, the largest of them had 8 B of flash left (u108, 2026-12-03). The C-SKY maximal builds still
# compile it
MAXIMAL_SKIP += VOICE_CAPTURE
# The Backlight tests too, a bench tool off in every release: with the Experimental squelch (about 810 B, on in their
# default builds) the largest overflowed by 972 B (u111, 2026-12-03). The C-SKY maximal builds still compile it
MAXIMAL_SKIP += BACKLIGHT_TEST
endif

# Out of the maximal build as well: switches no Crucible build ships (off in config/features.mk). Italian with the
# default-language choices (22 KB), the anti-aliased fonts (16 KB) and the voice capture tool cost the maximal build
# 29.5 KB that no user gets, the room a new mode needs (u101: D-STAR overflowed one C-SKY radio's maximal build by 6 KB).
# Vibrate too: no Crucible radio has a motor; with 0.9.0 and 0.10.0 merged, the largest C-SKY maximal build was over by
# 216 B with it (2026-12-03). A radio whose own config.mk turns one on keeps it in its maximal build
MAXIMAL_SKIP += $(foreach f,FONT_AA LANG_IT LANG_DEFAULT_ES LANG_DEFAULT_IT VOICE_CAPTURE VIBRATE,$(if $(filter y,$(CONFIG_$(f))),,$(f)))

# Opinionated audio defaults (KF8S, 2026-11-29; ADR 003, revision 1): each firmware change sets Mic AGC, Digital AGC RX
# and Digital AGC TX On at its first start. Users can turn them Off; the next release sets them On again
CONFIG_AUDIO_AGC_ON_UPDATE ?= y

# Tools > RSSI graph (u89, from lyra XE1POC's fork, CREDITS.md): on for every Crucible radio that has the
# signal meter it reads; built off in CI (crucible.toml [ci] matrix)
CONFIG_RSSI_GRAPH ?= $(CONFIG_SIGNAL_METER)
# Experimental squelch (Regula u111): a setting, On by default on the boards that set board_t.sql_tone_hold_default
# (KF8S, 2026-12-03, after a walk-around), Off on the others. FM only: off with FM
CONFIG_SQL_TONE_HOLD ?= $(CONFIG_FM)
