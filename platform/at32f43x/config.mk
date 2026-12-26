# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The RadioFoundry Authors
# Copyright (c) 2026 David Behnke
# AT32F43x feature defaults, read after the board's config.mk (a board's ?= wins) and before config/features.mk.
# The 16x32 font is for panels 240 px and wider
CONFIG_FONT_XL ?= n
# Link time optimization on our sources
LTO ?= 1
# The fault trace needs a host UART the fault handler can drive: these radios' host port is USB
CONFIG_FAULT_TRACE ?= n
CONFIG_AIR_TX_READY ?= n
BOARD_UNSUPPORTED += AIR_TX_READY	# no air provider here finishes work after AIR_EV_TX_DONE (docs/spec/modem-hrc7000.md 10.5)
