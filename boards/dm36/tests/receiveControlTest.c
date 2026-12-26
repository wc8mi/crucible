// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 David Behnke
// Exercise shared receive routing and DMR receive recovery after transmit using a simulated RF state.
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include "platform.h"
#include "dm32.h"

static uint32_t irq_save(void) { return 0; }
static void irq_restore(uint32_t s) { (void)s; }
static uint32_t dac, dac_c;
#define hrc_irq_save irq_save
#define hrc_irq_restore irq_restore
#undef DAC_DATA_B
#define DAC_DATA_B dac
#undef DAC_DATA_C
#define DAC_DATA_C dac_c
#include "../../dm32/radio_dm32.c"

static uint16_t af, adc, rx_gate_word;
static bool end_beep, amplifier, mic_path, pa_vhf, pa_uhf;
static bool burst_armed, disarm_restores_rx;
static unsigned disarms, freq_writes, bw_writes, state_writes;
static uint16_t bandwidth;
static uint16_t rx_tone_value;

void fd6818_set_mode(fd6818_t *dev, fd6818_mode_t next)
{
	uint16_t table_af = next == FD6818_MODE_DMR ? 0x6943 : 0x6042;
	af = table_af;
	dev->air = FD6818_AIR_OFF;	// as the driver: every mode change ends the session's words
	if (end_beep) {
		assert(pcm_on);
		speaker_pcm(false);
		assert(af == table_af);
	}
}

void fd6818_set_air(fd6818_t *dev, fd6818_air_t air) { dev->air = (uint8_t)air; }
uint16_t fd6818_dmr_bw(const fd6818_t *dev)
{
	return dev->air == FD6818_AIR_C4FM && dev->variant->bw_c4fm != 0u ? dev->variant->bw_c4fm : dev->variant->bw_dmr;
}
void fd6818_af_mute(fd6818_t *dev, bool mute) { af = mute ? 0x6042 : 0x6142; }
void fd6818_write(fd6818_t *dev, uint8_t reg, uint16_t val)
{
	if (rf_b && reg == FD_REG_RX_GATE) {
		assert(val == FD_RX_GATE_OPEN || val == FD_RX_GATE_CLOSED);
		rx_gate_word = val;
		return;
	}
	assert(reg == 0x48 || (rf_b && (reg == FD_REG_CSS_A || reg == FD_REG_CSS_B)));
}
void fd6818_rx_sleep(fd6818_t *dev, bool sleep, fd6818_mode_t m) {}
void hrc7000_fm_idle(hrc7000_t *d) {}
void board_backlight_tx(bool tx) {}	// the display is not built in this test
void hrc7000_set_mic_gain(hrc7000_t *d, uint8_t db) {}	// Crucible: radio_dm32.c sets the FM and DMR mic levels
void hrc7000_dmr_enter(hrc7000_t *d, uint32_t bias, uint8_t gain) {}
void hrc7000_audio_bits(hrc7000_t *d, uint32_t set, uint32_t clear) {}
void hrc_audio_pcm_ring(hrc7000_t *d, bool on) {}
void hrc_pin_write(uint8_t pin, bool level)
{
	if (pin == PIN_AMP_EN) amplifier = level;
	if (pin == PIN_MIC_PATH) mic_path = level;
	if (pin == PIN_VHF_PA) pa_vhf = level;
	if (pin == PIN_UHF_PA) pa_uhf = level;
}
void hrc_dac_b_power(bool on) {}
void hrc_dmr_enter(void)	// as the glue with a session open and the RF off: the receive words, then the copy
{
	if (fd.variant != NULL) {	// the first tests attach no RF chip
		dmr_board.rx_resume();
	}
}
void hrc_dmr_leave(void) {}
void hrc_rfburst_disarm(void)
{
	disarms++;
	assert(burst_armed && !dmr_keyed);
	burst_armed = false;
	if (disarm_restores_rx) {
		fd.state = FD6818_STATE_RX;
		fd.freq_10hz = (synth_hz(rx_hz) + 5u) / 10u;
	}
}
bool hrc_rfburst_armed(void) { return burst_armed; }
uint8_t bf_cal_tx_center(void) { return 128; }
uint16_t bf_cal_modcal(uint32_t hz) { return 0; }

