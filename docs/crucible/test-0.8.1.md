<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
<!-- Copyright (c) 2026 David Behnke -->

# v0.8.1 radio test sheet

**Before the 0.8.1 site deploy: merge release/0.8.0 into main first.** The live site is built from main, and main's
flasher and its site and docs tooling do not know the hotspot image yet. Without the merge, the flasher
(`site/static/js/flasher/releases.js`) sees two images per radio in v0.8.1 (Normal and Hotspot), offers whichever
comes first in the list and ignores the radio's `preset=`; the docs (`tools/crucible_docs.py` release switches) and
the site (`tools/crucible_site.py`) show the hotspot and SFR as on for all six radios (u144,
[ADR 013](adr/013-md9600-repeater-image.md) revision 2).

The owner's checks for 0.8.1, one sitting per radio. 0.8.1 brings the hotspot image (ADR 013 revision 2): one per
radio, beside the normal image, in the same release. Install the hotspot image of the release/0.8.0 build on each
radio for the hotspot rows, and the normal image for the rest. A row is done tethered where it says so; otherwise plug
the radio in after the sitting and read the counters in the last column (`tools/rfoundry_debug.py view`). A key
written `.x` takes the first word of the full key before it: after `hs.guard_trips`, `.duty_fill` is `hs.duty_fill`.
They are RAM counters, so read them before you power the radio off. Results go in the card (Regula) and the bring-up
records (`tools/bringup.py`).

| Mark | Needs |
|---|---|
| RX | Receive only. Nothing transmits |
| TX-load | Transmits into a dummy load, with a wattmeter |
| TX-2 | Transmits to a second radio, which listens |
| TX-air | Transmits to a repeater, a hotspot or a reflector on the air |

Nothing on this sheet transmits until you run it. The hotspot limits its transmissions on every radio: at most RF
level 64 of 255 (about 25 %), 180 s a key-up, a 50 % duty budget over 600 s, then a cool-down with COOLING on the
hotspot screen ([the Hotspot docs](../../site/crucible/docs/hotspot.md)). The duty limits are the user's to set and check
for their own station (ADR 013 revision 2, R8): no row here is a duty test.

The DM-1701, MD-UV380 and MD-9600 run the hotspot for the first time in 0.8.1.

## Every radio: the hotspot image (u144)

Use your own network access (BrandMeister or TGIF for DMR, a reflector for the others) and a second radio of the mode
under test. Do the rows tethered if you want to watch the counters during a call.

| # | Card | Do | Expect | Read after | Mark |
|---|---|---|---|---|---|
| 1 | u144 | The flasher: pick the radio, then **Hotspot**. Install it. About | About shows "Hotspot build" under the version. An update offered later keeps the Hotspot image | `preset` in VERSION (`hotspot`) | RX |
| 2 | u121 | Pi-Star: USB MMDVM modem on the radio's port, simplex DMR, one frequency, network slot 2, RFLevel 100. Call a talkgroup from the second radio; then listen to a network call | The hotspot screen shows READY, then RX RF with your call, then TX NET with the network call; the second radio hears it | `hs.running`, `.starts`, `.rf_bursts`, `.rf_frames_up`, `.rf_lost`, `.net_frames`, `.net_calls`, `.net_dropped`, `.tx_rejected` | TX-air |
| 3 | u121 | MMDVMHost: `Duplex=1` with equal RX and TX frequencies (MMDVM SFR; Pi-Star cannot start it). Call on TS1 from the second radio | The call is repeated on TS2 and goes to the network | `sfr.on`, `.rx`, `.repeated`, `.tx_bursts`, `.up`, `.up_lost` | TX-air |
| 4 | u122 | M17: MMDVMHost with M17Gateway, DMR off, M17 on (Hotspot docs, M17 in hotspot mode). Call from a second M17 radio, then a reflector call | The hotspot screen shows M17, the CAN and the callsigns; both directions play | `hsair.call`, `.net_frames`, `.net_refused`, `.tx_keyups`, `.tx_frames`, `.rx_frames`, `.rx_eot`, `.rx_lost`, `.takes`, `.gives`; `hsm17.lsf_ok`, `.lsf_bad` | TX-air |
| 5 | u122 | NXDN: MMDVMHost with NXDNGateway, DMR off, NXDN on, RAN 1 (Hotspot docs, NXDN in hotspot mode). Call from a second NXDN radio, then a reflector call | The hotspot screen shows NXDN, the RAN and the unit ID and group; both directions play | `hsair.*` as row 4; `hsnxdn.vcall_ok`, `.vcall_bad`, `.rx_unconfirmed` | TX-air |
| 6 | u122 | YSF: MMDVMHost with YSFGateway, DMR off, YSF on, `LowDeviation=0` (Hotspot docs, YSF in hotspot mode). A DN call from a second YSF radio, then a reflector call | The hotspot screen shows YSF, the DG-ID and the callsigns (ALL for a call to all); both directions play | `hsair.*` as row 4; `hsysf.head_ok`, `.head_bad`, `.lodev` (0) | TX-air |
| 7 | u129 | Hotspot on the dummy load. Send one network call longer than 180 s (a long parrot or a held talkgroup), then call again | The transmission stops at 180 s; the hotspot screen shows COOLING for about 20 s; Pi-Star logs NAKs from the modem; the next call goes out after it | `hs.cooling`, `.guard_trips`, `.guard_duty_trips`, `.duty_fill`, `.net_dropped` | TX-load |
| 8 | u129 | Wattmeter on the dummy load: Pi-Star RFLevel 100, then 50, then 10, a network call each | 100 and 50 give the capped level (about 25 %, the second step); 10 gives that step or less | `hs.tx_hz`, `hs.transmitting` during the call (tethered) | TX-load |
| 9 | u133 | Two radios of the same kind on the hotspot image as one split duplex repeater (not the DB25-D PRO), through `tools/split_duplex_bridge.py` as the docs' two-radio section says (`[Modem]` `Protocol=udp`, `Duplex=1`). The TX radio on the dummy load. A mobile calls a talkgroup on the input; then a network call. Then unplug the RX radio's USB for 10 s and plug it back | The mobile's call is repeated on the output and goes to the network; the network call goes out on the output. With the RX radio unplugged the TX radio unkeys within about 3 s; the repeater works again after the replug without a restart | The bridge's log (`journalctl -u split-duplex-bridge`): "pair ready", "pair down", counts; on the TX radio `hs.*`, on the RX radio `hs.rf_bursts` | TX-load |
| 10 | u133 | The pair of row 9 with MMDVMHost's `[CW Id]` `Enable=1`, `Time=1`, `Callsign` set. A mobile call through the repeater, then wait 2 minutes with no calls | After the unkey, the TX radio sends the callsign in CW on the output, and passes no call during the ID. The bridge logs "slot clock stopped (CW ID): uplink held" and the clock's return | On the TX radio `hs.cw_requests`, `.cw_sent`, `.cw_refused`, `.cw_wpm` | TX-load |
