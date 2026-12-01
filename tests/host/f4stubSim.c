// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 David Behnke
// The STM32F4 flash stub's real protocol engine (stub/common/stubeng.c) and board record check
// (stub/stm32f4/f4stub_board.c) on a simulated 1 MB flash, speaking its wire protocol on stdin / stdout, so the host
// tool (stub/f4stub.py) can be checked against it end to end (f4stub_wire_check.py). Usage: f4stubSim FLASH_IN
// FLASH_OUT; the flash is written out when stdin closes, and a 1 MB SPI flash (a fixed pattern at the start) to
// FLASH_OUT.spi. Every accepted board record is logged on stderr ("config BOARD BUS MODE CS"), so the check sees which
// wiring the stub would have used. The SPI flash's security registers start with a pattern and register 3 locked
// (status register 2 = 0x22: LB3 and QE); each erase of one is logged ("sreg N"), and they go to FLASH_OUT.sreg.
// Replies leave as the stub's USB driver sends them (f4stub_tx.h: 64-byte packets, a reply the host stopped taking drops
// the ones after it until the host sends again). --host-pause OFFSET MS: the host takes no packet for MS ms after OFFSET
// bytes of the first reply of at least 4 KB (Chrome on macOS); longer than F4STUB_IN_WAIT_MS, it is gone and the packet
// fails at once (the radio would have waited). Logged: "host paused MS ms after OFFSET bytes", "host gone after OFFSET
// bytes", and "reply dropped N bytes" for each reply the stub then didn't send.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "f4stub.h"
#include "stubeng.h"
#include "f4stub_tx.h"

#define FLASH_SIZE	0x100000u

static uint8_t flash[FLASH_SIZE];
static stubeng_port_t port;
#define SPI_SIZE	0x100000u
static uint8_t spi[SPI_SIZE];
static uint8_t sreg[STUBENG_SREG_COUNT][STUBENG_SREG_LEN];
static uint8_t sr2 = 0x22;

static long pause_offset = -1;	// --host-pause: where in the first big reply, and for how long
static uint32_t pause_ms;
static long reply_pos = -1;	// bytes of the current reply sent, while it is the one to pause in
static bool tx_dead;
static stubeng_t eng;

static bool sim_packet(const uint8_t *data, uint32_t n)
{
	if (reply_pos >= pause_offset && pause_offset >= 0) {
		pause_offset = -1;
		if (pause_ms > F4STUB_IN_WAIT_MS) {
			fprintf(stderr, "host gone after %ld bytes\n", reply_pos);
			return false;
		}
		fprintf(stderr, "host paused %u ms after %ld bytes\n", pause_ms, reply_pos);
		usleep(pause_ms * 1000u);
	}
	fwrite(data, 1, n, stdout);
	fflush(stdout);
	if (reply_pos >= 0) {
		reply_pos += (long)n;
	}
	return true;
}

static void sim_write(void *ctx, const uint8_t *buf, uint32_t n)
{
	(void)ctx;
	reply_pos = pause_offset >= 0 && n >= 4096u ? 0 : -1;
	if (!f4stub_tx(&tx_dead, sim_packet, buf, n, eng.escape)) {
		fprintf(stderr, "reply dropped %u bytes\n", n);
	}
}

static void sim_read(void *ctx, uint32_t addr, void *dst, uint32_t n)
{
	(void)ctx;
	if (addr >= F4_FLASH_BASE && addr - F4_FLASH_BASE + n <= FLASH_SIZE) {
		memcpy(dst, flash + (addr - F4_FLASH_BASE), n);
	} else {
		memset(dst, 0, n);
	}
}

static bool sim_erase(void *ctx, unsigned sector)
{
	(void)ctx;
	memset(flash + (stubeng_sector_addr(&port.flash, sector) - F4_FLASH_BASE), 0xFF, stubeng_sector_size(&port.flash, sector));
	fprintf(stderr, "erase %u\n", sector);
	return true;
}

static bool sim_program(void *ctx, uint32_t addr, const uint32_t *words, uint32_t n)
{
	(void)ctx;
	for (uint32_t i = 0; i < n; i++) {
		uint8_t *p = flash + (addr + 4u * i - F4_FLASH_BASE);
		uint32_t old;
		memcpy(&old, p, 4);
		old &= words[i];
		memcpy(p, &old, 4);
	}
	return true;
}

static bool sim_xread(void *ctx, uint32_t addr, void *dst, uint32_t n)
{
	(void)ctx;
	memcpy(dst, spi + addr, n);
	return true;
}