void hrc_adc_init(void) {}
void hrc_pin_in(uint8_t pin) {}
void hrc_pin_out(uint8_t pin, bool on) {}
uint32_t hal_millis(void) { return 0; }
uint16_t hrc_adc_read(uint8_t ch) { assert(ch == KNOB_ADC_CH); return adc; }

static uint32_t c7_regs[0x400];

static void test_mode_change(void)
{
	c7_regs[C7_RF_MODE / 4u] = HRC7000_RF_MODE_DEFAULT;
	fd.bus = &fd_bus.bus;
	rx_audio = true;
	set_mode(RADIO_MODE_DMR);
	assert((c7_regs[C7_RF_MODE / 4u] & C7_RF_MODE_AF_GAIN) == C7_AF_GAIN_A);
	set_mode(RADIO_MODE_FM);
	assert(c7_regs[C7_RF_MODE / 4u] == HRC7000_RF_MODE_DEFAULT);
	rf_b = true;	// the newer section keeps its start-up gain
	speaker_pcm(true);
	assert(af == 0x6042);
	end_beep = true;
	set_mode(RADIO_MODE_DMR);
	end_beep = false;
	assert(!pcm_on && af == 0x6943);
	assert(c7_regs[C7_RF_MODE / 4u] == HRC7000_RF_MODE_DEFAULT);
	speaker_pcm(true);
	speaker_pcm(false);
	assert(af == 0x6943);
	rf_b = false;
	speaker_pcm(true);
	end_beep = true;
	set_mode(RADIO_MODE_FM);
	end_beep = false;
	assert(!pcm_on && af == 0x6042);
	speaker_pcm(true);
	speaker_pcm(false);
	assert(af == 0x6142);
}

static void test_aprs_receive_mute(void)
{
	for (unsigned muted = 0; muted < 2; muted++) {
		vol_muted = muted;
		audio(true);
		assert(amplifier == !muted);
		aprs_listen_route(true);
		assert(amplifier == !muted && af == 0x6142);
		aprs_listen_route(false);
		assert(amplifier == !muted && af == 0x6142);
	}
	audio(false);
	aprs_listen_route(true);
	assert(!amplifier && af == 0x6142);
	aprs_listen_route(false);
	assert(!amplifier && af == 0x6042);
}

static void test_volume_knob(void)
{
	// Endpoints, calibration knots, interpolation on both slopes, and saturation above the last knot.
	static const struct { uint16_t raw; int percent; } points[] = {
		{ 0, 0 }, { 29, 12 }, { 43, 18 }, { 57, 25 }, { 86, 37 }, { 114, 50 }, { 178, 56 },
		{ 243, 62 }, { 387, 75 }, { 459, 81 }, { 532, 87 }, { 671, 99 }, { 672, 100 }, { 1023, 100 },
	};
	for (unsigned i = 0; i < sizeof(points) / sizeof(points[0]); i++) {
		adc = points[i].raw;
		assert(board_power.volume() == points[i].percent);
	}
	int previous = 0;
	for (adc = 0; adc <= 1023; adc++) {
		int now = board_power.volume();
		assert(now >= previous && now <= previous + 1 && now <= 100);
		previous = now;
	}
}

static void frames(int16_t level, unsigned n)
{
	int16_t pcm[VOCODER_FRAME_SAMPLES] = { 0 };
	pcm[7] = level;
	while (n-- > 0) {
		hrc_vocoder_rx_frame(pcm);
	}
}

