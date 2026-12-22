<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
<!-- Copyright (c) 2026 David Behnke -->
# DCS startup offset and the MD-9600 scan tone probe (u254)

Source: RadioFoundry #2113 ("MD-9600: 800 ms scan tone probe"), checked against Crucible `18d54cbfc`. The pull request
holds two changes. Crucible takes the first and leaves the second open until a bench measures it.

## 1. DCS startup offset (taken)

The software DCS slicer (`drivers/rf/subaudio/subaudio_rx.c`) used a 0.4 s DC tracker that started at the first
sample. A retune leaves a coupled input offset at the start, and the tracker needed its whole time constant to lose
it, so a code often locked only after 1.1 s. The DC now starts as the mean of the input so far (`dc_n`, up to the time
constant), then tracks as before. No dwell or probe value changes.

Every board that links `drivers/rf/subaudio` shares the decoder (read the list from `boards/*/board.mk`).

Test: `subaudioDspTest` `test_dcs_start_offset` (every code, both signs of a 900-count start offset, lock under 0.7 s).
Without the change it fails 208 checks; with it, none. This is a DSP test on synthetic signals only. It does not show a
lock on a radio.

## 2. MD-9600 probe, 350 vs 800 ms (not changed)

RadioFoundry sets `RADIO_SCAN_FM_PROBE_MS=800` in the MD-9600's `board.mk`. Crucible's default is 350 ms and its
`board.mk` sets none. What the code shows:

| Fact | Where |
|---|---|
| A stop with a carrier and no tone match lasts dwell + probe from the retune: 150 + 350 = 500 ms now, 150 + 800 = 950 ms at 800 | `core/radio/scan.c` `SCAN_PH_PROBE`; `scanProbeCostTest` |
| Empty stops and toneless FM channels keep the dwell (150 ms) at either value | same test |
| A CTCSS RX tone already gets 700 ms from the retune on every radio (`RADIO_SCAN_CTCSS_MIN_MS`), so the probe is 550 ms for CTCSS today. 800 would make that 950 ms | `radio_sm.c` `scan_config` |
| Only a DCS channel is left with 500 ms from the retune. RadioFoundry's bench saw DCS lock at 0.6 to 0.8 s after the offset fix | #2113 |
| Quick Watch builds its scan configuration with the same probe (`scan_config(sm, SCAN_QUICK, ...)`), so a longer probe also lengthens each Quick Watch stop that sees a carrier without its tone | `radio_sm.c`, `quickwatch_start` |

So 800 ms would cost +450 ms on each stop where a carrier has the wrong or no tone (co-channel or interference, a
repeater with another tone), on zone scan and on Quick Watch, and gives CTCSS a longer wait it already has at 700 ms.
The benefit is for DCS only. A DCS-only minimum, like `RADIO_SCAN_CTCSS_MIN_MS`, would reach the benefit without the
cost for CTCSS, but it is a new behavior, so it is not made here without a measurement.

Decision: no probe change in this pull request. An unmeasured slowdown is not taken, and the DCS offset fix alone
(about 1.1 s to under 0.7 s for a lock) may already be enough.

## Open bench work (not done)

Not run: no radio was touched. On an MD-9600 on the SDR bench, with this build:

1. DCS 023 at 300 Hz sub-audio deviation, zone of a DCS channel and a toneless one on another frequency: does the scan
   hold the DCS channel on its first pass? Ten trials, record the hold time (RadioFoundry's after-fix figure: 0.6 to
   0.8 s). `python3 -m pytest tests/hil -k test_scan_stops_on_narrow_tone` has no such test here yet; RadioFoundry's
   `test_scan_stops_on_narrow_tone[ctcss|dcs]` in #2113 can be taken for it.
2. If DCS holds below 500 ms of probe at least 9 of 10: leave 350. If it misses at 350 ms: measure 450, 550, 650 ms
   before 800, and consider a DCS-only minimum.
3. Zone scan per-channel time with a wrong-tone carrier on one channel, before and after, from `scan.t_same` and
   `scan.t_change` over the debug link.
4. Quick Watch (u247): pass time over the pinned channels with the same wrong-tone carrier, before and after.
5. A DCS carrier opens its channel on the other radios that link the software decoder (Check `boards/*/board.mk`).
