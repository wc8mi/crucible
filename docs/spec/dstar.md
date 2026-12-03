<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
<!-- Copyright (c) 2026 David Behnke -->

# D-STAR DV receive

D-STAR digital voice (DV), receive only, on the air interface ([air-interface.md](air-interface.md)). Switch:
`CONFIG_DSTAR`, off by default; it needs `P25` and turns on `MBE2400` ([build-config.md](../build-config.md)). Sources:
JARL D-STAR specification sections 4.1 and 6, appendices 1 and 2. The frame, stream and D-PRS code is ported from a
GPL-3.0 firmware fork ([CREDITS.md](../../CREDITS.md)).

D-STAR is a registered trademark of Icom Incorporated. Crucible is not affiliated with or endorsed by Icom.

| Part | State |
|---|---|
| Air profile and the soft modem's 2-level path | written, host tested (`airSoftmodemTest`) |
| Header code (K=3) | written, host tested (`fecTest`) |
| Header, voice frame, slow data, a call's stream, D-PRS | written, host tested (`dstarTest`) |
| Voice codec | `MBE2400` ([mbe-2400.md](mbe-2400.md)): its frame is the voice field as sent (4) |
| Receive engine (7) | written, host tested (`dstarEngineTest`) |
| Codeplug: kind 9 and the radio record (8) | written, host tested (`dstarCodeplugTest`; the editor's `modes.test.mjs`) |
| Radio (9) | written, host tested (`radioCoreTestDstar`) |
| UI (10) | written, host tested (`uiFlowTest`) |

## 1. The air profile (`core/dstar/dstar_air.h`)

| Item | Value |
|---|---|
| Modulation | binary GMSK, BT 0.5, 4800 bit/s, +-1200 Hz: a 1 on the +3 level, a 0 on -3 |
| Transmission | a 64-bit preamble (1010...), a 15-bit frame sync, the 660-bit coded header, 96-bit voice frames, a 48-bit end pattern |
| Voice frame | 72 bits of voice, 24 of slow data. Frame 0 of each 21 carries the data sync in its slow data: 2016 bits apart |
| Header pattern | the preamble's last 9 bits and the frame sync (24 symbols), 1 error taken, start only. It opens its unit (`frame_at` 0); the coded header follows |
| Data sync | 24 symbols, 1 error taken, periodic; it sits at symbol 72 of its frame. A late receiver joins on it |
| Sense | each pattern in both senses: a received copy may be inverted. The pattern seen gives the sense |

## 2. The soft modem's 2-level path

A 2-level profile's sync fit takes 3 times the 4-level residual limit: GMSK's slow steps leave a residual the
4-level limit refuses, and 30 s of noise alone finds no sync at the wider one. The fit of a Gaussian profile (BT 0.5)
uses levels shaped by its inter-symbol interference: a symbol between two of the other sign is pulled toward zero.
Host test: 4 channels by 2 senses at 3 noise levels, and 30 s of noise alone with no sync found (`airSoftmodemTest`).

## 3. The header code

A rate 1/2 convolutional code, K = 3: G1 = 1 + D + D^2, G2 = 1 + D^2, two tail bits (`core/fec/conv.h`, the
constraint length from the polynomials).

## 4. Frames (`core/dstar/dstar.h`)

Bytes carry air bits earliest first in bit 0.

### 4.1 The header

| Item | Value |
|---|---|
| Fields | 3 flag bytes, RPT2, RPT1, UR, MY (8 characters each), the MY suffix (4): 39 bytes |
| FCS | CRC-CCITT reflected (0x8408), from 0xFFFF, inverted; low byte first after the fields: 41 bytes |
| Code | 328 bits and 2 tail bits through the K=3 code (3): 660 bits |
| Interleave | coded bit i to row i mod 24; rows 0 to 11 hold 28 bits, the rest 27; the rows sent in order |
| Scrambler | x^7 + x^4 + 1 from all ones, XORed over the 660 bits |
| Flags | byte 0 bit 7: data (DD), not voice; bit 6: through a repeater |

The decoder takes one soft value per air bit (`dstar_header_decode`) and returns the coded bits it corrected, or -1
when the FCS fails. Its memory (1,362 bytes) is the caller's. Host test, 200 headers each: all decoded at 1 % random
bit errors, at least 85 % at 3 %, 40 % at 5 %; no wrong header passes the FCS.

### 4.2 The voice frame

| Bits | What |
|---|---|
| 0 to 71 | voice: the `MBE2400` frame as the codec writes it. No adapter: read in D-STAR's channel order (DSD's table) with mbelib's whitening and Golay words, it gives mbelib's 49 bits (`dstarTest`) |
| 72 to 95 | slow data XOR 70 4F 93; in frame 0 the data sync 55 2D 16 |

