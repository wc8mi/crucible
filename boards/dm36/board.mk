# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The RadioFoundry Authors
# Copyright (c) 2026 David Behnke
# Board wiring and layout: docs/spec/hardware-dm36.md.
include boards/dm32/board.mk
# No power tuning yet: the shared power levels were measured only on the board included above, and this radio's RF
# output is not checked. Its tuning adapter is still built, without CONFIG_PA_TUNE
BOARD_PA_TUNE :=
BOARD_DIRS := boards/dm36 $(BOARD_DIRS)
MCU_DEFS += -DBOARD_EXTERNAL_DESCRIPTOR -Iboards/dm36 -Iboards/dm32
LDSCRIPT := boards/dm36/memory.ld
# Preserve the 48 KiB stock bootloader (hardware-dm36.md 2).
APP_BASE := 0x0300C000
# The board flash map reserves 0xE00000..0xEFFFFF before the native codeplug (hardware-dm36.md 10.3).
