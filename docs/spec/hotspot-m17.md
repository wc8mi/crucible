<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
<!-- Copyright (c) 2026 Henri Lavikainen OH6HL -->
<!-- Copyright (c) 2026 David Behnke -->

# The hotspot as an M17 modem

In hotspot mode the radio can also be an M17 modem for an M17-capable MMDVM host: the host's coded M17 frames go
out as 4FSK symbols, and what the receiver hears goes up as raw frames. The radio does no FEC and runs no voice codec;
the host codes and decodes everything. Built with `CONFIG_HOTSPOT_M17` ([build-config.md](../build-config.md)):
`core/hotspot/hotspotM17.c`, the M17 entry of the raw air modes ([hotspot-air.md](hotspot-air.md)), which holds what
every such mode shares: who holds the radio, the queues, keying and the SFR rule. This page gives M17's values and
what is M17's own. From Henri Lavikainen OH6HL's fork (GPL-3.0-or-later, [CREDITS.md](../../CREDITS.md)).

This page adds to [mmdvm-protocol.md](mmdvm-protocol.md), which still holds for everything not named here. It was
written from the M17 additions to the MMDVM modem protocol as the clean-room spec side described them (prose and
black-box hex traces of an M17-capable host against a fake modem), from [m17.md](m17.md) and from the M17 Protocol
Specification. The host meant is the M17 Project's MMDVMHost; hosts without M17 never send any of this.

State: host tested only (section 9). Nothing has been sent to or received from another M17 station by the hotspot.

## 1. What changes for a host

| Item | Rule |
|---|---|
| Protocol | 1, as before ([mmdvm-protocol.md](mmdvm-protocol.md) 2.3.1). No protocol 2 layouts |
| GET_VERSION | The description carries the marker ` M17 v1.6.0` (section 2) |
| SET_CONFIG | Modes bit 40 = M17, next to 02 DMR and 20 POCSAG. Payload 21 (M17 TX level) and 22 (M17 TX hang) are accepted and not used. State byte 07 accepted with M17 enabled |
| GET_STATUS | 14 bytes while M17 is enabled: frame offset 13 is the M17 space. Offset 3 reports 40 for M17, offset 4 state 07 |
| SET_MODE | 07 enters M17 (ACK) once M17 is enabled; NAK 4 otherwise |
| Commands | 45 M17_LINK_SETUP, 46 M17_STREAM, 47 M17_PACKET, 49 M17_EOT both ways; 48 M17_LOST from the modem |

Everything above appears only where the board's air interface provider can receive and transmit M17's profile
(`hal_air_t.fit` gives `AIR_FIT_RX` and `AIR_FIT_TX`, [air-interface.md](air-interface.md)). Elsewhere the build
answers as before: no marker, bit 40 dropped, the M17 commands NAKed with 2. A host that never enables M17 sees
nothing new but the marker: the DMR hotspot is unchanged.

## 2. The version marker

A protocol 1 description says nothing about modes, so the M17 host looks for the five characters `v1.6.` in it
(case sensitive, anywhere before a NUL) and turns M17 off for the session without them. It is the version text of
the reference hotspot firmware, which the host takes as "has M17". RadioFoundry sends no version of that firmware;
the suffix is there only for that test:

```
<product> <board> <build>[ SFR TS1>TS2 TS] M17 v1.6.0[ SPLIT1]
```

| Rule | Value |
|---|---|
| Where | After the SFR suffix, before the split duplex one ([mmdvm-protocol.md](mmdvm-protocol.md) 2.3.2) |
| Length | 11 characters. The description is built in 96 bytes (base text at most 63, SFR 15, marker 11, split 7), inside the 120-byte rule |
| Sent | Whenever the build has the M17 mode and the board's provider fits, M17 enabled or not |
| Kept out | ` ModeOffsets` and ` Lights`: either word makes the host send commands 0E and 0F, which this modem doesn't have |

## 3. Configuration, status and the SFR

| Field | Rule |
|---|---|
| SET_CONFIG modes, bit 40 | Kept where the provider fits (section 1); with it the host may write M17 frames |
| Payload 21, M17 TX level | Not used: M17's deviation is its profile's (2.4 kHz outer, [m17.md](m17.md) 2) |
| Payload 22, M17 TX hang | Not used: a hang keeps a duplex transmitter keyed after the last frame; a simplex modem unkeys |
| Payload 6, DMR color code | Sent with DMR off too: the host's `[DMR] ColorCode` (1 in an M17-only set-up). Kept for DMR; the hotspot screen doesn't show it while M17 holds the radio (section 7) |
| GET_STATUS offset 3 | 40 for M17 (the bit SET_CONFIG uses; the reference firmware reports 80; the host ignores the byte in protocol 1) |
| GET_STATUS offset 8 | 0 while M17 holds the radio (no DMR frames then) |
| GET_STATUS offset 13 | M17 space (section 5) while the host has M17 enabled, in states 00 and 07; 0 in states 02 and 06 |