The end pattern: 48 bits, 55 55 55 55 C8 7A, at the start of the unit after the last frame.

One bit differs from what mbelib reads: the voice field's bit 66 is the second Golay word's parity bit, which
`MBE2400` whitens with the word. mbelib and DSD read 23 bits of that word and ignore bit 66. If a D-STAR radio does
not whiten it, `MBE2400` counts one corrected bit in that word half the time; the parameters are the same. Open
until the codec cross-check with recorded frames (Regula u100).

### 4.3 Slow data

Five-byte blocks in two fields, the odd frame's then the even one's; the block's first byte is its type.

| Type | What |
|---|---|
| 0x3n | D-PRS: n bytes (1 to 5) of a GPS-A or NMEA line |
| 0x40 to 0x43 | the message, characters 5k to 5k + 4 |
| 0x5n | n bytes of the header (4.1) with its FCS |

## 5. A call's stream (`dstar_stream_*`)

The air framer finds the syncs and cuts the frames (7); the stream follows the superframe.

| Event | What the stream does |
|---|---|
| A header | a data header is ignored; else a call starts, the next frame is frame 0 |
| A frame with the data sync, no call | a call starts without a header (late entry), at frame 0 |
| A frame with the data sync where the count expects another | frame 0 again; slow data gathered so far is dropped |
| End pattern with 3 bit errors or fewer | the call ends |
| The message's four blocks | `message`, trailing spaces removed |
| A D-PRS line from `$` to CR or LF | `data`. A GPS-A line (`$$CRC`) is kept whole; a byte outside 0x20 to 0x7E drops the line |
| Header bytes, late entry only | the last 41 are checked against the FCS after each byte: radios differ in where the copies start. The first that passes is `header` |