static void test_dmr_amp_gate(void)
{
	vol_muted = false;
	audio(true);
	speaker_pcm(true);
	assert(amplifier);
	frames(-900, 3);
	frames(400, AMP_GATE_HOLD - 1u);
	assert(amplifier);
	frames(72, 1);
	assert(!amplifier);	// 300 ms of quiet frames
	frames(0, 50);
	assert(!amplifier);
	frames(-401, 1);
	assert(amplifier);	// the first speech frame
	frames(0, AMP_GATE_HOLD);
	assert(!amplifier);
	amp(AMP_SIDE, true);
	assert(amplifier);	// any other user keeps it on
	amp(AMP_SIDE, false);
	assert(!amplifier);
	speaker_pcm(false);
	speaker_pcm(true);
	assert(amplifier);	// the next call starts on
	frames(0, AMP_GATE_HOLD);
	assert(!amplifier);
	speaker_pcm(false);
	audio(false);
	assert(!amplifier);
	frames(0, AMP_GATE_HOLD);
	amp(AMP_BCAST, true);
	assert(amplifier);	// no call: the broadcast receiver is untouched
	amp(AMP_BCAST, false);
}

// Crucible's shared APRS gate and local microphone capture must survive the board routing hooks.
static void test_shared_receive_routes(void)
{
	mode = RADIO_MODE_FM;
	rf_b = true;
	transmitting = false;
	audio(false);
	assert(rx_gate_word == FD_RX_GATE_CLOSED);
	aprs_listen_route(true);
	assert(rx_gate_word == FD_RX_GATE_OPEN && !amplifier);
	transmitting = true;
	rx_gate();
	assert(rx_gate_word == FD_RX_GATE_CLOSED);
	transmitting = false;
	aprs_listen_route(false);
	assert(rx_gate_word == FD_RX_GATE_CLOSED);
	rf_b = false;
	mode = RADIO_MODE_DMR;
	speaker_source();
	assert(mic_path);
	pcm_mic_route(true);
	assert(mic_path);	// Mic test needs the same switch level as digital voice
	speaker_pcm(true);
	assert(mic_path);
	speaker_pcm(false);
	assert(mic_path);
	pcm_mic_route(false);
	assert(mic_path);
}

static const band_t test_bands[] = {
	{ .lo_hz = 136000000u, .hi_hz = 174000000u, .tx = true },
	{ .lo_hz = 400000000u, .hi_hz = 480000000u, .tx = true },
};
const board_t board = { .bands = test_bands, .band_count = 2 };
static const fd6818_variant_t test_variant = { .bw_dmr = 0x3048u, .bw_fm_12k5 = 0x2201u };

void fd6818_set_freq(fd6818_t *dev, uint32_t hz)
{
	assert(!burst_armed && !pa_vhf && !pa_uhf && dac == 0);
	freq_writes++;
	dev->state = FD6818_STATE_IDLE;
	dev->freq_10hz = (hz + 5u) / 10u;
}

void fd6818_set_bandwidth(fd6818_t *dev, uint16_t bw)
{
	bw_writes++;
	dev->bw_reg = bandwidth = bw;
}

void fd6818_set_state(fd6818_t *dev, uint16_t state)
{
	state_writes++;
	dev->state = state;
}

bool fd6818_receiving_at(const fd6818_t *dev, uint32_t hz)
{
	return dev->state == FD6818_STATE_RX && dev->freq_10hz == (hz + 5u) / 10u;
}

void fd6818_tx_audio(fd6818_t *dev, bool on) {}
void fd6818_set_rx_tone(fd6818_t *dev, fd6818_tone_t type, uint16_t val) { rx_tone_value = val; }
void fd6818_set_am(fd6818_t *dev, bool on) { dev->am = on; }
void hrc7000_fm_rx(hrc7000_t *d, bool wide) {}
void hrc7000_tx_tone_side(hrc7000_t *d, bool on) {}
void hal_delay_us(uint32_t us) {}
const hal_afsk_t hrc_afsk = { 0 };

static void prepare_tx_end(uint32_t receive_hz, uint32_t transmit_hz, uint32_t programmed_hz, uint16_t state)
{
	rx_hz = receive_hz;
	tx_hz = transmit_hz;
	rx_bw = RADIO_BW_12K5;
	have_rx = true;
	transmitting = true;
	trim_ppb = 0;
	asleep = false;
	dmr_keyed = burst_armed = disarm_restores_rx = false;
	pa_uhf = transmit_hz >= UHF_FROM_HZ;
	pa_vhf = !pa_uhf;
	dac = 100;
	fd.variant = &test_variant;
	fd.state = state;
	fd.freq_10hz = (programmed_hz + 5u) / 10u;
	fd.bw_reg = test_variant.bw_dmr;
	fd.air = FD6818_AIR_OFF;
	disarms = freq_writes = bw_writes = state_writes = 0;
}