**The SFR and M17 exclude each other.** The host reads offset 13 as M17 space in any status of 14 bytes or more, and
offset 13 is where the SFR debug bytes start ([mmdvm-protocol.md](mmdvm-protocol.md) 6.3). So while SET_CONFIG has
bit 40, the SFR trigger (simplex flag clear and RX = TX) is evaluated as if the flag were set: the SFR stays off and
its bytes never appear. Our bench tools never enable M17, so they see the SFR as before. A host with `Duplex=1`,
RX = TX and M17 enabled gets a simplex M17 and DMR hotspot instead of the SFR.

## 4. Who holds the radio

The air interface session and the DMR modem can't run together on one chip, and this version has one at a time:

| Host's modes | Idle (00) | DMR (02) | M17 (07) |
|---|---|---|---|
| 02 (DMR) | DMR | DMR | NAK 4 |
| 40 (M17) | M17 | NAK 2 | M17 |
| 42 (DMR and M17) | DMR | DMR | M17 |

With both enabled the hotspot listens for DMR while idle. SET_MODE 07, or M17 data written in idle (which switches to
state 07, as the reference modems do), hands the radio to M17: a network call goes out, and RF M17 is heard for as long
as the host stays in 07 (its mode hang: 3 s after a network call). SET_MODE 00 or 02 gives the radio back to DMR once
the M17 transmission has ended. An M17 call that starts on RF while the hotspot is idle on DMR is not heard: no dwell
cycling between the modes. For an RF M17 hotspot, enable M17 alone.

Taking the radio (`hotspot_dmr_release`): what the simplex DMR engine holds for the host goes out first (asked again
on each poll); then an uplink call open gets its DMR_LOST2, the SFR and the DMR modem stop, and the air session opens
on M17's profile. Giving it back closes the session and starts the DMR modem as at the hotspot's start. While M17
holds the radio, DMR_DATA1 and DMR_DATA2 get NAK 2.

The radio core does nothing new: in hotspot mode it keeps the board in its digital mode, tuned to the host's
frequencies, with the keying armed on the TX frequency as for DMR (radio_sm.c `hotspot_arm`); the provider keys inside
that, as `hal_air.h` rule 3 asks. SET_FREQ closes and reopens the session around the retune; an uplink call open gets
M17_LOST before the ACK.

## 5. Host to air

| Item | Rule |
|---|---|
| Frames | 45, 46, 47 and 49, each 00 and 48 bytes (frame length 34 hex): one 384-bit frame as it goes on air, sync word first, the payload already coded, interleaved and randomized. All four are queued alike; the sync word inside says what a frame is, the command byte is not looked at |
| Replies | Nothing on success. NAK 4: payload not 49 bytes. NAK 2: M17 not enabled, the hotspot not running, or state 02 or 06. NAK 5: the queue is full (and status flag 08 once) |
| Queue | 16 frames, 640 ms (`HOTSPOT_M17_RING`) |
| Space (offset 13) | Free frames less 2, the margin for frames already on their way when the status left: 14 when empty |
| Symbols | Each byte four dibits, the first in bits 7-6; +3 01, +1 00, -1 10, -3 11 ([m17.md](m17.md) 2) |

**Key-up.** A transmission starts once 5 frames are queued (`HOTSPOT_M17_PREBUFFER`, 200 ms of air), its EoT frame
is queued, or its first frame has waited 160 ms. Then a 40 ms preamble (one frame of +3 -3, the M17 specification's
minimum before an LSF), behind whatever idle the provider sends while the transmitter comes up, then the frames back
to back. The host has no jitter buffer: it writes each network frame as it arrives. The reference modems' preamble
of 500 ms plus the TX delay doubles as one (about 13 frames come in meanwhile, which is why a host needs an initial
space of about 15 there). Here the prebuffer does that job in 200 ms, and the queue's 14 free frames cover it: at
key-up about 5 frames are queued, and at network pace the space stays near 9.

**Running dry.** With the queue empty mid-transmission, the hotspot sends preamble frames while the provider's queue
runs low, up to 5 (`HOTSPOT_M17_HANG_FRAMES`, 200 ms), then ends the transmission: a network frame that comes late
carries on in the same transmission, and a call the network drops (no EoT: the host's network watchdog, or its time-out)
unkeys 200 ms after its last frame. A receiver loses its lock after its flywheel (two frames) and re-enters the call
late. The EoT frame with nothing behind it ends the transmission at once: off within one frame of it.

**Back to back.** An LSF that doesn't follow a preamble frame (a call queued behind another's EoT while still keyed)
gets a preamble frame of ours ahead of it, so receivers that look for an LSF behind a preamble find it. A packet
transmission from the host already starts with a 46 of all 77 (a preamble frame), so it goes out verbatim.

