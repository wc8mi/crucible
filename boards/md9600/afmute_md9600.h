// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// MD-9600 amplifier mute drive: AF_SW (PB6) as TIM4 CH1 PWM (docs/spec/hardware-md9600.md 6.1). 0 % plays, 100 % holds
// the amplifier fully off, a duty between holds it part way off (click suppression: speaker_md9600.h)
#ifndef AFMUTE_MD9600_H
#define AFMUTE_MD9600_H

#include <stdint.h>

// TIM4 and the pin's alternate function, fully muted. Before it, and after md9600_af_off, the pin is a GPIO: high
// (muted) for any duty but 0
void md9600_af_init(void);
// The duty, percent (above 100 reads 100); from the next PWM period
void md9600_af_set(uint8_t pct);
// The duty last set, percent (debug link audio.mute_duty)
uint8_t md9600_af_duty_now(void);
// Fully off at once, from any context (power-off): the pin back to a GPIO, high
void md9600_af_off(void);

#endif
