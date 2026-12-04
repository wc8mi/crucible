<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
<!-- Copyright (c) 2026 David Behnke -->

# v0.8.0 radio test sheet

The owner's checks still open on the 0.8.0 cards, one sitting per radio. Install the release/0.8.0 build on each
radio first. Each step can be done away from the computer. After the sitting, plug the radio in and read the counters
in the last column: `tools/rfoundry_debug.py view` prints every section; filter it, for example
`tools/rfoundry_debug.py view | grep -E '^(floor|tsq)\.'`. A key written `.x` takes the first word of the full key
before it: after `dstar.rx.played`, `.rx.late` is `dstar.rx.late` and `.v_bad` is `dstar.v_bad`. They are RAM counters, so read them before you power the radio
off. Results go in the card (Regula) and the bring-up records
(`tools/bringup.py`).

| Mark | Needs |
|---|---|
| RX | Receive only. Nothing transmits |
| TX-load | Transmits into a dummy load, with a wattmeter |
| TX-2 | Transmits to a second radio, which listens |

Nothing on this sheet transmits until you run it. Cards marked *pending* are not merged yet: test them only on a build
that has them.

## Every radio

Do these on each of the six radios, in the same sitting as the radio's own section.

| # | Card | Do | Expect | Read after | Mark |
|---|---|---|---|---|---|
| 1 | u101 | A D-STAR channel (kind 9, made in the Codeplug Editor); Settings > My radio > D-PRS position On. The ID-52 and the TH-D75 each send voice with a slow-data message and D-PRS. Key one up after this radio is already on the channel, and once with the call already running (late entry) | Clean voice, as ID-52 to TH-D75 sounds; the caller's callsigns, the message and the grid square show; a late entry still plays | `dstar.rx.played`, `.rx.late`, `.rx.my`, `.rx.ur`, `.rx.msg`, `.rx.pos`; `dstar.headers`, `.hdr_fail`, `.frames`, `.lost`, `.v_bad`, `.v_concealed`, `.v_underruns` | RX (the Icom and Kenwood transmit) |
| 2 | u106 | Settings > Talk & listen > Mic input auto On (the default). Talk on FM and on one digital mode, once loud and once quiet | The TX audio levels line stops showing CLIP after the first words. My radio > Mic level reads about -25 dBFS; it stays after a power cycle. My radio > Reset mic level asks first (starts on "No, keep it") | `micauto.step`, `.avg_db`, `.clips`, `.changes`; `set.mic_gain` | TX-load (TX-2 to listen) |
| 3 | u96 | On a digital channel, Settings > Talk & listen > Mic test; talk at your normal level and note the verdict. Then call a second radio with the same voice | The verdict (Too quiet / Good / Too loud / Clipping) matches what the listener hears. On FM it says "FM isn't measured" | `mictest.verdict`, `.level_db`, `.peak_db`, `.speech_db`, `.gain_db`, `.clips` | RX for the test; TX-2 to compare |

u106 on FM starts from the learned step and does not meter FM; FM learning is a later card (u109). The DM-36 has
not run the Mic test on a radio yet.

## DB25-D

| # | Card | Do | Expect | Read after | Mark |
|---|---|---|---|---|---|
| 1 | u107 | Mic input auto Off; Settings > Talk & listen > Mic input, step it down and up while you talk on a digital channel, then FM | Each step changes the level; CLIP goes away at the lower steps | `micauto.step`, `.avg_db`, `.clips`; `txmic.blocks` | TX-load (TX-2 to listen) |
| 2 | u107 | Mic input auto On, then Every radio 2 | As Every radio 2 | As Every radio 2 | TX-load |
| 3 | u118 | Settings > Keys > Hold Up/Down: Scan (the default). On Home, press VOL so the knob is on Volume (the fault was there), then hold the mic's # or *; hold it again. Once more with the knob on Zone | A scan starts, then stops, with the knob on Volume and on Zone | `scan`, `scan_phase` | RX |
| 4 | u116 | Hand mic only: Settings > Keys > Mic P6 and Mic P7 (new rows), set one to Quick menu and one to OK. On Home press the mic's Quick key, then pick in Quick with its OK; press OK on Home | Quick opens from the mic; the mapped OK picks in Quick and opens the menu on Home; no front-panel key needed | `ui.screen` | RX |
| 5 | u77 | Wattmeter on the dummy load. Codeplug Editor > Radio > Power tuning… on the factory values: key each power level at a low, a middle and a high frequency of each band. Then raise one H cell a few counts, store it, key that level again, and Back to factory | Each level near its rated power; the raised cell gives more power; Back to factory restores the first reading. Note the highest H that is safe: it sets the caps (`DB25D_PA_TUNE_MAX_VHF`, `_UHF`) | `rfoundry_debug.py patune`: `patune.<b>.max`, `.ignored` | TX-load |