**TX flag** (status bit 01): from the first frame queued, through the prebuffer and the preamble, until the
transmission has left the air.

**SET_MODE 00 and DMR_ABORT** in M17: nothing queued goes out any more, a transmission ends after the frame on air.

## 6. Air to host

The receiver runs in states 00 and 07: the host switches to 07 only after it has taken the first frame, so uplink
frames go up in idle too. State 06 (POCSAG) receives without passing anything up.

| Item | Rule |
|---|---|
| Patterns | Stream FF5D, packet 75FF, EoT 555D (8 symbols each, one symbol error allowed while locked), and the LSF 55F7 behind the preamble's last 8 symbols (16 symbols, START_ONLY: an LSF only ever follows a preamble) |
| Search | The LSF pattern (one symbol error allowed in its 16) starts a lock. A stream pattern without error starts a late entry, held back (below). The packet and EoT patterns never start one: a packet transmission starts with an LSF |
| Late entry | The frame from a stream pattern found in search waits until the next frame, one frame (192 symbols) on, also starts with a stream pattern without error; then both go up, 40 ms late. Anything else there drops the first frame: nothing goes up, no M17_LOST (counted as `hsm17.rx_unconfirmed`) |
| Packet frames | Go up as 47 only in a lock that began with an LSF; a packet pattern in a late-entered stream counts as no sync |
| Frame | 384 hard-decided bits from the sync word, as received, sync errors included |
| Command | By the pattern that started the frame: 45 LSF, 46 stream, 47 packet |
| Payload | 01 (a sync was matched where the frame starts) or 00 (flywheel), the 48 bytes, then the RSSI as two bytes, 00 and the raw byte of [mmdvm-protocol.md](mmdvm-protocol.md) 5.4, when the radio knows it (payload 51) |
| Locked | The next sync is looked for one frame (192 symbols) on. A frame without one still goes up, with byte 0 = 00 and the last command (46 after an LSF). At the third frame time without a sync: M17_LOST (`E0 03 48`) instead, and searching again |
| EoT | The EoT pattern where a sync is due: M17_EOT (`E0 03 49`), no frame, no M17_LOST after it |

**Noise.** All four patterns are outer symbols only, and clipped receiver noise slices mostly to outer symbols, so an
8-symbol pattern turns up in noise many times a minute. A search that locked on any of them sent noise up as 47 (or
46) with two flywheel frames and M17_LOST, and the host logged "ignoring packet frame without a link setup frame" each
time. The rules above keep noise from the host: in the host test, two minutes of uniform random symbols send nothing
up (265 frames before), and a minute of random outer symbols, the worst case, a handful of chance calls (1,005 frames
before). No carrier or RSSI gate is applied: whether the radio's carrier indication holds while the air interface
receives is not verified.

**Timing.** Frames go up as the provider's receive chunks complete them (30 ms of symbols on some providers), so two
frames can reach the host 30 ms apart and the next 60 ms: never ahead of their air time, 40 ms on average.

The receiver's timing is the soft modem's; the patterns are found by the framer
([air-interface.md](air-interface.md) 5). A sync found one or more symbols away from where it was due, after a missed
one, realigns the receiver: that sends M17_LOST and then the frames from the new sync (the host enters the call again
late). Frames wait in a queue of 4 (160 ms) for the host link task, which empties it every 5 ms; a full queue drops
the frame and sets status flag 04 once.

## 7. The hotspot screen

While M17 holds the radio the hotspot screen ([14-hotspot.md](../user/14-hotspot.md)) shows M17, not the DMR session:

| Item | DMR | M17 |
|---|---|---|
| Mode word in the status strip (tall screens) | DMR | M17 |
| Third line | `CC<color code>` and the power | `CAN <n>` and the power; the CAN only once a call was noted |
| Last call | RF or Net, source ID, talk group or ID | RF or Net, source call sign → destination call sign (`@ALL` for broadcast) |
| State | READY, RX RF, TX NET | the same; RX RF while the receiver holds a lock on an M17 call |

The radio decodes one thing for this: each call's LSF, once, with core/m17's `m17_lsf_get` (derandomize,
deinterleave, Viterbi, CRC) and `m17_addr_decode`. It runs in the host link task's poll, never in the provider's
task:

