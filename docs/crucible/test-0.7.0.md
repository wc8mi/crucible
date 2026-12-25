<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
<!-- Copyright (c) 2026 David Behnke -->

# v0.7.0 radio test sheet

The owner's checks still open on the 0.7.0 cards, one sitting per radio. Install the release/0.7.0 build on each
radio first. Results go in the card (Regula) and the bring-up records (`tools/bringup.py`).

The website's **Power tuning** page was removed after v0.16.1, so the steps below that use it cannot be repeated on
the current site. They stay as the record of this release's checks.

| Mark | Needs |
|---|---|
| RX | Receive only. Nothing transmits |
| TX-load | Transmits into a dummy load, with a wattmeter |
| TX-2 | Transmits to a second radio, which listens |

Cards marked *pending* are not merged yet: test them only on a build that has them.

## MD-9600

| # | Card | Do | Expect | Mark |
|---|---|---|---|---|
| 1 | u73 | Set -L, PTT on UHF (445.000) and VHF (146.000) | About 100 mW UHF, 250 mW VHF | TX-load |
| 2 | u73 | Set H+, PTT on both bands | The most power, 40 W or more; L, M, H in between and rising | TX-load |
| 3 | u73 | Look at a channel that was on 1 W before the update | It reads -L. Other channels keep their level | RX |
| 4 | u73 | Press the orange key at default | A "Power <level>" toast with the new level | RX |
| 5 | u72 | Editor > Radio > Power tuning: Save to file, Back to factory, Load from file, Review changes, Store in radio | The values after the store equal the file's own values; Read again shows them | RX |
| 6 | u72 | After 5, PTT at H on UHF | The same power as before the round trip | TX-load |
| 7 | u69 | Settings > Keys: set P3, P4, Orange (press and hold) to other functions | Each runs its new function on Home and stays after a power cycle | RX |
| 8 | u69 | Set P1's press to a function | On Home P1 runs it; in menus P1 is still Quick; hold OK on Home opens Quick | RX |
| 9 | u69 | Lock the keys, then hold P1 | The keys unlock | RX |
| 9a | u99 *pending* | Set P2's press to Scan, hold left at Default; after a call, hold P2 on Home | The caller actions open; Settings shows the P2 hold as Context. Set the hold too: it runs its function | RX |
| 10 | u74 | Set a key to Knob: zones, press it, turn the knob | A "Knob: Zones" toast, a ZONE chip, the knob steps zones (VFO, All channels, zone 1...) | RX |
| 11 | u92 *pending* | Set a key to Selector toggle; press it three times | Toasts "Knob: Zones", then "Knob: Channels": no Volume on this radio. The knob follows each job | RX |
| 12 | u92 *pending* | Knob sticky Off, knob on zones: Back on Home, then power cycle | Each time the knob is on channels again | RX |
| 13 | u92 *pending* | Knob sticky On, knob on zones: Back, then power cycle | The knob stays on zones | RX |
| 14 | u92 *pending* | Selector toggle on a key, Up/Down on Home is Channel, knob on zones: press Up and Down | Each press steps one zone; with no key on Selector toggle they step channels | RX |
| 15 | u81 | PTT on each power level, both bands | Each level keys (no level refused that worked before); the five names stay -L to H+ | TX-load |
| 16 | u81 | FM channel, Mic AGC off, Mic gain at two settings; second radio listens | The FM level changes with Mic gain. With Mic AGC on, Mic gain is dimmed and the level stays | TX-2 |
| 17 | u83 | As DB25-D 10 and 11 | As DB25-D 10 and 11. The detector settle times on this radio are not tested yet: note a wrong or slow result | RX |
| 18 | u76 | PTT on a P25, NXDN, YSF and M17 channel; second radio listens | You hear the talk permit when voice goes on air; the other radio does not hear it | TX-2 |
| 19 | u76 | Second radio calls you on each mode | The call end tone when its call ends | TX-2 |

## DB25-D

