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

Downstream correction: RadioFoundry #2113 counts the first sample twice (`dc_n` is 1 at the first sample and then
incremented before use), so the second sample weighs 1/3, not 1/2. Crucible counts it once: 900 then 0 gives a DC of
450 over a count of 2, not 600 over 3 (`test_dcs_dc_mean`; the upstream counting fails 7 of its checks).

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
match under 0.7 s, at the MD-380's 2613 Hz sample rate). Without the driver change it fails 208 checks; with it, none. The detector's own first match,
before the core's tone debounce, still comes at or after 0.5 s in 25 of the 208 synthetic fixtures with the single
count (26 with upstream's double count; the test prints and checks the 25). That counts fixtures. All of these results are synthetic signals at the MD-380's rate. They
give no rate for a live signal, and a live lock, on any radio, is not shown.

## 2. MD-9600 probe, 350 vs 800 ms (not changed)

RadioFoundry sets `RADIO_SCAN_FM_PROBE_MS=800` in the MD-9600's `board.mk`. Crucible's default is 350 ms and its
`board.mk` sets none. `scanProbeCostTest` runs `scan_poll` (`core/radio/scan.c`) over four stops in a row, with the
values a zone scan and Quick Watch set in `radio_sm.c`: `scan_config` gives a 25 ms settle and a 150 ms dwell,
`scan_quiet_service` gives one quiet poll (`RADIO_SCAN_ZONE_QUIET_POLLS`), and `scan_service` gives the probe, its
CTCSS minimum and the active and carrier inputs. Polls are every 25 ms from the retune. The inputs for a carrier whose
tone has not matched (not active, carrier heard) are what `scan_service` would pass. None of those three functions is
run, so these are hypothetical timings of `scan_poll`, not a radio's:

| Stop | 350 ms probe | 800 ms probe |
|---|---|---|
| DCS RX tone, carrier without the tone | 500 ms | 950 ms (+450) |
| CTCSS RX tone, carrier without the tone (`scan_service` raises the probe to reach `RADIO_SCAN_CTCSS_MIN_MS`, 700 ms from the retune, so 550 ms) | 700 ms | 950 ms (+250) |
| Empty channel with the early exit (one quiet poll past the 25 ms settle) | 25 ms | 25 ms |
| Empty channel without the early exit | 150 ms | 150 ms |

A toneless FM carrier that opens the squelch is active: the scan holds it, probe or not (the test checks that no next
stop comes). The probe starts only while a carrier is heard and not active, so empty stops are the same at either
value. A VFO scan keeps the 50 ms settle and two quiet polls on FM ([radio_sm.h](../../core/radio/radio_sm.h)). Dual
watch has no early exit (`scan_quiet_service` is on for zone, VFO and Quick Watch scans only), keeps the 50 ms settle
and has its own dwell. Neither is covered by the test.

The debug link's `scan.t_same` and `scan.t_change` (`scan_t.times`) count only stops left from LISTEN with nothing
heard, so they never include a probed stop (the test checks this). A bench needs its own per-stop observation.

Quick Watch builds its scan configuration with `scan_config(sm, SCAN_QUICK, ...)` (the same settle and dwell), and
`scan_service` sets the probe for every scan kind the same way, so the same stop times follow from the code. It was not run in the emulator or on a radio.

What follows from the code: 800 ms adds 250 to 450 ms to each such stop, on zone scans and Quick Watch, and the
benefit is for DCS (CTCSS already waits 700 ms from the retune). Whether DCS misses at 350 ms on a radio is not
known. A DCS-only minimum like `RADIO_SCAN_CTCSS_MIN_MS` would be a new behavior, so it is not made here without a
measurement. Decision: no probe change in this pull request.

Fixture limitation: `subaudioDspTest` feeds the decoder at 2613 Hz (the MD-380's ADC rate per channel). The MD-9600
decoder runs at 2287 Hz (`subtone_md9600.c`), so the 25 of 208 count and the sub-0.7 s result are for 2613 Hz
synthetic signals and are not an MD-9600 measurement.

## Open bench work (not done)

Prerequisite, not in this pull request: a trace stamped by the radio. The scan keeps counters only (steps, probes,
holds, `scan.t_*` for empty stops), and a host reading the debug link view over USB sees the retune, channel and
phase with transport and polling gaps. A host log, polled at 100 ms or any other interval, cannot show a first-pass
acquisition time near the 500 ms and 950 ms stop times, and is not evidence for this decision. A bench result counts
when it has one of:

- a radio-timestamped record of each retune (channel) and each phase change (`scan_phase`), aligned with the RF onset
  of the SDR bench's carrier, or
- a verified acquisition path under 25 ms, with its gaps bounded and the onset aligned the same way.

Until that instrumentation exists, every bench figure for DCS first pass, zone scan stop time and Quick Watch stop time
is inconclusive, and the decision stays at 350 ms from the code's timings alone. With it:

1. MD-9600 on the SDR bench, DCS 023 at 300 Hz sub-audio deviation, a zone of a DCS channel and a toneless one on
   another frequency. Record the trace, and report the first pass over the DCS channel (the first visit after the
   carrier starts) apart from later visits, which retune from a different state. Ten trials. RadioFoundry's
   `test_scan_stops_on_narrow_tone[ctcss|dcs]` (#2113) is a starting point; it is not in this tree.
2. If DCS holds on the first pass in at least 9 of 10 at 350 ms, leave it. If not, measure 450, 550 and 650 ms before
   800 ms, and consider a DCS-only minimum.
3. Zone scan with a wrong-tone carrier on one channel, before and after a probe change: time from each retune to the
   next from the same trace.
4. The same trace for Quick Watch (u247) over its pinned channels.