| Direction | LSF decoded |
|---|---|
| RF to network | The 45 with a sync flag, after it went up; once per call (until its 49 or 48) |
| Network to RF | The 45 the host wrote, copied when queued and decoded at the next poll (5 ms) |

The host never sends its CAN to the modem; the CAN shown is the last call's, from its LSF's TYPE field. A network
call carries the host's own CAN; an RF call the transmitting radio's (which the host may reject). A late-entered call
(LSF missed) and an LSF whose CRC fails leave the last call as it was. The last call stays from boot; the DMR call and
color code stay in the view for when DMR holds the radio again.

## 8. Memory, contexts and diagnostics

| Resource | Value |
|---|---|
| RAM | Its own: about 180 bytes, the last call and the screen view's M17 fields included. Its session, framer buffer, transmit queue, uplink queue, the held late-entry frame and the host's last LSF (1.4 KB on a 32-bit core) live in the simplex DMR engine's data list memory (1,728 bytes), lent while M17 holds the radio, when that engine is idle. The LSF decode's work area (1 KB) is on the host link task's stack for the call only |
| Contexts | The host link task opens and closes the session, keys and clears; the provider's task runs the receive hooks and, once keyed, feeds the transmit queue. The queues between them have one producer and one consumer each |
| Debug link | View section `hotspot_air` ([hotspot-air.md](hotspot-air.md) 8): the shared keys `hsair.*` (`hsair.on` reads `M17` while M17 holds the radio; `hsair.code` the last call's `CAN<n>`), then M17's own counters since boot `hsm17.lsf_ok lsf_bad` (LSFs decoded for the screen: CRC good, failed) `hsm17.rx_unconfirmed` (late entries on a stream sync the next frame didn't confirm: dropped, nothing sent up) |

## 9. Tests and what is not verified

| Test | Covers |
|---|---|
| `tests/host/hotspotM17Test.c` | Through mmdvm.c and hotspot.c on a made-up provider, with core/m17's engine on a second one as the far radio: the marker, SET_CONFIG with modes 40 and 42 and any TX hang, the 14-byte status and its space, SET_MODE 07 and 00, a network call (no reply to any frame, the preamble then the frames back to back as written, off within a frame of the EoT, the TX flag throughout, the far radio decoding the call), NAK 4 and NAK 5 with nothing queued lost, the queue running dry with and without a late frame, a packet sent verbatim, back-to-back calls, an RF call in state 00 (45, 46 per frame, 49, no 48, the frames as the far radio coded them), the carrier cut (two flywheel frames, then 48), SET_FREQ during an RF call, DMR and M17 together, the host going away. Also frames recorded from an M17 host, decoded by core/m17 (sync first, MSB first) and sent on air verbatim. The receiver on noise (uniform: nothing up in 120 s; outer symbols only: a handful of chance calls in 60 s, never a 47), packet patterns without an LSF and a lone stream pattern (nothing up, no 48), a late entry (46 from the first frame heard, frame numbers in a row, no 45 or 48). The screen's view: no call before an LSF, a network call from the host's LSF at the next poll, an RF call from the LSF going up with its CAN, RX while a call is heard, a damaged LSF leaving the last call, DMR's view back after M17 |
| `tests/host/uiFlowTest.c` | The hotspot screen in DMR (CC, DMR call) and in M17 (CAN, call signs, nothing of DMR's); on 240x320 the strip's mode word M17 or DMR |
| `mmdvmTestM17` | The DMR suite (`tests/host/mmdvmTest.c`) with the M17 mode built in: a host that doesn't enable M17 sees no change |
| `tests/hil/test_hotspot_m17.py` | On the radio, without transmitting: the marker, SET_CONFIG with M17, the 14-byte status with the space once M17 holds the radio, back to DMR |

Verified on air in Henri Lavikainen OH6HL's fork, on one radio with the M17 Project's MMDVMHost and M17Gateway (M17
only, CAN 0): the startup, calls from an M17 radio through the hotspot to the host and back from it (a local parrot, a
reflector's echo and info services), and a link to a reflector module. Not yet on air with this build, which runs the
same code on the shared layer and core/m17's own frames.

Not verified:

- The transmit pulse and receive margins of the provider ([m17.md](m17.md) 8).
- The prebuffer against real network jitter, and how long a dropped network call keys (200 ms of preamble).
- DMR and M17 enabled together on a real host: the switch to M17 at SET_MODE 07 and back at SET_MODE 00.
- The noise rules on the radio's own receiver noise: how often a chance late entry or LSF pattern still gets through
  (`hsm17.rx_unconfirmed` counts the late entries dropped), and how much a carrier or RSSI gate would add.
- The screen on the radio: the call signs and CAN from real LSFs in both directions.