| # | Card | Do | Expect | Mark |
|---|---|---|---|---|
| 1 | u57 *pending* | FM, a weather station (162.550), FM receive level 0 dB, volume 32 | Louder than v0.6.0 at its top, clean, no clicks at squelch close | RX |
| 2 | u57 *pending* | Settings > Sound > FM receive level, 0 to +12 dB (7 steps of 2 dB), volume 16 | Each step louder; +12 dB the loudest | RX |
| 3 | u57 *pending* | Volume 1 to 32, one step at a time | Each step louder than the one before; no step quieter than the one below | RX |
| 3a | u57 *pending* | Set FM receive level +6 dB, install the next build | It is still +6 dB | RX |
| 4 | u57 *pending* | Change FM to DMR and back; a CTCSS channel | Audio comes back each time; the tone opens squelch | RX |
| 4a | u57 *pending* | Settings > Sound > Speaker: Radio, install the next build | Speaker is Both again; both speakers play | RX |
| 5 | u71 | Settings > Keys > Knob: Volume, turn the knob on Home | The volume screen opens and the volume steps | RX |
| 6 | u71, u99 *pending* | With Volume, hold VOL, turn | "Knob: Channels": the knob steps channels, back to volume after 3 s or Back | RX |
| 7 | u71 | Knob: Channel | As in v0.6.0 | RX |
| 8 | u74 | A key set to Knob: zones | As MD-9600 10 | RX |
| 8a | u92, u99 *pending* | Settings > Keys > Knob: Zone, Knob sticky shown with no key set; then press VOL three times | Knob: Zone steps zones. VOL goes Volume, Zones, Channels, a toast each | RX |
| 8b | u92, u99 *pending* | As MD-9600 12 to 14, with VOL as the Selector toggle key | As MD-9600 12 to 14 | RX |
| 8c | u99 *pending* | Hold VOL on Home with the knob on Channel | The volume screen opens | RX |
| 8d | u99 *pending* | Settings > Keys: VOL to Power level, then press VOL; Knob sticky row | The power steps; Knob sticky is gone. Hold VOL still opens the volume screen | RX |
| 8e | u99 *pending* | Settings > Keys: the P3, TONE, P4, P5 rows after the update | What you set before the update is still there; VOL, P2 and P1 show Default | RX |
| 8f | u99 *pending* | P1 press to Power level: press P1 on Home, then in a menu; hold OK on Home | Home: the power steps. Menu: Quick. Hold OK: Quick settings | RX |
| 8g | u99 *pending* | P2 press to Scan, hold left at Default: after a call, hold P2 on Home; then P2 in a list | Hold: the caller actions. In a list: Context. Settings shows the P2 hold as Context | RX |
| 9 | u81 | A CTCSS channel with the tone and without it | Squelch opens only with the right tone | TX-2 (or a repeater) |
| 10 | u83 | FM, a repeater with a known CTCSS tone, Tools > Tone search > Search CTCSS | It finds the tone (not the next one below); Use for RX opens squelch | RX |
| 11 | u83 | The same with a DCS repeater, Search DCS | It finds the code. Note: the BK4819 settle times are not tested yet | RX |
| 11a | u82 | A DMR repeater with traffic | At each new call, the right caller is shown, not the one before | RX |
| 12 | u76 | PTT on a P25 or M17 channel; second radio listens | A short beep, then the radio keys; the first word is not cut; the other radio does not hear the beep | TX-2 |

## DM-32

| # | Card | Do | Expect | Mark |
|---|---|---|---|---|
| 1 | u81 | PTT on each power level, UHF and VHF | The names are 500mW, 1W, 2.5W, 5W, 8W (VHF: 9W) and the power rises; note each reading | TX-load |
| 2 | u76 | As DB25-D 12 | As DB25-D 12 | TX-2 |
| 3 | u83 | As DB25-D 10 and 11 | As DB25-D 10 and 11 | RX |
| 4 | u82 | Second radio sends an encrypted DMR call (AES or Basic privacy with the key in both); start the call first, then change this radio to the channel | This radio joins the call and decrypts it | TX-2 |
| 5 | u82 | A DMR repeater with traffic | Calls are heard as in v0.6.0, no missed calls | RX |

## DM-1701 and MD-UV380

| # | Card | Do | Expect | Mark |
|---|---|---|---|---|
| 1 | u81 | As MD-9600 16 | As MD-9600 16 | TX-2 |
| 2 | u83 | As DB25-D 10 and 11 | As DB25-D 10 and 11. The AT1846S settle times are not tested yet | RX |
| 3 | u91 | Note the loudness, install 0.7.0 | The same loudness; the bar has 32 steps | RX |

## Any one radio: satellite

| # | Card | Do | Expect | Mark |
|---|---|---|---|---|
| 1 | u75 | On a DMR channel, start Track for a pass | FM, the satellite frequencies, the top power level; RX audio on the pass | RX |
| 2 | u75 | Back out of the pass | The DMR channel again, with its own power | RX |
| 3 | u75 | Start Track while a scan runs, and while dual watch runs | "Scan stopped for tracking" / "Dual watch paused"; dual watch comes back after | RX |
| 4 | u68 | During the pass, press a key set to Power level | A "Power <level>" toast; the TX row shows the level in the warning color | RX |
| 5 | u68 | Let the radio make a new satellite channel (Satellites zone) | It has the radio's default power | RX |
| 6 | u75 | PTT on the uplink during a pass | FM at the top level, or the level set with the power key | TX-load (or on air on a real pass) |

## DM-36

| # | Card | Do | Expect | Mark |
|---|---|---|---|---|
| 1 | u81 | PTT on each power level | It builds the DM-32's watt levels; not measured on a DM-36: note each reading | TX-load |
| 2 | u91 | Volume knob from the bottom to the top | 32 levels, each louder; no distortion near the top (+12 dB) | RX |
| 3 | u91 | Volume knob at the middle | About 6 to 7 dB quieter than v0.6.0 (expected) | RX |
| 4 | u82 | As DB25-D 11a | As DB25-D 11a | RX |