u107 asks one more question: note whether the FM level line moves on this radio.

## MD-9600

| # | Card | Do | Expect | Read after | Mark |
|---|---|---|---|---|---|
| 1 | u97 | A zone with FM channels you know are empty, squelch 5; start a zone scan and let it run a minute | A reading, not a pass: does the noise on an empty FM stop clear the squelch line plus 6 dB? The level 5 open line is 52 (64 minus 3 per level over 1) | `noise`, `rssi_dbm`, `squelch`, `sql_close`; `scan.t_same`, `scan.t_change`, `scan_phase`. The one tethered item: read `view` while the scan sits on an empty stop | RX |
| 2 | u120 | Only on an MD-9600 whose factory VHF L row is under the floor (`patune.vhf.first_min` 56). Codeplug Editor > Radio > Power tuning…, VHF: the refused factory cells show in amber with their passing range. Enter 56 in each, Review changes, Store in radio. Wattmeter on the dummy load: key the lowest level at 136.0 and 155.0 MHz | The editor names each refused cell, factory or own, and Review stays off until they pass; the store is accepted; the level transmits at both frequencies | `rfoundry_debug.py patune`: `patune.vhf.first_min`, `.ignored` | TX-load |
| 3 | u124 | Select a P25 channel. Tools > Satellite: select a pass that is up now (or soon) and press **OK** to start tracking. Listen through the pass. Put the dummy load on, then key PTT once for 2 s. Stop the tracking at the end | Home shows the satellite's name in place of the channel name. The downlink opens the squelch and plays on the speaker. PTT keys FM at the uplink with the wattmeter showing power, not NO TX. After the session the radio is back on the P25 channel in P25 | During the pass, if tethered: `satellite.tracking` 1, `mode` fm, `tx_deny` none. After: `mode` p25 | RX, TX-load |
| 4 | u128 | During the pass of row 3: look at Home's info line, then press Quick and look at the TX freq tile | Home shows the downlink and the uplink as frequencies (for example "144.9988 →435.0036"). The Quick TX freq tile shows the uplink ("435.004"). No offset such as "+290.004M" or "-291.042ML". After the session the channel's own split shows again | None: by eye | RX |

## MD-UV380 and DM-1701

u77's power tuning is in 0.8.0 (its card is 0.9.0, for the DM-32 step). Do it on each: the MD-UV380 5 W, the Plus
10 W and the DM-1701.

