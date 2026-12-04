<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
<!-- Copyright (c) 2026 David Behnke -->

# The hotspot as a YSF modem

In hotspot mode the radio can also be a YSF (System Fusion, C4FM) modem for an MMDVM host. The host's coded YSF frames
go out as 4FSK symbols, and what the receiver hears goes up as raw frames. The radio does no FEC and runs no voice
codec. Built with `CONFIG_HOTSPOT_YSF` ([build-config.md](../build-config.md)): `core/hotspot/hotspotYsf.c`, the YSF
entry of the raw air modes ([hotspot-air.md](hotspot-air.md)). That page holds what every such mode shares: who holds
the radio, the queues, keying and the SFR rule. This page gives YSF's values and what is YSF's own.

This page adds to [mmdvm-protocol.md](mmdvm-protocol.md), which still holds for everything not named here. The
commands, the status offset, the lead-in and the receiver's loss count follow the MMDVM modem firmware (G4KLX,
GPL-2.0-or-later, read for these facts only); the air interface is [ysf.md](ysf.md)'s.

State: host tested only (section 8). Nothing has been sent to or received from another YSF station by the hotspot.

## 1. What changes for a host

| Item | Rule |
|---|---|
| Rate | 4800 symbols/s, 12.5 kHz, the radio's own YSF profile: wide deviation (outer symbols ±2.7 kHz), or low deviation (±1.35 kHz, half, as MMDVM's levels) when SET_CONFIG asks |
| Protocol | 1, as before. MMDVMHost takes YSF as offered by any protocol 1 modem: no version marker |
| SET_CONFIG | Modes bit 04 = YSF, kept where the board's provider fits YSF. State byte 03 accepted with YSF enabled. Flag 08 of payload 0 (MMDVMHost `LowDeviation=1`) selects low deviation. It applies when a YSF session opens: MMDVMHost sends SET_CONFIG once, at its start, before YSF holds the radio. A session already open keeps its deviation until YSF gives the radio back. The TX delay (payload 2) and the YSF TX level are not used |
| GET_STATUS | 13 bytes, as before: frame offset 9 is the YSF space while YSF is enabled. Offset 3 reports 04 for YSF, offset 4 state 03 |
| SET_MODE | 03 enters YSF (ACK) once YSF is enabled; NAK 4 otherwise |
| Commands | 20 YSF_DATA both ways; 21 YSF_LOST from the modem |
| SFR | Runs as before with YSF enabled: the space is inside the base status ([hotspot-air.md](hotspot-air.md) 3) |

Where the provider can't carry YSF, bit 04 is dropped and 20 gets NAK 2. A host that never enables YSF sees nothing
new.

## 2. Host to air

| Item | Rule |
|---|---|
| Frames | 20, payload 00 and 120 bytes: one 960-bit frame as it goes on air, the sync (D4 71 C9 63 4D) first, the rest already coded. Not looked at, except the FI (section 2, End) and, for the screen, the FICH and CSD1 (section 5) |
| Replies | Nothing on success. NAK 4: payload not 121 bytes. NAK 2: YSF not enabled, the hotspot not running, or another mode's state. NAK 5: the queue is full |
| Queue | 8 frames, 800 ms (`HOTSPOT_YSF_RING`). Space: free frames less 2, 6 when empty. MMDVMHost writes YSF only while the space it read is above 1 and reads the status every 250 ms, so a smaller queue starves a call (section 8) |
| Symbols | Each byte four dibits, the first in bits 7-6 ([ysf.md](ysf.md)) |
| Key-up | Once 2 frames are queued (`HOTSPOT_YSF_PREBUFFER`, 200 ms) or the first has waited 200 ms: 200 ms of the preamble pattern 77 (`HOTSPOT_YSF_LEAD_MS`), then the frames back to back. MMDVM sends its TX delay of 77 (200 ms until SET_CONFIG sets it). No preamble of its own: the frame's sync follows the pattern |
| End | The host's terminator (FICH FI 2) ends the transmission: the transmitter is off right after it, with no hang. The FI is read from the frame's first four coded bits (`ysf_fich_fi_peek`: the Golay words are systematic and the code starts in state 0), without FEC: the host's frames are clean. A queued terminator also keys up at once, without waiting for the prebuffer. Without a terminator (the queue empty mid-call), the pattern goes out while the provider's queue runs low, up to 2 frames (`HOTSPOT_YSF_HANG_FRAMES`, 200 ms), then the transmitter is off. A late frame carries on in the same transmission |

**TX flag** (status bit 01): from the first frame queued until the transmission has left the air.

## 3. Air to host

The receiver runs in states 00 and 03, with the radio's YSF profile and sync (`YSF_AIR_PROFILE`, 20 symbols).

| Item | Rule |
|---|---|
| Search | A lock starts on a sync with at most 1 symbol wrong. MMDVM allows 2 bits of 40 |
| Locked | Every frame goes up. The framer's limit (3 symbols wrong; MMDVM 4 bits) counts a sync as found |
| Payload | 01 (the frame began with a sync) or 00 (flywheel), the 120 bytes, then the RSSI as two bytes when the radio knows it |
| Loss | After 3 frames without a sync, YSF_LOST (`E0 03 21`) goes up in place of the fourth, and the receiver searches again: MMDVM's count |

