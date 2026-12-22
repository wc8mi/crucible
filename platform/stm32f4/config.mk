# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The RadioFoundry Authors
# Copyright (c) 2026 David Behnke
# STM32F4 feature defaults, read after the board's config.mk (a board's ?= wins) and before config/features.mk.
# The fault trace needs a host UART: these radios' host port is USB, and their UART is taken (the GPS receive line)
CONFIG_FAULT_TRACE ?= n
CONFIG_AIR_TX_READY ?= n
BOARD_UNSUPPORTED += AIR_TX_READY	# no air provider here finishes work after AIR_EV_TX_DONE (docs/spec/modem-hrc7000.md 10.5)
# The 16x32 font is for panels 240 px and wider; these radios have 160 px panels
CONFIG_FONT_XL ?= n
# Link time optimization on our sources (about 17 KB smaller): the images no longer hold their features without it.
# LTO=0 builds the plain way
LTO ?= 1
# LTO_3P=1 takes codec2, tinyusb and FreeRTOS along too: about 3.6 KB more free flash
LTO_3P ?= 1