static unsigned test_dmr_tx_returns_to_rx(void)
{
	const uint32_t uhf_rx = 443700000u;
	const uint32_t uhf_tx = 448700000u;
	const uint32_t vhf_rx = 146520000u;
	const int16_t uhf_trim = 10000;
	const int16_t vhf_trim = -5000;
	const struct {
		const char *label;
		uint32_t rx, tx, programmed;
		uint16_t state;
		bool armed, restores_rx, asleep, retune;
	} cases[] = {
		{ "healthy simplex", uhf_rx, uhf_rx, uhf_rx, FD6818_STATE_RX, false, false, false, false },
		{ "healthy split", uhf_rx, uhf_tx, uhf_rx, FD6818_STATE_RX, false, false, false, false },
		{ "quick release completes RX during disarm", uhf_rx, uhf_tx, uhf_tx, FD6818_STATE_TX, true, true, false, false },
		{ "split left on TX", uhf_rx, uhf_tx, uhf_tx, FD6818_STATE_TX, true, false, false, true },
		{ "split left idle at RX", uhf_rx, uhf_tx, uhf_rx, FD6818_STATE_IDLE, false, false, false, true },
		{ "aborted split on RX frequency in TX state", uhf_rx, uhf_tx, uhf_rx, FD6818_STATE_TX, false, false, false, true },
		{ "simplex left on TX", uhf_rx, uhf_rx, uhf_rx, FD6818_STATE_TX, false, false, false, true },
		{ "cross-band split with old TX trim", vhf_rx, uhf_tx, ref_trim_tune_hz(vhf_rx, uhf_trim),
		  FD6818_STATE_RX, false, false, false, true },
		{ "receiver asleep", uhf_rx, uhf_tx, uhf_rx, FD6818_STATE_RX, false, false, true, true },
	};
	unsigned failures = 0;
	mode = RADIO_MODE_DMR;
	for (unsigned i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
		prepare_tx_end(cases[i].rx, cases[i].tx, cases[i].programmed, cases[i].state);
		trim_ppb = cases[i].rx == vhf_rx ? vhf_trim : 0;
		dmr_keyed = burst_armed = cases[i].armed;
		disarm_restores_rx = cases[i].restores_rx;
		asleep = cases[i].asleep;
		dmr_tx_end();
		unsigned writes = cases[i].retune ? 1u : 0u;
		if (transmitting || asleep || pa_vhf || pa_uhf || dac != 0 || burst_armed || dmr_keyed ||
		    disarms != (unsigned)cases[i].armed || fd.state != FD6818_STATE_RX ||
		    fd.freq_10hz != (synth_hz(cases[i].rx) + 5u) / 10u ||
		    freq_writes != writes || bw_writes != writes || state_writes != writes ||
		    (writes && fd.bw_reg != test_variant.bw_dmr)) {
			printf("FAIL RX return: %s (state=%04x synthesizer=%u retunes=%u disarms=%u)\n",
			       cases[i].label, fd.state, (unsigned)fd.freq_10hz, freq_writes, disarms);
			failures++;
		}
	}
	return failures;
}

static void test_normal_tx_off(void)
{
	prepare_tx_end(443700000u, 448700000u, 443700000u, FD6818_STATE_RX);
	mode = RADIO_MODE_DMR;
	rx_tone = (subtone_t){ TONE_NONE, 0 };
	tx_off();
	assert(!transmitting && fd.state == FD6818_STATE_RX && freq_writes == 1 && fd.bw_reg == test_variant.bw_dmr);

	prepare_tx_end(443700000u, 448700000u, 448700000u, FD6818_STATE_TX);
	mode = RADIO_MODE_FM;
	rx_tone = (subtone_t){ TONE_CTCSS, 1000 };
	tx_off();
	assert(!transmitting && fd.state == FD6818_STATE_RX && fd.freq_10hz == 44370000u);
	assert(freq_writes == 1 && fd.bw_reg == test_variant.bw_fm_12k5 && rx_tone_value == 1000);
}

