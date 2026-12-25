// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// The board's own key scan (input_dm32.c, unchanged) on simulated pins, for a test that follows a press from the PTT
// line to the transmitter: radioFeaturesTest built with BOARD_KEY_LINE
#include "dm32.h"
#include <pins.h>
#include "platform.h"
#include "hal_time.h"

static struct {
	bool ptt_low, key_low, row0_low, keyed, sound;
	uint32_t flagged, now, diplex2;
} line_sim;

static bool sim_pin_read(uint8_t pin)
{
	if (pin == PIN_PTT) {
		return !line_sim.ptt_low;
	}
	return !(pin == PIN_KEY_COL1 && line_sim.key_low && line_sim.row0_low);	// the key in the first row and column
}

void hrc_pin_write(uint8_t pin, bool level)
{
	if (pin == PIN_KEY_ROW0) {
		line_sim.row0_low = !level;
	}
}
void hrc_pin_out(uint8_t pin, bool level) { hrc_pin_write(pin, level); }
void hrc_pin_in(uint8_t pin) { (void)pin; }
void hrc_pin_irq(uint8_t pin, bool on, bool both, bool rising) { (void)pin; (void)on; (void)both; (void)rising; }
void hrc_irq_enable(uint8_t source, bool on) { (void)source; (void)on; }
uint32_t hrc_gpio_pending(uint32_t bank) { (void)bank; return 0; }
void hrc_gpio_ack(uint32_t bank, uint32_t bits) { (void)bank; (void)bits; }
void hrc_gpio_watch_register(const hrc_gpio_watch_t *w) { (void)w; }
void hrc_gpio_watch_scan(void) { }
void hrc_gpio_watch_stats(hal_encoder_stats_t *st) { (void)st; }
uint32_t hrc_host_uart_line_errors(void) { return line_sim.flagged; }
bool hrc_host_uart_last_rx(uint32_t *ms) { (void)ms; return false; }	// no host on the cable
bool hrc_host_uart_last_tx(uint32_t *ms) { (void)ms; return false; }
bool dm32_radio_transmitting(void) { return line_sim.keyed; }
bool dm32_amp_own_sound(void) { return line_sim.sound; }
void dm32_lcdbus_lock(void) { }
void dm32_lcdbus_unlock(void) { }

// The registers platform.h reaches directly, and the test's clock
#undef IO_DIPLEX2
#define IO_DIPLEX2		line_sim.diplex2
#define hrc_pin_read		sim_pin_read
#define hrc_irq_save()		0u
#define hrc_irq_restore(s)	((void)(s))
#define hal_delay_us(us)	((void)(us))
#define hal_millis()		line_sim.now
#include "../input_dm32.c"

// One scan of the input task: the line as the test has it, and what the board then says of the key
bool board_key_line_scan(bool ptt_low, uint32_t flagged, bool sound, bool keyed, bool other_key, uint32_t now, bool *unsure)
{
	line_sim.ptt_low = ptt_low;
	line_sim.flagged = flagged;
	line_sim.sound = sound;
	line_sim.keyed = keyed;
	line_sim.key_low = other_key;
	line_sim.now = now;
	uint32_t keys = dm32_input.scan();
	*unsure = dm32_input.ptt_unsure();
	return (keys & (1u << KEY_PTT)) != 0;
}
