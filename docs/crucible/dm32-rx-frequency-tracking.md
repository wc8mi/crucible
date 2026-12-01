<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
<!-- Copyright (c) 2026 David Behnke -->

# DM-32UV repeater frequency tracking

The DM-32UV can retune its receiver in 10 Hz steps. It has two plausible ways to find the center of a DMR repeater's
signal. The FD6818 has built-in automatic frequency control (AFC). For a signed offset in Hz during normal DMR
reception, the HR_C7000's `PHASE_OUT` register is the first thing to measure. Its response to known carrier offsets
on this radio still needs a bench test. [FD6818 driver](../../drivers/rf/fd6818/fd6818.c),
[FD6818 programming guide, p. 49](https://www.scribd.com/document/919618380/index-php),
[HR_C7000 user manual, §9.2.2.10](https://www.connectsystems.com/products/top/radios/CS120D/HR_C7000%20Document%202.pdf#page=283).

## What the receiver can tell us

| Path | What the sources establish | What to measure |
|---|---|---|
| FD6818 AFC | `0x73[4]` disables AFC and `0x73[13:11]` selects the range. The guide lists approximately 188 Hz to 2.2 kHz in narrowband and twice those ranges in wideband. `0x0C[8]` reports saturation. The guide gives no signed correction readback. Setup A leaves `0x73` at its reset value. Setup B writes `0x6681`, which would enable about 550 Hz in narrowband if the documented fields match the part. DMR entry leaves the word alone in both setups. [Programming guide, p. 49](https://www.scribd.com/document/919618380/index-php), [setup A](../../drivers/rf/fd6818/fd6818.c), [setup B](../../drivers/rf/fd6818/fd6818_setup_b.c). | Read back `0x73` on both setups. Compare DMR decode performance with AFC enabled and disabled to see whether the chip already tracks small offsets and whether it helps acquisition. |
| HR_C7000 `PHASE_OUT` | The FD6818 feeds demodulated FM to the HR_C7000 in DMR mode. The modem reports signed 14-bit input extrema in bits 29:16 and 13:0 of register `0x11000128`. An input DC bias also moves their midpoint. A related board measured a temporary midpoint shift and lost sync just after its RF state transition. The modem's `RX_IF_FREQ` setting applies to IF input. [HR_C7000 user manual, §8.2.3 and §9.2.2.10](https://www.connectsystems.com/products/top/radios/CS120D/HR_C7000%20Document%202.pdf#page=275), [modem spec](../spec/modem-hrc7000.md#21-mode-and-rf-interface), [related-board measurement](../spec/hardware-dm1801pro.md#10-open-items). | Check whether the midpoint follows positive and negative carrier offsets, how quickly the extrema refresh, and how gain, bias, audio coupling, AFC, and retunes affect the reading. |
| Discriminator samples | The 8 kHz FM receive copy exposes discriminator samples through `hal_baseband` and the debug link with `CONFIG_AIR_RAW`. The modem glue pauses native DMR while the tap owns the chip. Its counts per kHz are unknown. The existing soft modem already fits a level and intercept against known sync symbols. [Modem spec, §10](../spec/modem-hrc7000.md#10-air-interface-provider), [debug link, §3.28](../spec/debuglink.md#328-air), [soft modem](../../core/air/air_softmodem.c). | If `PHASE_OUT` is ambiguous, capture the same stimulus with `rfoundry_debug.py air tap` and fit the known repeater sync pattern offline. Check whether the tap preserves enough of the DC shift to recover the offset. |

DMR uses four nominal symbol-center deviations of ±648 Hz and ±1944 Hz. With a stable, DC-preserving discriminator,
a carrier offset shifts the levels together. For raw samples, fit a gain and an intercept to the known base-station
voice or data sync waveform. The known pattern avoids assuming that arbitrary traffic is balanced between positive
and negative symbols. [ETSI TS 102 361-1 V2.7.1, §9.1.1 and §10.2.2](https://www.etsi.org/deliver/etsi_ts/102300_102399/10236101/02.07.01_60/ts_10236101v020701p.pdf).

Both DMR setups clear `0x7E[6]`, which the FD6818 guide describes as the RX DC filter bypass. The setups also differ in
how they route the demodulated audio. Measure whether a held RF offset shifts the midpoint continuously or only for a
short time. A transient response would limit its use for tracking. The guide's example DMR bypass setup disables AFC,
so compare both settings on the actual receive path. [FD6818 programming guide, pp. 38 and 68](https://www.scribd.com/document/919618380/index-php),
[setup A](../../drivers/rf/fd6818/fd6818.c), [setup B](../../drivers/rf/fd6818/fd6818_setup_b.c).

## First bench experiment

1. Build with `CONFIG_RX_CARRIER_DIAG=y` and read `rfoundry_debug.py view --section air --prefix rxcarrier.` during
   DMR reception. The view reports signed `PHASE_OUT` extrema sampled at a deframe, with the sample's age. Log the
   repeater sync, color code, signal strength, and decode counters alongside it. The general SoC register command's
   window ends at `0x1100005F`. The FD6818 register hook can read `0x73` and `0x0C`.
   [Register window](../../platform/hrc7000/mem_window.h), [DMR view](../../core/debuglink/debuglink_view_dmr.c),
   [Carrier view](../spec/debuglink.md#37-get_view), [RF register hook](../../boards/dm32/radio_dm32.c).
2. Keep the handset in receive and the programmed channel fixed. Feed a reference-checked DMR downlink at zero and at
   signed offsets such as ±250, ±500, ±1000, and ±2500 Hz. Record the midpoint `(max + min) / 2` and span `max - min`
   while it decodes. Repeat each point at two or more levels, through carrier starts and stops, and then with the two
   AFC settings. The existing ±500 Hz and ±2500 Hz RX tests already provide offset stimuli and voice counter checks.
   The bench source runs under the repository's `--allow-rf` rules. [Existing HIL tests](../../tests/hil/test_dmr_audio_smoke.py),
   [HIL setup](../../tests/hil/README.md).
3. Fit `midpoint = zero_midpoint + slope * offset_hz` for each RF setup. Validate on held-out offsets and real repeater
   traffic. Check for a consistent sign and a usable error band across signal levels, known repeaters, and after RF
   state changes. Reject stale, clipped, and implausibly narrow spans. Use confirmed base-station bursts on the
   configured color code when fitting a repeater. A deframe alone only qualifies a raw sample. If AFC flattens the
   midpoint response, compare decode performance with AFC alone before adding a second loop.
   [DMR receive retune timing](../spec/gotchas.md#17-scan),
   [ETSI synchronization, §9.1.1](https://www.etsi.org/deliver/etsi_ts/102300_102399/10236101/02.07.01_60/ts_10236101v020701p.pdf#page=92).
4. If the estimate is repeatable, try a bounded RX offset in RAM for the current repeater channel. Accumulate several
   consistent readings and update at a safe idle boundary using the radio task's tuning path. Rate-limit the changes,
   use a deadband, expire stale estimates, and clear on channel or mode change. Compare decode and dropout rates against
   the fixed-frequency run. The current retune enters RF idle and needs DMR receive state reset, so repeated retunes
   during speech can cost bursts. A signal that never acquires sync would need a separate acquisition experiment, such
   as a bounded RX sweep scored by valid base-station bursts. [DM-32UV tuning path](../../boards/dm32/radio_dm32.c),
   [FD6818 frequency programming](../../drivers/rf/fd6818/fd6818.c), [retune guidance](../spec/gotchas.md#17-scan).

An off-air first pass can use a strong active repeater and step the handset's receive frequency above and below nominal.
The repeater acts as a common source for measuring the slope and settling, with its absolute offset still unknown.

## Other receive paths

| Receive path | Coverage and evidence |
|---|---|
| HR_C7000 native DMR | The diagnostic also runs on the DB25-D PRO. Its high-side conversion can invert the RF slope. An earlier AF setup recorded a saturated phase span, so check the midpoint and span on the current setup before using them. [DB25-D PRO hardware](../spec/hardware-db25d.md) |
| HR_C6000 physical layer | The MD9600, DM-1701, and MD-UV380 can sample P25's sync symbol levels before software DC removal. The debug view reports the average of each polarity separately, so unequal counts of positive and negative symbols do not bias the midpoint. The modem spec gives about 11 counts/kHz as a starting scale. Measure the slope on the radio's own receive chain. The MD9600 uses opposite IF injection on VHF and UHF, so test both. [PHY records](../spec/modem-hrc6000.md#102-receive), [MD9600 hardware](../spec/hardware-md9600.md) |
| HR_C6000 native DMR | The vendor's FSK error/EVM statistic measures modulation quality and has no documented signed carrier-error encoding. The PHY symbol records require the modem to leave native DMR. [HR_C6000 user manual](https://www.scribd.com/document/807429233/HR-C6000-Updated-Chinese-Translated-English), [VIAVI DMR measurements](https://www.viavisolutions.com/en-uk/literature/option-manual-3900-series-digital-radio-test-set-dmr-discontinued-manuals-user-guides-en.pdf#page=42) |
| FM, AM, and software-demodulated modes | The diagnostic needs a receive path that retains the DC shift caused by a held carrier offset. The MD9600's ordinary MCU FM capture subtracts a moving mean. A hardware AFC range or saturation flag alone does not give a signed offset. The FM copy and the soft modem's sync fit are candidates for a separate measurement of DC retention on each receive chain. [MD9600 capture](../../boards/md9600/disc_md9600.c), [AT1846S guide](https://www.opengd77.com/downloads/datasheets/AT1846S/AT1846S-ProgrammingGuide-1.4.pdf), [Soft modem](../../core/air/air_softmodem.c) |

For the MD9600's first test, use a P25 Phase 1 signal and the same offset steps as the DMR test. Capture several fresh
`sync-levels-q4` samples at each offset while the signal decodes. Divide their raw midpoint by 16 for discriminator
counts, then fit counts per Hz from the known stimulus. Repeat at two signal levels and after holding an offset to see
whether the response settles or disappears. The existing P25 RX bench test provides a source of P25 frames.
[P25 bench test](../../tests/hil/test_p25.py), [Bench setup](../../tests/hil/README.md).

## Channel correction and oscillator calibration

If a repeater's measured center is 500 Hz above the receiver's current center, move RX up by 500 Hz. At 440 MHz
that is about +1.14 ppm. The existing **Freq trim** setting expresses a fraction of frequency and applies it to the
FD6818's programmed frequency for RX, FM TX, and DMR TX while retaining the factory oscillator bias. The hardware
notes measured a 4.4 kHz carrier change for 10 ppm at 440 MHz. Keep a repeater lock in RX Hz and use a known frequency
reference for any whole-radio calibration.
A single downlink gives the difference between two radios, and ETSI permits ±1 ppm of base-station transmit error in
the 300–600 MHz band. The handset's GPS hookup is documented as NMEA over UART, with no documented PPS-to-RF reference
path. [DM-32UV frequency setting](../spec/hardware-dm32.md#83-frequency-band-state-bandwidth),
[GPS wiring](../spec/hardware-dm32.md#12-gps),
[Freq trim implementation](../../core/radio/ref_trim.h),
[ETSI transmit frequency error, §10.1.3](https://www.etsi.org/deliver/etsi_ts/102300_102399/10236101/02.07.01_60/ts_10236101v020701p.pdf#page=112).
