<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
<!-- Copyright (c) 2026 David Behnke -->

# v0.8.2 radio test sheet

The owner's checks for 0.8.2: power on the DM-32UV (u143) and the MD-9600's speaker during transmit (u146). Install
the release/0.8.0 build that has them first. Every step that transmits goes into a dummy load through a wattmeter,
never an antenna. Read the counters in the last column over the debug link after the step: `tools/rfoundry_debug.py
patune show` for the tuning, `tools/rfoundry_debug.py view` for the rest. Results go in the radio's card (Regula u143
or u146) and the bring-up records (`tools/bringup.py`).

The website's **Power tuning** page was removed after v0.16.1, so the steps below that use it cannot be repeated on
the current site. They stay as the record of this release's checks.

| Mark | Needs |
|---|---|
| TX-load | Transmits into a dummy load, with a wattmeter |

The power cap stays at the factory's top (`DM32_PA_TUNE_MAX_VHF` / `_UHF` 0) until row 6's readings set it.

## DM-32UV

| # | Card | Do | Expect | Read after | Mark |
|---|---|---|---|---|---|
| 1 | u143 | No tuning stored (Power tuning > Back to factory). 500 mW on FM at 400.025, 440 and 479.975 MHz, then 137, 155 and 173.975 MHz; key 4 s each | 0.6-0.75 W at each (500 mW is extended down from 1 W and 2.5 W and keeps a margin over the PA's drop-out). Never dark, never creeping up | `patune.0.ignored=0`, `patune.1.ignored=0` | TX-load |
| 2 | u143 | Row 1 again on DMR (a talkgroup channel), 500 mW and 1 W; a hotspot or second radio listens | Full power from the first burst of each key-up, every burst; the hotspot decodes every call at 500 mW (the reported fault was a hotspot that heard 1 W but not 500 mW) | | TX-load |
| 3 | u77 | Codeplug Editor > Read from radio > Power tuning. UHF: **High** at 400 MHz down by 4 (for example 176 to 172), Review, Store. Then 400.025 MHz on 5 W and 500 mW | The radio stores it. 5 W reads a little lower than in row 1's sitting; 500 mW still transmits, a little lower too | `patune.1.ignored=0` | TX-load |
| 4 | u143 | UHF **High** at 400 MHz well down (for example 150), Store | Refused: "the lowest power level would get too little drive to transmit". The stored table stays row 3's | | none |
| 5 | u77 | Power cycle the radio, then Back to factory twice | Row 3's tuning still applies after the restart; after Back to factory, row 1's readings again | `patune.1.ignored=0` | TX-load |
| 6 | u77 | No tuning. The top level at the five UHF and five VHF calibration points (400, 417.5, 435, 452.5, 470; 136, 145.5, 155, 164.5, 174 MHz) | Note each reading. They set `DM32_PA_TUNE_MAX_VHF` / `_UHF` in a later release, never above the PA's rating ([power-calibration.md](../testing/power-calibration.md)) | | TX-load |

## MD-9600

| # | Card | Do | Expect | Read after | Mark |
|---|---|---|---|---|---|
| 1 | u146 | An external speaker on the rear jack, volume at about half. On a DMR channel at high power, press a key (the amplifier hang starts), then key PTT for 5 s without talking | Silent from the external speaker during the transmission: no buzz or "motorboat" at about 17 Hz. The talk permit tone, if on, plays whole | `speaker=` reads 24 during the transmission (8 held warm + 16 transmitting, the amplifier bit 1 off), 8 after it | TX-load |
| 2 | u146 | Row 1 on FM, and once on a hotspot or M17 channel if one is set up | Silent during the transmission, as before | | TX-load |
| 3 | u146 | After row 1's transmission ends, press a key within 30 s | Its beep plays at once and whole (the hang is back after the transmission) | `speaker=` 8 before the key | none |
