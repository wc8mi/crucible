# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 David Behnke
# The M17 bench tool (m17tool.c) on the host, from the firmware's own sources. tools/bench/m17tool.py runs this.
#   make -C tools/bench/m17 OUT=DIR    -> DIR/m17tool (default build/bench; m17tool.py uses build/bench/<system>-<machine>)
HERE    := $(patsubst %/,%,$(dir $(abspath $(lastword $(MAKEFILE_LIST)))))
ROOT    := $(abspath $(HERE)/../../..)
CORE    := $(ROOT)/core
OUT     ?= $(ROOT)/build/bench
CC      ?= cc
# Blanking __attribute__ also strips glibc's always_inline from its fortified printf wrappers (as ysf/Makefile)
CFLAGS  := -std=gnu99 -O2 -Wall -Wextra -Wshadow -I$(CORE) -I$(ROOT)/hal '-D__attribute__(x)=' -U_FORTIFY_SOURCE \
           -DCONFIG_AIR=1 -DCONFIG_M17=1
SRC     := $(HERE)/m17tool.c $(CORE)/m17/m17_frame.c $(CORE)/m17/m17_addr.c $(CORE)/m17/m17_call.c \
           $(CORE)/air/air_framer.c $(wildcard $(CORE)/fec/*.c)
HDRS    := $(wildcard $(CORE)/m17/*.h $(CORE)/air/*.h $(CORE)/fec/*.h) $(ROOT)/hal/hal_air.h

$(OUT)/m17tool: $(SRC) $(HDRS)
	@mkdir -p $(OUT)
	$(CC) $(CFLAGS) -o $@ $(SRC) -lm

.PHONY: clean
clean:
	rm -f $(OUT)/m17tool