// The DM-36 reports fd6818_fm_sql_noise in FM (BOARD_FD6818_FM_SQL_RSSI 1, hardware-dm36.md 8.5): status() hands it
// each poll's noise register, strength and frequency and reports what it returns. The value itself is the shared
// driver's (fd6818Test.c test_fm_sql); here it is a stub that records its inputs. DMR keeps fd6818_noise
#if !BOARD_FD6818_FM_SQL_RSSI
#error "the DM-36 reports fd6818_fm_sql_noise: BOARD_FD6818_FM_SQL_RSSI must be 1 in boards/dm36/pins.h"
#endif
static uint16_t reg65, reg67;
uint16_t fd6818_read(fd6818_t *dev, uint8_t reg) { return reg == FD_REG_NOISE ? reg65 : reg == FD_REG_RSSI ? reg67 : 0; }
bool fd6818_tone_found(uint16_t r0c, fd6818_tone_t type) { (void)r0c; (void)type; return true; }
bool fd6818_rx_tone_ok(fd6818_t *dev, fd6818_tone_t type) { return true; }
uint8_t fd6818_noise_dev(const fd6818_t *dev, uint16_t r65, uint16_t r0c)
{
	(void)dev;
	(void)r0c;
	return fd6818_noise(r65);
}
#if CONFIG_AM_RX
bool fd6818_am_status(fd6818_t *dev, uint16_t r65, uint16_t r67, int16_t *rssi_dbm, uint8_t *noise) { return false; }
#endif
static unsigned fm_sql_calls, fm_sql_resets;
static uint16_t fm_sql_r65;
static int16_t fm_sql_dbm;
static uint32_t fm_sql_hz;
void fd6818_fm_sql_reset(fd6818_fm_sql_t *s) { fm_sql_resets++; }
uint8_t fd6818_fm_sql_noise(fd6818_fm_sql_t *s, uint16_t r65, int16_t rssi_dbm, uint32_t hz)
{
	fm_sql_calls++;
	fm_sql_r65 = r65;
	fm_sql_dbm = rssi_dbm;
	fm_sql_hz = hz;
	return (uint8_t)(200u - (r65 & 0xFFu));	// a value fd6818_noise never gives for these readings
}

static void test_fm_squelch_value(void)
{
	static const struct { uint8_t raw; int16_t dbm; } polls[] = {
		{ 75, -110 }, { 75, -110 }, { 50, -74 }, { 50, -74 }, { 8, -40 }, { 62, -95 },
	};
	mode = RADIO_MODE_FM;
	transmitting = false;
	rx_hz = 146520000u;
	for (unsigned i = 0; i < sizeof(polls) / sizeof(polls[0]); i++) {
		reg65 = (uint16_t)(0x4B00u | polls[i].raw);
		reg67 = (uint16_t)((polls[i].dbm + 160) * 2);
		radio_status_t st = { 0 };
		status(&st);
		assert(st.rssi_dbm == polls[i].dbm);
		assert(fm_sql_calls == i + 1u && fm_sql_r65 == reg65 && fm_sql_dbm == polls[i].dbm && fm_sql_hz == rx_hz);
		assert(st.noise == 200u - polls[i].raw);
	}
	assert(last_noise_raw == 62);	// the debug link's board.fd_noise_raw

	// DMR: fd6818_noise_dev, the FM value not asked
	mode = RADIO_MODE_DMR;
	radio_status_t st = { 0 };
	status(&st);
	assert(fm_sql_calls == 6u && st.noise == fd6818_noise_dev(&fd, reg65, 0));
	mode = RADIO_MODE_FM;
}

static const fd6818_regval_t setup_b_burst_rx[] = { { 0x30, 0xBFF1 } };
static const fd6818_variant_t setup_b = { .bw_dmr = 0x3048, .bw_c4fm = 0x3028, .bw_fm_12k5 = 0x2201,
	.burst_rx = setup_b_burst_rx, .burst_rx_n = 1 };
