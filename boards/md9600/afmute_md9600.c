// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// MD-9600 amplifier mute drive (afmute_md9600.h). TIM4 is otherwise unused on this board. It runs at the backlight's
// carrier (TIM8, display_md9600.c): the APB1 timer clock (72 MHz) / 10 / 256, about 28 kHz, far above audio.
#include "config.h"
#include "md9600.h"
#include "pins.h"
#include "afmute_md9600.h"

#define AF_PSC		9u
#define AF_ARR		255u

static volatile uint8_t duty_now = 100u;
static volatile bool pwm;	// the pin is TIM4's

void md9600_af_init(void)
{
	RCC->APB1ENR |= RCC_APB1ENR_TIM4EN;
	(void)RCC->APB1ENR;
	TIM4->CR1 = 0;
	TIM4->PSC = AF_PSC;
	TIM4->ARR = AF_ARR;
	TIM4->CCR1 = AF_ARR + 1u;	// always high: muted, as the GPIO was
	TIM4->CCMR1 = (TIM4->CCMR1 & ~(TIM_CCMR1_OC1M | TIM_CCMR1_CC1S)) | (6u << TIM_CCMR1_OC1M_Pos) | TIM_CCMR1_OC1PE;
	TIM4->CCER |= TIM_CCER_CC1E;
	TIM4->EGR = TIM_EGR_UG;
	TIM4->CR1 = TIM_CR1_ARPE | TIM_CR1_CEN;
	duty_now = 100u;
	stm32_pin_af(PIN_PORT(PIN_AF_MUTE), PIN_MASK(PIN_AF_MUTE), GPIO_AF2_TIM4, false, GPIO_NOPULL);
	pwm = true;
}

void md9600_af_set(uint8_t pct)
{
	if (pct > 100u) {
		pct = 100u;
	}
	duty_now = pct;
	if (!pwm) {
		PIN_WRITE(PIN_AF_MUTE, pct != 0);
		return;
	}
	// PWM mode 1: high while the count is below CCR1. 0 is always low (playing), ARR + 1 always high
	TIM4->CCR1 = pct >= 100u ? AF_ARR + 1u : (uint32_t)pct * (AF_ARR + 1u) / 100u;
}

uint8_t md9600_af_duty_now(void)
{
	return duty_now;
}

void md9600_af_off(void)
{
	pwm = false;
	duty_now = 100u;
	PIN_OUT(PIN_AF_MUTE, true);
}
