<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
<!-- Copyright (c) 2026 David Behnke -->
# DCS startup offset and the MD-9600 scan tone probe (u254)

Source: RadioFoundry #2113 ("MD-9600: 800 ms scan tone probe"), checked against Crucible `18d54cbfc`. The pull request
holds two changes. Crucible takes the first and keeps the second at its default (350 ms) until a bench measures it.
Nothing here was run on a radio.

## 1. DCS startup offset (taken)

The software DCS slicer (`drivers/rf/subaudio/subaudio_rx.c`) tracked its DC with a 1024 sample time constant (about
0.4 s), starting at the first sample. RadioFoundry reports that a retune's coupled input offset took that time
constant to lose, and a code often locked only after 1.1 s on its bench (not reproduced here). The DC now starts as
the mean of the input so far (`dc_n`, up to the time constant), then tracks as before. No dwell or probe value changes.

Who runs the decoder. Only `subaudio_rx_feed` callers use the change, and a search of `boards/`, `platform/`,
`drivers/` and `core/` finds two:

| Caller | Board that builds it | In `crucible.toml [radios]` |
|---|---|---|
| `boards/md9600/subtone_md9600.c` | `md9600` | Yes |
| `boards/md380/subtone_md380.c` | `md380` | No (in the tree, not shipped) |

Other boards list `drivers/rf/subaudio` in `board.mk`, and `dm1701` and `mduv380` build `boards/uv380_family`, but none
of them calls `subaudio_rx_*` (they use the Golay word or a chip's own tone detector). The change therefore reaches
the MD-9600 among Crucible's radios. It was built for `md9600` and `mduv380`; the second is a build check only.

Test: `subaudioDspTest` `test_dcs_start_offset` (every one of 104 codes, both signs of a 900 count start offset, first
match under 0.7 s). Without the driver change it fails 208 checks; with it, none. The detector's own first match,
before the core's tone debounce, still comes at or after 0.5 s in 26 of the 208 synthetic fixtures (the test prints
and checks the count). That counts fixtures. It gives no rate for a live signal, and a live lock is not shown.

## 2. MD-9600 probe, 350 vs 800 ms (not changed)

RadioFoundry sets `RADIO_SCAN_FM_PROBE_MS=800` in the MD-9600's `board.mk`. Crucible's default is 350 ms and its
`board.mk` sets none. `scanProbeCostTest` runs the scan state machine over four stops in a row with a zone scan's and
Quick Watch's configuration (`scan_config`: a 25 ms settle, one quiet poll, a 150 ms dwell, polls every 25 ms from the
retune). Its inputs for a carrier whose tone has not matched (not active, carrier heard) are what `scan_service`
(`radio_sm.c`) would pass; `scan_service` is not run, so these are hypothetical timings of `scan_poll`, not a
radio's:

| Stop | 350 ms probe | 800 ms probe |
|---|---|---|
| DCS RX tone, carrier without the tone | 500 ms | 950 ms (+450) |
| CTCSS RX tone, carrier without the tone (`scan_config` raises the probe to reach `RADIO_SCAN_CTCSS_MIN_MS`, 700 ms from the retune, so 550 ms) | 700 ms | 950 ms (+250) |
| Empty channel with the early exit (one quiet poll past the 25 ms settle) | 25 ms | 25 ms |
| Empty channel without the early exit | 150 ms | 150 ms |

A toneless FM carrier that opens the squelch is active: the scan holds it, probe or not (the test checks that no next
stop comes). The probe starts only while a carrier is heard and not active, so empty stops are the same at either
value. VFO scan and dual watch keep a 50 ms settle and two quiet polls ([radio_sm.h](../../core/radio/radio_sm.h)),
and are not covered here.

The debug link's `scan.t_same` and `scan.t_change` (`scan_t.times`) count only stops left from LISTEN with nothing
heard, so they never include a probed stop (the test checks this). A bench needs its own per-stop observation.

Quick Watch builds its scan configuration with the same probe (`scan_config(sm, SCAN_QUICK, ...)`) and the same
settle, so the same stop times follow from the code. It was not run in the emulator or on a radio.

What follows from the code: 800 ms adds 250 to 450 ms to each such stop, on zone scans and Quick Watch, and the
benefit is for DCS (CTCSS already waits 700 ms from the retune). Whether DCS misses at 350 ms on a radio is not
known. A DCS-only minimum like `RADIO_SCAN_CTCSS_MIN_MS` would be a new behavior, so it is not made here without a
measurement. Decision: no probe change in this pull request.

Fixture limitation: `subaudioDspTest` feeds the decoder at 2613 Hz (the MD-380's ADC rate per channel). The MD-9600
decoder runs at 2287 Hz (`subtone_md9600.c`), so the 26 of 208 count and the sub-0.7 s result are for 2613 Hz
synthetic signals and are not an MD-9600 measurement.

## Open bench work (not done)

1. MD-9600 on the SDR bench, DCS 023 at 300 Hz sub-audio deviation, a zone of a DCS channel and a toneless one on
   another frequency. Log every channel change with its time and the scan phase (`scan_phase` from the view, polled
   at 100 ms or faster), and the hold time. Report the first pass over the DCS channel (the first visit after the
   carrier starts) apart from later visits: a later visit retunes from a different state and may lock sooner or
   later. Ten trials. RadioFoundry's `test_scan_stops_on_narrow_tone[ctcss|dcs]` (#2113) can be taken for this; it is
   not in this tree.
2. If DCS holds on the first pass in at least 9 of 10 at 350 ms, leave it. If not, measure 450, 550 and 650 ms before
   800 ms, and consider a DCS-only minimum.
3. Zone scan with a wrong-tone carrier on one channel, before and after a probe change: the same log, giving the time
   from each retune to the next one (`scan.t_same` leaves probes out).
4. The same log for Quick Watch (u247) over its pinned channels.