static const fd6818_variant_t setup_a = { .bw_dmr = 0x4048 };
static const air_profile_t p25 = { .shape = AIR_SHAPE_C4FM, .sym_rate = 4800 };
static const air_profile_t nxdn = { .shape = AIR_SHAPE_RRC, .sym_rate = 4800 };
static const air_profile_t phase2 = { .shape = AIR_SHAPE_HDQPSK, .sym_rate = 6000 };

// A session opened or closed with the RF off, as the glue does it: the profile noted, then its words written
static void session(const air_profile_t *p)
{
	unsigned writes = bw_writes;
	fd6818_air_t air = fd.air;
	dmr_board.rx_profile(p);
	assert(bw_writes == writes && fd.air == air);	// noting it writes nothing: the RF can be transmitting
	dmr_board.rx_resume();
}

static void test_receive_filter(void)
{
	assert(dmr_board.rx_profile == rx_profile && dmr_board.rx_resume == rx_resume);
	rf_b = true;
	fd.variant = &setup_b;
	fd.bw_reg = 0;
	set_mode(RADIO_MODE_DMR);
	have_rx = true;
	transmitting = false;
	assert(fd6818_dmr_bw(&fd) == 0x3048 && board_p25_rx_word() == 0x3028);
	session(&p25);
	assert(fd.bw_reg == 0x3028 && fd6818_dmr_bw(&fd) == 0x3028);
	session(NULL);
	assert(fd.bw_reg == 0x3048 && fd6818_dmr_bw(&fd) == 0x3048);
	// Other digital waveforms keep the DMR filter and write nothing
	bw_writes = 0;
	session(&nxdn);
	session(NULL);
	session(&phase2);
	session(NULL);
	assert(bw_writes == 0 && fd.bw_reg == 0x3048);

	// A session closing while suspended in FM must leave the FM filter alone
	session(&p25);
	set_mode(RADIO_MODE_FM);
	have_rx = true;
	bw_writes = 0;
	session(NULL);
	assert(bw_writes == 0 && fd6818_dmr_bw(&fd) == 0x3048);

	// A session still open after FM gets its words back with DMR mode, before the tune that follows
	set_mode(RADIO_MODE_DMR);
	session(&p25);
	set_mode(RADIO_MODE_FM);
	assert(fd.air == FD6818_AIR_OFF);
	fd.bw_reg = 0x3048;
	set_mode(RADIO_MODE_DMR);
	assert(!have_rx && fd.air == FD6818_AIR_C4FM && fd.bw_reg == 0x3028);

	// A retune during an open P25 session keeps the P25 filter, and DMR restores after close
	assert(rx_tune(438000000u, RADIO_BW_12K5, NULL, false, false));
	assert(fd.bw_reg == 0x3028);
	session(NULL);
	assert(fd.bw_reg == 0x3048);

	// Set-up A: P25 keeps its filter
	rf_b = false;
	fd.variant = &setup_a;
	set_mode(RADIO_MODE_FM);
	fd.bw_reg = 0x4048;	// the DMR table's
	set_mode(RADIO_MODE_DMR);
	bw_writes = 0;
	session(&p25);
	assert(bw_writes == 0 && fd6818_dmr_bw(&fd) == 0x4048 && board_p25_rx_word() == 0);
	session(NULL);
	assert(bw_writes == 0);
	rf_b = true;
	fd.variant = &setup_b;
	set_mode(RADIO_MODE_FM);
}

// tx_start's FM and power paths, not exercised by the P25 turnaround test below: stubs with the shared headers' types
bool bf_cal_valid(void) { return false; }
bool bf_cal_power_held(uint32_t hz, bf_cal_power_points_t *p) { (void)hz; (void)p; return false; }
uint8_t bf_cal_tx_byte(uint32_t hz, bf_cal_row_t row) { (void)hz; (void)row; return 0; }
void fd6818_fm_tx_prepare(fd6818_t *dev) { (void)dev; }
void fd6818_fm_tx_cal(fd6818_t *dev, uint8_t cal) { (void)dev; (void)cal; }
void hal_delay_ms(uint32_t ms) { (void)ms; }
void hrc7000_fm_tx(hrc7000_t *d, bool wide) { (void)d; (void)wide; }
void hrc7000_set_subtone(hrc7000_t *d, bool tx, hrc7000_tone_t type, uint16_t value)
{
	(void)d; (void)tx; (void)type; (void)value;
}
void hrc_rfburst_arm(void) { burst_armed = true; }
void pa_keyup_select(const pa_keyup_cfg_t *defaults) { (void)defaults; }
pa_keyup_t pa_keyup_plan(uint16_t d, uint16_t top, uint16_t ref)
{
	(void)d; (void)top; (void)ref;
	return (pa_keyup_t){ 0 };
}