Every YSF frame starts with the sync, so a call joined late goes up from its next frame, flag 01. Nothing is held.

**Noise.** The sync contains inner symbols, and a lock needs it with at most one symbol wrong. In the host test, two
minutes of uniform random symbols and a minute of outer symbols only send nothing up.

## 4. Who holds the radio

As [hotspot-air.md](hotspot-air.md) 4. With DMR and YSF enabled, DMR listens in idle; YSF data in idle (once the frame
is taken) or SET_MODE 03 hands the radio to YSF.

## 5. The hotspot screen

| Item | YSF |
|---|---|
| Mode word in the status strip (tall screens) | YSF |
| Third line | `DG-ID <n>` and the power; the DG-ID only once a call was noted |
| Last call | RF or Net, source call sign → destination call sign. A destination of `*****` and a radio ID (a call to all) shows as `ALL` |

The radio decodes two frame kinds for this: a call's header and terminator (FICH FI 0 and 2). It reads the FICH
(`ysf_fich_get`, for the frame kind and the DG-ID) and CSD1 (`ysf_csd_get`, destination and source) with core/ysf.
This runs in the host link task, never in the provider's task: an RF frame after it went up, a network frame at the
next poll. A network frame is picked by its FI alone (`ysf_fich_fi_peek`) when it comes in, so the path that answers
the host runs no FEC. A late-entered call shows at its terminator.

## 6. Memory, contexts and diagnostics

| Resource | Value |
|---|---|
| RAM | Its own: a few counters, the last call and a 120-byte copy of the host's last header or terminator. The receive state (one flag) lives in the shared layer's lent memory. With YSF built in, the shared layer's frame buffer is 120 bytes, its transmit queue 960 and its uplink queue 3 frames, so the lent memory grows to 1,920 bytes ([hotspot-air.md](hotspot-air.md) 8). The decode's work area (about 720 bytes) is on the host link task's stack for the call only, in the poll and after a frame went up, never while a host command is answered |
| Debug link | View section `hotspot_air`: the shared keys `hsair.*` (`hsair.on` reads `YSF`; `hsair.code` the last call's `DG-ID<n>`), then `hsysf.head_ok head_bad` (headers and terminators read for the screen, or not) and `hsysf.lodev` (the last SET_CONFIG asked for low deviation) |

## 7. Switch

`CONFIG_HOTSPOT_YSF` follows `CONFIG_HOTSPOT`, `CONFIG_YSF` and the air interface: on where all three are. It is off in
the repeater variant (the hotspot carries DMR only there) and left out of the maximal build, as the other hotspot
switches.

## 8. Tests and what is not verified

| Test | Covers |
|---|---|
| `tests/host/hotspotYsfTest.c` | Through mmdvm.c and hotspot.c on a made-up provider, with core/ysf's engine on a second one as the far radio: SET_CONFIG with bit 04, the 13-byte status and its space, SET_MODE 03 and 00, NAK 2 and 4; a network call coded by core/ysf's call layer (no reply, 200 ms of the 77 pattern, the frames back to back, off after the hang, the far radio decoding the call, its call sign, DG-ID and voice); a host that paces itself as MMDVMHost does (status every 250 ms, a frame only while the space is above 1): one key-up, every frame, no fill (fails with a 4-frame queue: 23 of 32 frames sent); the terminator ending the transmission at once (fails without `is_end`), and a call without one ending after the hang; low deviation from SET_CONFIG's flag 08 and back to wide (fails without `air_now`); an RF call (01 per frame, 3 flywheel frames, 21), the carrier cut; DMR and YSF together; noise; late entry; the screen in both directions; the SFR (a stand-in) still on with YSF enabled; the transmit guard ([mmdvm-protocol.md](mmdvm-protocol.md) 2.15): a key-up cut at max_key_s, the duty budget, and a cool-down that starts in the lead-in (the next call starts with the whole lead-in); the host going away |
| `hotspotYsfTestSfr` | The same with the real SFR built in, and one test more: a duplex SET_CONFIG and SET_FREQ with RX = TX while YSF holds the radio leave the SFR off until SET_MODE 00, which turns it on ([hotspot-air.md](hotspot-air.md) 3) |
| `mmdvmTestYsf` | The DMR suite with the YSF mode built in: a host that doesn't enable YSF sees no change |
| `hotspotM17TestAir3`, `hotspotNxdnTestAir3` | The M17 and NXDN suites with all three raw modes built in, as the radios ship: YSF's larger frame buffer, ring and lent memory and the shorter uplink queue change the shared layer for every mode |

Not verified:

- Anything on air: the 4FSK pulse and deviation of the hotspot's transmission into a real YSF radio, and the
  receiver's lock on a real radio's call.
- MMDVMHost and YSFGateway with this modem: the startup, a call each way, the DG-ID and call signs on the screen.
- The prebuffer and hang against real network jitter.
- Low deviation on air: the profile's deviation is set, but no radio has measured it.
