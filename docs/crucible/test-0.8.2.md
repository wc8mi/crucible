<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
<!-- Copyright (c) 2026 David Behnke -->

# v0.8.2 radio test sheet

The owner's checks for 0.8.2. Install the release/0.8.0 build that has them first. Every step that transmits goes
into a dummy load through a wattmeter, never an antenna. Read the counters in the last column over the debug link
after the step (`tools/rfoundry_debug.py view`). Results go in the card (Regula) and the bring-up records
(`tools/bringup.py`).

| Mark | Needs |
|---|---|
| TX-load | Transmits into a dummy load, with a wattmeter |

## MD-9600

| # | Card | Do | Expect | Read after | Mark |
|---|---|---|---|---|---|
| 1 | report | An external speaker on the rear jack, volume at about half. On a DMR channel at high power, press a key (the amplifier hang starts), then key PTT for 5 s without talking | Silent from the external speaker during the transmission: no buzz or "motorboat" at about 17 Hz. The talk permit tone, if on, plays whole | `speaker=` reads 24 during the transmission (8 held warm + 16 transmitting, the amplifier bit 1 off), 8 after it | TX-load |
| 2 | report | Row 1 on FM, and once on a hotspot or M17 channel if one is set up | Silent during the transmission, as before | | TX-load |
| 3 | report | After row 1's transmission ends, press a key within 30 s | Its beep plays at once and whole (the hang is back after the transmission) | `speaker=` 8 before the key | none |