// The driver's fd6818_dmr_burst_at as far as 0x43 goes (fd6818.c): a variant with burst tables (set-up B) writes only
// them, one without writes the receive bandwidth on the way back to RX
void fd6818_dmr_burst_at(fd6818_t *dev, bool tx, uint16_t rx_bw, uint32_t hz)
{
	(void)hz;
	if (!tx && dev->variant->burst_rx == NULL) {
		fd6818_set_bandwidth(dev, rx_bw);
	}
}

static void burst_wait(uint32_t us) { (void)us; }

// A P25 transmission on set-up B, through the board's own code. The TX entry in DMR mode (tx_start) and the set-up's
// final burst switch back to RX leave the DMR word or none; the session's word must be on the chip when the receive copy
// opens, after rx_resume. The core's tx_off (AIR_EV_TX_DONE, then a retune) and the RF task's burst_off and rx_resume are
// independent, so either may run first (hardware-dm36.md 8.6)
static void test_p25_tx_turnaround(void)
{
	const uint32_t hz = 443700000u;
	rf_b = true;
	fd.variant = &setup_b;
	set_mode(RADIO_MODE_DMR);
	rx_hz = hz;
	have_rx = true;
	transmitting = false;

	for (int core_first = 0; core_first < 2; core_first++) {
		for (int open = 0; open < 2; open++) {
			const uint16_t held = open ? 0x3028 : 0x3048;
			fd.bw_reg = 0x3048;
			session(open ? &p25 : NULL);
			assert(fd.bw_reg == held);
			assert(tx(hz, RADIO_BW_12K5, 0, NULL));
			assert(transmitting);
			disarm_restores_rx = false;
			if (core_first) {
				tx_off();	// AIR_EV_TX_DONE reached the core first
				assert(!transmitting && fd.state == FD6818_STATE_RX && fd.bw_reg == held);
				burst_off(burst_wait);	// the RF task, later
				dmr_board.rx_resume();
			} else {
				burst_off(burst_wait);
				assert(transmitting);	// the core's tx_off is still to come
				dmr_board.rx_resume();
				assert(fd.bw_reg == held);
				tx_off();
				assert(!transmitting && fd.state == FD6818_STATE_RX);
			}
			assert(fd.bw_reg == held);
			// Closed under a transmission: nothing written before the RF is off, then the DMR word
			assert(tx(hz, RADIO_BW_12K5, 0, NULL));
			bw_writes = 0;
			dmr_board.rx_profile(NULL);
			assert(bw_writes == 0);
			burst_off(burst_wait);
			dmr_board.rx_resume();
			assert(fd.bw_reg == 0x3048 && fd.air == FD6818_AIR_OFF);
			tx_off();
			assert(fd.bw_reg == 0x3048);
		}
	}
	set_mode(RADIO_MODE_FM);
}

int main(void)
{
	modem.regs = c7_regs;
	test_fm_squelch_value();
	test_mode_change();
	test_aprs_receive_mute();
	test_volume_knob();
	test_dmr_amp_gate();
	test_shared_receive_routes();
	test_receive_filter();
	test_p25_tx_turnaround();
	puts("receiveControlTest: FM squelch value, mode change, APRS receive mute, volume knob, DMR amp gate and P25 receive filter passed");
	unsigned failures = test_dmr_tx_returns_to_rx();
	test_normal_tx_off();
	printf("receiveControlTest: %u TX return failures\n", failures);
	return failures != 0;
}
