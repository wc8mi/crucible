# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 David Behnke
# Opt-in oracle tests against MMDVMHost (GPL-2.0-or-later), fetched at a pinned commit (fetch.sh) into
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

# YSF: its own object directory, so neither test links the other's oracle classes
YORACLE := YSFFICH YSFPayload YSFConvolution Golay24128 CRC AMBEFEC Hamming
YSRC    := $(CORE)/ysf/ysf_frame.c $(CORE)/ysf/ysf_call.c $(CORE)/ysf/ysf_vw.c $(CORE)/ysf/ysf_rx.c $(CORE)/ysf/ysf_wx.c $(CORE)/air/air_framer.c $(CORE)/dmr/ambe/ambeFec.c $(wildcard $(CORE)/fec/*.c)

all: nxdn ysf
.PHONY: all nxdn ysf clean

nxdn:
	@sh fetch.sh $(MMDVM); r=$$?; if [ $$r -eq 2 ]; then exit 0; elif [ $$r -ne 0 ]; then exit $$r; fi; \
	set -e; mkdir -p $(OUT)/o; \
	for n in $(ORACLE); do $(CXX) -std=c++17 -O1 -g -w -I$(MMDVM) -c $(MMDVM)/$$n.cpp -o $(OUT)/o/$$n.o; done; \
	$(CXX) -std=c++17 -O1 -g -I$(MMDVM) -c utils_count.cc -o $(OUT)/o/utils_count.o; \
	for s in $(CSRC); do $(CC) $(CFLAGS) -c $$s -o $(OUT)/o/c_$$(basename $$s .c).o; done; \
	$(CXX) -std=c++17 -O1 -g -Wall -I$(MMDVM) -I$(CORE) -I$(ROOT)/hal test_nxdn_mmdvm.cc \
		$(OUT)/o/*.o -o $(OUT)/test_nxdn_mmdvm; \
	$(OUT)/test_nxdn_mmdvm

ysf:
	@sh fetch.sh $(MMDVM); r=$$?; if [ $$r -eq 2 ]; then exit 0; elif [ $$r -ne 0 ]; then exit $$r; fi; \
	set -e; mkdir -p $(OUT)/y; \
	for n in $(YORACLE); do $(CXX) -std=c++17 -O1 -g -w -I$(MMDVM) -Ishim -c $(MMDVM)/$$n.cpp -o $(OUT)/y/$$n.o; done; \
	for u in utils_count utils_ysf; do $(CXX) -std=c++17 -O1 -g -I$(MMDVM) -Ishim -c $$u.cc -o $(OUT)/y/$$u.o; done; \
	for s in $(YSRC); do $(CC) $(CFLAGS) -DCONFIG_YSF_VW=1 -c $$s -o $(OUT)/y/c_$$(basename $$s .c).o; done; \
	$(CXX) -std=c++17 -O1 -g -Wall -I$(MMDVM) -I$(CORE) -I$(ROOT)/hal -Ishim -DCONFIG_YSF_VW=1 test_ysf_mmdvm.cc \
		$(OUT)/y/*.o -o $(OUT)/test_ysf_mmdvm; \
	$(OUT)/test_ysf_mmdvm

clean:
	rm -rf ../../build/mmdvmhost-tests