static bool sim_xerase(void *ctx, uint32_t addr)
{
	(void)ctx;
	memset(spi + addr, 0xFF, STUBENG_BLOCK);
	fprintf(stderr, "xerase %u\n", (unsigned)addr);
	return true;
}

static bool sim_xprogram(void *ctx, uint32_t addr, const uint8_t *data, uint32_t n)
{
	(void)ctx;
	for (uint32_t i = 0; i < n; i++) {
		spi[addr + i] &= data[i];
	}
	return true;
}

static bool sim_xsreg(void *ctx, unsigned reg, uint8_t *dst, const uint8_t *src)
{
	(void)ctx;
	if (reg == 0) {
		dst[0] = sr2;
	} else if (src == NULL) {
		memcpy(dst, sreg[reg - 1], STUBENG_SREG_LEN);
	} else if ((sr2 & (STUBENG_SR2_LB1 << (reg - 1u))) == 0) {	// a locked register ignores both on the chip
		memcpy(sreg[reg - 1], src, STUBENG_SREG_LEN);
		fprintf(stderr, "sreg %u\n", reg);
	}
	return true;
}

static bool sim_configure(void *ctx, const uint8_t *rec, uint32_t n, stubeng_config_t *out)
{
	(void)ctx;
	f4_board_t b;
	if (!f4_board_parse(rec, n, &b)) {
		return false;
	}
	fprintf(stderr, "config %u %u %u %02X\n", b.board, b.spi_bus, b.spi_mode, b.cs);
	out->app_base = b.app_base;
	if (b.spi_bus != 0) {
		out->xsize = SPI_SIZE;
		out->xid[0] = 0xEF;
		out->xid[1] = 0x40;
		out->xid[2] = 0x14;
	}
	return true;
}

static void sim_reset(void *ctx)
{
	(void)ctx;
	fprintf(stderr, "reset\n");
}

int main(int argc, char **argv)
{
	if (argc == 6 && strcmp(argv[3], "--host-pause") == 0) {
		pause_offset = atol(argv[4]);
		pause_ms = (uint32_t)atol(argv[5]);
	} else if (argc != 3) {
		fprintf(stderr, "usage: f4stubSim FLASH_IN FLASH_OUT [--host-pause OFFSET MS]\n");
		return 2;
	}
	FILE *f = fopen(argv[1], "rb");
	if (f == NULL || fread(flash, 1, FLASH_SIZE, f) != FLASH_SIZE) {
		fprintf(stderr, "f4stubSim: cannot read %s\n", argv[1]);
		return 2;
	}
	fclose(f);
	port = (stubeng_port_t){
		.name = F4STUB_NAME,
		.version = F4STUB_VERSION,
		.magic = F4STUB_MAGIC,
		.flash = f4_flash(1024),
		.peek = f4_peek_ranges,
		.npeek = 4,
		.configure = sim_configure,
		.write = sim_write,
		.read = sim_read,
		.erase = sim_erase,
		.program = sim_program,
		.reset = sim_reset,
		.security = 0x55,
		.flags = F4_HELLO_USB_ADOPTED,
		.xread = sim_xread,
		.xerase = sim_xerase,
		.xprogram = sim_xprogram,
		.xsreg = sim_xsreg,
	};
	for (uint32_t i = 0; i < SPI_SIZE; i++) {
		spi[i] = (uint8_t)(i * 13u + (i >> 12));
	}
	for (uint32_t i = 0; i < sizeof(sreg); i++) {
		(&sreg[0][0])[i] = (uint8_t)(i * 29u + 7u);
	}
	stubeng_init(&eng, &port);
	uint8_t buf[4096];
	ssize_t n;
	while ((n = read(0, buf, sizeof(buf))) > 0) {
		tx_dead = false;	// the host sent again: replies go out again (f4stub_usb.c)
		stubeng_feed(&eng, buf, (uint32_t)n);
	}
	f = fopen(argv[2], "wb");
	if (f == NULL || fwrite(flash, 1, FLASH_SIZE, f) != FLASH_SIZE) {
		return 2;
	}
	fclose(f);
	char name[4096];
	snprintf(name, sizeof(name), "%s.spi", argv[2]);
	f = fopen(name, "wb");
	if (f == NULL || fwrite(spi, 1, SPI_SIZE, f) != SPI_SIZE) {
		return 2;
	}
	fclose(f);
	snprintf(name, sizeof(name), "%s.sreg", argv[2]);
	f = fopen(name, "wb");
	if (f == NULL || fwrite(sreg, 1, sizeof(sreg), f) != sizeof(sreg)) {
		return 2;
	}
	fclose(f);
	return 0;
}
