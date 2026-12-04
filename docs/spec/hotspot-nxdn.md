<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
<!-- Copyright (c) 2026 David Behnke -->

# The hotspot as an NXDN modem

In hotspot mode the radio can also be an NXDN modem for an MMDVM host. The host's coded NXDN frames go out as 4FSK
symbols, and what the receiver hears goes up as raw frames. The radio does no FEC and runs no voice codec. Built with
`CONFIG_HOTSPOT_NXDN` ([build-config.md](../build-config.md)): `core/hotspot/hotspotNxdn.c`, the NXDN entry of the raw
air modes ([hotspot-air.md](hotspot-air.md)). That page holds what every such mode shares: who holds the radio, the
queues, keying and the SFR rule. This page gives NXDN's values and what is NXDN's own.

This page adds to [mmdvm-protocol.md](mmdvm-protocol.md), which still holds for everything not named here. The
commands, the status offset and the receiver's loss count follow the MMDVM modem firmware (G4KLX, GPL-2.0-or-later);
the air interface is [nxdn.md](nxdn.md)'s.

State: host tested only (section 8). Nothing has been sent to or received from another NXDN station by the hotspot.

## 1. What changes for a host

| Item | Rule |
|---|---|
| Rate | NXDN48 only (4800 bit/s, 2400 symbols/s, 6.25 kHz): the rate MMDVM speaks |
| Protocol | 1, as before. MMDVMHost takes NXDN as offered by any protocol 1 modem: no version marker |
| SET_CONFIG | Modes bit 10 = NXDN, kept where the board's provider fits NXDN48. State byte 05 accepted with NXDN enabled. The TX delay (payload 2) and the NXDN TX level are not used |
| GET_STATUS | 13 bytes, as before: frame offset 11 is the NXDN space while NXDN is enabled. Offset 3 reports 10 for NXDN, offset 4 state 05 |
| SET_MODE | 05 enters NXDN (ACK) once NXDN is enabled; NAK 4 otherwise |
| Commands | 40 NXDN_DATA both ways; 41 NXDN_LOST from the modem |
| SFR | Runs as before with NXDN enabled: the space is inside the base status ([hotspot-air.md](hotspot-air.md) 3) |

Where the provider can't carry NXDN48, bit 10 is dropped and 40 gets NAK 2. A host that never enables NXDN sees
nothing new.

## 2. Host to air

| Item | Rule |
|---|---|
| Frames | 40, payload 00 and 48 bytes: one 384-bit frame as it goes on air, FSW first, the rest already coded and scrambled. Not looked at, except the LICH for the screen (section 5) |
| Replies | Nothing on success. NAK 4: payload not 49 bytes. NAK 2: NXDN not enabled, the hotspot not running, or another mode's state. NAK 5: the queue is full |
| Queue | 16 frames, 1.28 s (`HOTSPOT_NXDN_RING`). Space: free frames less 2, 14 when empty |
| Symbols | Each byte four dibits, the first in bits 7-6; +3 01, +1 00, -1 10, -3 11 ([nxdn.md](nxdn.md)) |
| Key-up | Once 3 frames are queued (`HOTSPOT_NXDN_PREBUFFER`, 240 ms) or the first has waited 200 ms: 200 ms of the reference pattern 5F (`HOTSPOT_NXDN_LEAD_MS`, as the radio's own NXDN), the preamble (5F 5F 5F 57 75 FD), then the frames back to back. MMDVM sends its TX delay of 5F, then 57 75 FD |
| End | NXDN's MMDVM commands have no end frame. With the queue empty, the reference pattern goes out while the provider's queue runs low, up to 3 frames (`HOTSPOT_NXDN_HANG_FRAMES`, 240 ms), then the transmitter is off. A late frame carries on in the same transmission |
| Rate-doubled provider | A provider that sends each symbol twice (`AIR_FIT_RATE_DOUBLED`) gets the same symbols. Its queue's lead counts in its own symbols ([hotspot-air.md](hotspot-air.md) 5) |

**TX flag** (status bit 01): from the first frame queued until the transmission has left the air.

## 3. Air to host

The receiver runs in states 00 and 05. It uses the radio's NXDN48 profile and syncs (`NXDN_AIR_PROFILE_4800`,
`NXDN_SYNCS`).

| Item | Rule |
|---|---|
| Patterns | The FSW (10 symbols, 2 errors), and the preamble's last 9 symbols with the FSW (19 symbols, 3 errors, START_ONLY) |
| Search | A lock starts on the preamble with its FSW, or (late entry) on an FSW without error, which waits for the next frame. Both need a LICH that opens a voice channel's frame (`nxdn_lich_ok`: parity, RDCH, not UDCH, outer symbols) |
| Late entry | The first frame is held until the next frame, one frame (192 symbols) on, has an FSW without error and a valid LICH. Then both go up. Anything else drops it: nothing goes up, no NXDN_LOST (`hsnxdn.rx_unconfirmed`) |
| Payload | 01 (the frame began with an FSW) or 00 (flywheel), the 48 bytes, then the RSSI as two bytes when the radio knows it |
| Locked | Every frame goes up. After 5 frames without an FSW, NXDN_LOST (`E0 03 41`) goes up in place of the sixth, and the receiver searches again: MMDVM's count |