| # | Card | Do | Expect | Read after | Mark |
|---|---|---|---|---|---|
| 1 | u77 | Wattmeter on the dummy load. Codeplug Editor > Radio > Power tuning… on the factory values: key each power level at a low, a middle and a high frequency of each band. Then raise one high-row cell a few counts, store it, key that level again, and Back to factory | Each level near its rated power; on the DM-1701 the Fixed levels (100 mW, 500 mW) don't change; the raised cell gives more power; Back to factory restores the first reading. Note the highest high-row value that is safe: it sets `uvf_variant.pa_tune_max` | `rfoundry_debug.py patune`: `patune.<b>.max`, `patune.fixed`, `.ignored` | TX-load |
| 2 | u119 (#334) | On the MD-UV380 (or the Plus 10 W): an FM channel with its squelch set to Open in the codeplug. Tools > Satellite: track a pass that starts in 5 to 15 minutes. Wait for AOS without Monitor, listen through the pass, wait 2 minutes after LOS. Then press Monitor once and release it | Quiet from the start of tracking to AOS, no noise bursts. At AOS the squelch opens (Pass squelch Open) and the downlink plays. Quiet again after LOS. Monitor opens the speaker at any time | If tethered before AOS: `satellite.tracking` 1, `satellite.squelch` none, `state` idle | RX |

## Any one radio: FM and squelch

Not a DB25-D for rows 4 and 5: it doesn't decode MDC-1200 IDs yet.

| # | Card | Do | Expect | Read after | Mark |
|---|---|---|---|---|---|
| 1 | u114 | Settings > Talk & listen > Experimental squelch: On-Auto. Leave the radio idle a few minutes on a noisy VHF channel without a tone, then a noisy UHF one. Try squelch 1, 5 and 9 | Quiet with no signal at each level; a real signal opens it; a higher level needs a stronger signal | `floor.vhf`, `.uhf`, `.vhf_n`, `.uhf_n`, `.vhf_refused`, `.uhf_refused`, `floor.src` | RX |
| 2 | u114 | Experimental squelch: On-Manual; set VHF floor and UHF floor a few dB over the learned ones (row 1's `floor.*`) | Quieter than On-Auto; real signals still open | `set.sql_floor_vhf`, `set.sql_floor_uhf`, `floor.src=set`, `floor.*_refused` | RX |
| 3 | u114 | On-Auto, a toned repeater while you walk into a fade | The audio holds through the fade, as in 0.7.0 | `tsq.opens`, `.rides`, `.close_gone`, `.close_lost`, `.close_tail` | RX |
| 4 | u87 | Radio A: Settings > Talk & listen > MDC-1200, an ID and Send ID Start and end. Radio B, an FM channel: Decode IDs On. Key A on the same FM frequency | B shows "ID xxxx" in the call and "Last ID xxxx" after | B: `mdc.last`, `.last_age_ms`, `.src`, `.decode`. A: `mdc.id`, `.when` | TX-2 |
| 5 | u94 | Radio A: MDC-1200 > MDC roger On; key up and let go | B decodes the end ID; no roger beep after it | A: `mdc.roger`. B: `mdc.last` | TX-2 |

## Any one radio: scan, keys and menus

| # | Card | Do | Expect | Read after | Mark |
|---|---|---|---|---|---|
| 1 | u88 | In a zone, a channel's actions > Set as priority (the list marks it `*`); start a zone scan | Every 2 other channels the scan checks the priority channel; a call on it moves the scan there; empty stops are short | `scan.prio`, `.peeks`, `.t_same`, `.t_change`, `.quiet`; `set.scan_priority` | RX |
| 2 | u112 | Settings > Keys, a key's press or hold: Satellite. On Home, press it; Back. Start a pass's Track, press it; on a satellite screen press it | Home: the pass list. While tracking: the live screen. From a satellite screen: Home, tracking stops | `ui.screen`, `satellite.tracking` | RX |
| 3 | u85 | A P25 channel's settings > Talkgroup / unit. Pick a contact past 65535 if the codeplug has one, then a normal group, and save | Past 65535: "P25 talkgroups go up to 65535". Home shows the saved TG | `ui.screen` | RX |
| 4 | u93 | An NXDN channel's settings > Group / unit. As row 3 with a group past 65519 | Past 65519 is refused; Home shows the saved group | `ui.screen` | RX |
| 5 | u110 | Codeplug Editor > Signaling tones > Start > Customize (it starts from the radio's own sound); change it, write. Key up on DMR, then M17 or P25 | The changed Start tone plays on the speaker in each mode; a tone left Not set keeps the radio's own sound | `beep.played` | TX-load (the tone is not sent on air) |

## Off the radio

| Card | Do |
|---|---|
| u100 | Blind listening: the D-STAR codec WAVs in `~/ci-logs/dstar-bakeoff/listening` (the key is in `key.txt`); say which codec sounds better |
| u96 | Decide whether the Mic test's band ticks need labels on the small screens (critique P2) |

u86 (M17 hi-fi decoder) has no radio build yet: it is not on this sheet until you adopt it.