A copy of the header spans 18 frames, so bit errors in the slow data delay it: at 0.2 % bit errors one arrives within
20 superframes (`dstarTest`). The signal lost (no sync for the framer's count) is the engine's to handle.

## 6. D-PRS (`dstar_position_parse`)

| Line | Taken when |
|---|---|
| GPS-A (`$$CRCxxxx,`) | the CRC (4.1's FCS over the text after the comma) matches, the source is the header's MY (an SSID or a module letter allowed), and the report is a position (`!`, `=`, `/`, `@`) |
| NMEA (RMC, GGA) | its checksum matches. A checked loss-of-fix report gives `DSTAR_POS_NO_FIX` |

Built only with `APRS` and `POSITION`.

## 7. The receive engine (`dstar_engine_*`)

The engine runs the stream (5) on an air interface session through the shared voice engine
([air-interface.md](air-interface.md) 7.1). Receive only: the session's transmit side refuses.

| Item | Value |
|---|---|
| Units | the header unit (the pattern and the coded header, 684 symbols) and the superframe (frame 0 to frame 20, 2016 symbols). The framer hands them over one voice frame at a time; its buffer is one frame |
| Why superframes | the framer counts a unit without its sync as a miss and, after a miss, searches every pattern at every symbol. Per-frame units would search all the time, and random voice bits match a 24-bit pattern with one error about once a minute |
| Header | its soft values (from the hard symbols when the provider gives none, in the sense the pattern gave) go to `dstar_header_decode`. A failed FCS is counted; the next data sync still finds the call |
| Late join | two data syncs a superframe apart. The first unit is not passed to the stream; the second starts the call. A false match in noise holds the framer for that one superframe; a header inside it is missed and the call joins late, its header from the slow data |
| Signal lost | 2 superframes in a row without the data sync (`lost_frames`): at most 840 ms after the signal stops without the end pattern |
| Retune | the framer starts over and the call in hand ends at once, from the retuning task |
| Sense | the pattern seen sets it for the unit; a late join needs both syncs in the same sense |

A 2-level profile's soft sync fit in the framer takes 3 times the 4-level residual limit, as the soft modem's does (2):
at the 4-level limit a sync with soft noise of a quarter of the level was refused.

Host test (`dstarEngineTest`): a call from its header in both senses; the message; late joins at six offsets; a header
that fails its FCS; a DD header; the signal lost; a retune; 10 s of noise; soft noise of 0.38 of the level (about 0.4 %
bit errors) with all 105 frames from the header; a provider without soft values.

## 8. The codeplug (`core/dstar/dstar_codeplug.h`)

Channel kind 9 ([channel-modes.md](channel-modes.md) 4), the id and the block of the source fork's editor, so its
codeplugs read the same here. The block's packing rules are the fork's ([CREDITS.md](../../CREDITS.md)).

### 8.1 The channel block

| Bytes | Field | Value |
|---|---|---|
| 0 to 7 | UR | whom the call is for; blank is CQCQCQ. A one-letter command (E echo, I info, U unlink) is stored in the last column |
| 8 to 15 | RPT1 | a repeater or hotspot, its module in the last column ("N0ABC B" is stored "N0ABC  B") |
| 16 to 23 | RPT2 | its gateway, the same way ("N0ABC  G") |

Space padded, upper case. RPT1 and RPT2 are both set or both blank (simplex, sent as DIRECT). A block shorter than
24 bytes, or none, is simplex to CQCQCQ. A field with a character the radio can't send (UR: A-Z, 0-9, `/` and space;
RPT: A-Z, 0-9 and space) reads blank. Receive does not use the route; transmit (stage 2) will.

### 8.2 The radio-wide record (key 0x0A09)

| Bytes | Field | Value |
|---|---|---|
| 0 to 7 | MY | our callsign: A-Z, 0-9 and `/`, space padded |
| 8 to 11 | Suffix | A-Z, 0-9 and space |
| 12 to 31 | Message | the slow-data TX message, printable ASCII |
| 32 | Flags | bit 0: show a caller's D-PRS position (off by default) |

A record of 20 bytes or fewer is the source fork's: its message alone. A record without byte 32 has D-PRS off. With
MY blank the callsign is the YSF record's when it fits 8 characters, else none.

### 8.3 The Codeplug Editor

`site/static/js/codeplug/mode_dstar.js` writes the same block and record. The block is written as the radio packs it;
a route the radio would refuse is a problem and is written blank. The record is written whole, with byte 32; the
editor sets bit 0 and keeps the other bits as read. With every field blank, D-PRS off and no other flag bit set, the
editor deletes the record. UR has a pick list: blank (CQCQCQ), E, I, U; other values are typed. CSV columns are
"D-STAR UR", "D-STAR RPT1" and "D-STAR RPT2"; the source fork's "D-STAR URCALL" and the bare "URCALL", "UR", "RPT1",
"RPT2" read as aliases. A blank cell is a blank field. The editor offers kind 9 and the record only to radios whose
features include `DSTAR`.

## 9. The radio (`core/radio/radio_dstar.h`)

D-STAR is an air mode of the radio core (`RADIO_MODE_DSTAR`), receive only.

| Item | Value |
|---|---|
| A channel | kind 9 runs as D-STAR where the board's provider receives the profile (`radio_dstar_fits`) and the frequency allows a digital mode; else it is parked. Bandwidth 12.5 kHz |
| VFO | D-STAR follows M17 in the VFO's mode cycle where the board receives it |
| Memory | the engine's block beside the voice path's: what the board's vocoder lends, else P25's or the other air modes' memory while they idle (`radio_dstar_mem.c`) |
| Voice | P25's voice path with the 2400 bit/s decoder (`p25VoiceBegin2400`), primed with 4 frames, P25's receive AGC. A frame that fails the codec's checks is concealed |
| Transmit | none: PTT is refused (`radio_air_ops_t.no_tx`), the provider opens for receive only |
| D-PRS | a caller's position is taken only with the radio record's D-PRS setting on and `APRS` and `POSITION` built; the source must be the header's MY |
| The view (`radio_view_t.dstar`) | the engine runs, a call heard and played, joined late, the header known, through a repeater; MY, suffix, UR, RPT1, RPT2, the message, the position. The last call stays after it ends |
| Debug link | the `dstar` view section ([debuglink.md](debuglink.md)); `DSTAR` in `features=` and the build's modes where the board receives it |
| Scan, dual watch | visit a D-STAR channel where the board receives D-STAR (`radio_dstar_receives`) |

Host test (`radioCoreTestDstar`): a far radio on the fake provider sends a call through a repeater with a message and
a direct call; the view, the counters and the debug link text; PTT refused; the channel left and taken again; a board
that can't carry the profile parks the channel.

## 10. The UI

| Where | What |
|---|---|
| Home | the mode is D-STAR; the chips show the power and RX only. While a call is heard: MY > UR, the message on the talk line |
| Call screen | UR as the title, MY large, `/SUFFIX via RPT1` or Direct, the message, and the caller's grid (6 characters) with a D-PRS position |
| Quick tiles | FM's: squelch and monitor work; tone and bandwidth toast "FM only: this is D-STAR" |
| My radio | D-STAR callsign (blank shows the YSF callsign's fallback, 8.2), D-STAR suffix, D-PRS position (On/Off, with `APRS` and `POSITION`). Dimmed "Not on this radio" where the board doesn't receive D-STAR |

The callsign takes A-Z, 0-9 and `/`; the suffix A-Z, 0-9 and space. Saving keeps the record's message and its other
flag bits; a record left all blank with no flag is removed.
