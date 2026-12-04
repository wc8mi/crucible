# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 David Behnke
# Opt-in oracle tests against MMDVMHost (G4KLX, GPL-2.0-or-later), fetched at a pinned commit (fetch.sh) into
# build/mmdvmhost, never committed. Not part of tools/ci.sh or tests/host: run `make -C tests/mmdvmhost`. Without the
# network (and no earlier fetch) each test prints SKIP and the run passes.
ROOT    := ../..
CORE    := $(ROOT)/core
OUT     := $(ROOT)/build/mmdvmhost-tests
MMDVM   := $(ROOT)/build/mmdvmhost
CC      ?= cc
CXX     ?= c++
CFLAGS  := -std=gnu99 -O1 -g -Wall -Wextra -Wno-unused-parameter -I$(CORE) -I$(ROOT)/hal '-D__attribute__(x)='
# The oracle's own sources: no warnings asked of them (its FACCH1 encoder reads one entry past its puncture table, so
# no sanitizer either)
ORACLE  := NXDNLICH NXDNSACCH NXDNFACCH1 NXDNConvolution NXDNCRC NXDNAudio Golay24128
CSRC    := $(CORE)/nxdn/nxdn_frame.c $(CORE)/nxdn/nxdn_rx.c $(CORE)/nxdn/nxdn_call.c $(CORE)/air/air_framer.c \
           $(CORE)/dmr/ambe/ambeFec.c $(wildcard $(CORE)/fec/*.c)

all: nxdn
.PHONY: all nxdn clean

nxdn:
	@sh fetch.sh $(MMDVM); r=$$?; if [ $$r -eq 2 ]; then exit 0; elif [ $$r -ne 0 ]; then exit $$r; fi; \
	set -e; mkdir -p $(OUT)/o; \
	for n in $(ORACLE); do $(CXX) -std=c++17 -O1 -g -w -I$(MMDVM) -c $(MMDVM)/$$n.cpp -o $(OUT)/o/$$n.o; done; \
	$(CXX) -std=c++17 -O1 -g -I$(MMDVM) -c utils_count.cc -o $(OUT)/o/utils_count.o; \
	for s in $(CSRC); do $(CC) $(CFLAGS) -c $$s -o $(OUT)/o/c_$$(basename $$s .c).o; done; \
	$(CXX) -std=c++17 -O1 -g -Wall -I$(MMDVM) -I$(CORE) -I$(ROOT)/hal test_nxdn_mmdvm.cc \
		$(OUT)/o/*.o -o $(OUT)/test_nxdn_mmdvm; \
	$(OUT)/test_nxdn_mmdvm

clean:
	rm -rf ../../build/mmdvmhost-tests