**Noise.** The FSW contains inner symbols and the late entry needs it without error plus a valid LICH twice. In the
host test, two minutes of uniform random symbols and a minute of outer symbols only send nothing up.

## 4. Who holds the radio

As [hotspot-air.md](hotspot-air.md) 4. With DMR and NXDN enabled, DMR listens in idle; NXDN data in idle (once the
frame is taken) or SET_MODE 05 hands the radio to NXDN.

## 5. The hotspot screen

| Item | NXDN |
|---|---|
| Mode word in the status strip (tall screens) | NXDN |
| Third line | `RAN <n>` and the power; the RAN only once a call was noted |
| Last call | RF or Net, source unit ID → destination ID (a group or a unit) |

The radio decodes one frame kind for this: a call's first and last frames (LICH SACCH non-superframe, FACCH1 in the
voice part). It reads the VCALL or TX_REL there with core/nxdn (`nxdn_facch1_get`, `nxdn_vcall_parse`) and the RAN from
the SACCH (`nxdn_sacch_get`). This runs in the host link task, never in the provider's task: an RF frame after it went
up, a network frame at the next poll. A late-entered call shows at its TX_REL frame.

## 6. Memory, contexts and diagnostics

| Resource | Value |
|---|---|
| RAM | Its own: a few counters and the last call. The receive state (the held late-entry frame, 52 bytes) and the host's last first or last frame live in the shared layer's lent memory or its own 48-byte copy. The decode's work area (about 400 bytes) is on the host link task's stack for the call only |
| Debug link | View section `hotspot_air`: the shared keys `hsair.*` (`hsair.on` reads `NXDN`; `hsair.code` the last call's `RAN<n>`), then `hsnxdn.vcall_ok vcall_bad` (first and last frames read for the screen, or not) and `hsnxdn.rx_unconfirmed` |

## 7. Switch

`CONFIG_HOTSPOT_NXDN` follows `CONFIG_HOTSPOT`, `CONFIG_NXDN` and the air interface: on where all three are. It is off
in the repeater variant (the hotspot carries DMR only there) and left out of the maximal build, as the other hotspot
switches.

## 8. Tests and what is not verified

| Test | Covers |
|---|---|
| `tests/host/hotspotNxdnTest.c` | Through mmdvm.c and hotspot.c on a made-up provider, with core/nxdn's engine on a second one as the far radio: SET_CONFIG with bit 10, the 13-byte status and its space, SET_MODE 05 and 00, NAK 2 and 4; a network call coded by core/nxdn's call layer (no reply, the reference pattern, the preamble, the frames back to back, off after the hang, the far radio decoding the call, its IDs and RAN); the same on a rate-doubled provider, and a dry spell there keeping at least two chunks on air (fails with the lead counted at the air's rate); an RF call (01 per frame, 5 flywheel frames, 41), the carrier cut; DMR and NXDN together; noise; late entry; the screen in both directions; the SFR (a stand-in) still on with NXDN enabled (fails with the earlier rule); the transmit guard ([mmdvm-protocol.md](mmdvm-protocol.md) 2.15): a key-up cut at max_key_s, NAK 2, space 0 and no key-up in the cool-down, SET_MODE 00 giving the radio back then, the duty budget, and a cool-down that starts in the lead-in (the next call starts with the whole lead-in and preamble); the host going away |
| `hotspotNxdnTestSfr` | The same with the real SFR built in, and one test more: a duplex SET_CONFIG and SET_FREQ with RX = TX while NXDN holds the radio leave the SFR off (slot spaces 0, not repeating, the call intact on air) until SET_MODE 00, which turns it on (fails without the wait, [hotspot-air.md](hotspot-air.md) 3) |
| `mmdvmTestNxdn` | The DMR suite with the NXDN mode built in: a host that doesn't enable NXDN sees no change |
| `make -C tests/mmdvmhost` | Opt-in, not in `tools/ci.sh`: core/nxdn's frames against MMDVMHost's own NXDN classes, fetched at a pinned commit; skips offline ([README](../../tests/mmdvmhost/README.md)) |

Not verified:

- Anything on air: the 4FSK pulse and deviation of the hotspot's transmission into a real NXDN radio, and the
  receiver's lock on a real radio's call.
- MMDVMHost and NXDNGateway with this modem: the startup, a call each way, the RAN and IDs on the screen.
- The prebuffer and hang against real network jitter.
