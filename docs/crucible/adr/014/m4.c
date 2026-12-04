// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// u138: decode cost on a Cortex-M4 (QEMU mps2-an386, -icount shift=0: SysTick counts executed instructions at a
// fixed ratio, calibrated below with a loop of known length). Prints instructions per lookup, average and worst.
#include <stdint.h>
#include <string.h>
#include "dec.c"

#define SYST_CSR (*(volatile uint32_t *)0xE000E010)
#define SYST_RVR (*(volatile uint32_t *)0xE000E014)
#define SYST_CVR (*(volatile uint32_t *)0xE000E018)

static void sh_write0(const char *s)
{
	register int r0 __asm__("r0") = 4;
	register const char *r1 __asm__("r1") = s;
	__asm__ volatile("bkpt 0xab" : "+r"(r0) : "r"(r1) : "memory");
}

static void sh_exit(void)
{
	register int r0 __asm__("r0") = 0x18;
	register int r1 __asm__("r1") = 0x20026;
	__asm__ volatile("bkpt 0xab" : "+r"(r0) : "r"(r1) : "memory");
}

static void put_u(uint32_t v)
{
	char b[12];
	int i = 11;
	b[i] = 0;
	do {
		b[--i] = (char)('0' + v % 10);
		v /= 10;
	} while (v);
	sh_write0(b + i);
}

static uint32_t now(void) { return SYST_CVR; }
static void start(void) { SYST_RVR = 0xFFFFFF; SYST_CVR = 0; SYST_CSR = 5; }
static uint32_t elapsed(uint32_t t0) { return (t0 - SYST_CVR) & 0xFFFFFF; }

__attribute__((noinline)) static void known_loop(uint32_t n)
{
	__asm__ volatile("1: subs %0, #1\n bne 1b" : "+r"(n));	// 2 instructions an iteration
}

typedef unsigned (*dec_fn)(const lang_t *, unsigned, char *, unsigned);

static char out[160];

static void bench(const char *name, dec_fn f, const lang_t *t, unsigned n, uint32_t per_kinsn)
{
	// every key once, then the worst single key, each timed alone
	uint32_t total = 0, worst = 0;
	unsigned worst_id = 0;
	for (unsigned id = 0; id < n; id++) {
		uint32_t t0 = now();
		f(t, id, out, sizeof out);
		uint32_t e = elapsed(t0);
		total += e;
		if (e > worst) {
			worst = e;
			worst_id = id;
		}
	}
	sh_write0(name);
	sh_write0(": avg ");
	put_u((uint32_t)((uint64_t)total * 1000u / per_kinsn / n));
	sh_write0(" insns, worst ");
	put_u((uint32_t)((uint64_t)worst * 1000u / per_kinsn));
	sh_write0(" (key ");
	put_u(worst_id);
	sh_write0(")\n");
}

int main(void)
{
	start();
	uint32_t t0 = now();
	known_loop(100000);
	uint32_t cal = elapsed(t0);	// ticks for 200000 instructions (+ a few)
	uint32_t per_kinsn = cal / 200u;	// ticks per 1000 instructions
	sh_write0("calibration: ");
	put_u(cal);
	sh_write0(" ticks for 200000 instructions\n");
	const unsigned N[] = { EN_N, ES_N };
	const char *names[] = { "en", "es" };
	for (int l = 0; l < 2; l++) {
		sh_write0(names[l]);
		sh_write0("\n");
		bench("  lookup (today)", dec_look, &langs[l], N[l], per_kinsn);
		bench("  raw (today, copied)", dec_raw, &langs[l], N[l], per_kinsn);
		bench("  bpe", dec_bpe, &langs[l], N[l], per_kinsn);
		bench("  huf", dec_huf, &langs[l], N[l], per_kinsn);
	}
	sh_exit();
	for (;;)
		;
}

extern uint32_t _estack;
void Reset_Handler(void)
{
	extern uint32_t _sidata, _sdata, _edata, _sbss, _ebss;
	uint32_t *s = &_sidata, *d = &_sdata;
	while (d < &_edata)
		*d++ = *s++;
	for (d = &_sbss; d < &_ebss; d++)
		*d = 0;
	main();
}
__attribute__((section(".isr_vector"))) const void *vectors[] = { &_estack, Reset_Handler };
