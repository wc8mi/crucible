<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
<!-- Copyright (c) 2026 David Behnke -->
# D-STAR codec comparison: mbe2400 and ambe_dstar

A host-only bake-off of the two D-STAR voice codecs Crucible can use (no radio, no RF):

| Name here | What | License |
|---|---|---|
| RF | this tree's `core/mbe` 2400 bit/s front end (`mbe2400_*`, [mbe-2400.md](../spec/mbe-2400.md)) | MIT |
| mutara | `codecs/ambe_dstar` of mutara-codecs, built outside this tree | GPL-3.0-or-later |
| mbelib | mbelib's `mbe_processAmbe2400Data`, as a neutral third decoder | ISC |

The harness is [tools/dstar_bakeoff](../../tools/dstar_bakeoff/): `bakeoff.c` runs one codec, `run.py` runs the
matrix. Neither needs mutara-codecs or mbelib to build this tree; their paths are arguments. The audio and the
listening key stay outside the tree (`--out`), as AGENTS.md rule 2 requires.

Regula: u100. Dave's listening verdict is the last check and is not in this page yet.

## 1. Method

| Item | What |
|---|---|
| Inputs | `tests/data/voice` (test_transmission 2.1 s, ten_second_countdown 10.8 s), and from the countdown: noisy (white noise at 10 dB SNR), quiet (30 dB down), near-clip (peaks at -0.1 dBFS); synthesized DTMF (7 digits, -13 dBFS a tone) and tones (1 kHz at -10 dBFS, a 300-3400 Hz sweep) |
| Matrix | every encoder (RF, mutara) into every decoder (RF, mutara, mbelib) |
| Bit errors | 0, 1, 3, 5 % on the 72-bit voice frame, each bit independently. One seeded mask for each input and rate, applied to both encoders' frames alike |
| mutara-q | mutara's decoder acting on the quality it reports: a repeat frame decoded as erased, a mute frame as lost |
| Scores | against the input, after removing each pair's delay (measured once on the clean countdown) |
| LSD | log-spectral distance, dB: 256-point frames, level matched, frames within 45 dB of full scale only. Lower is better |
| segSNR | segmental SNR, dB, frames clamped to -10..35. A vocoder keeps no waveform, so this sits near -2 for every pair; it is reported because the method asks for it, not as a ranking |
| MOS | ViSQOL speech mode MOS-LQO (visqol-python 3.8.0, Apache-2.0, polynomial mapping), on 16 kHz copies. Speech inputs only. Comparable within this run, not with published ViSQOL figures |
| Cost | median host time a frame (Apple M-series, clang -O2). Recorded, not decisive |

The FEC is the frame's own: two Golay(24,12) words, the second whitened, and 24 unprotected bits. The K = 3
convolutional code of the D-STAR header (#219) does not cover voice frames, so the bit errors go straight onto the
72-bit frame.

## 2. Frame compatibility

| Check | Result |
|---|---|
| Byte order | the same 9 bytes. ambe_dstar's header numbers bits from each byte's top, but its bytes are mbe2400's bytes as they stand: mbe2400's Golay decoders find no errors in any of its frames |
| Data bits | each of ambe_dstar's 48 data bits is one mbe2400 field bit, in mbelib's ambe_d order (mbelib has one more, unused: ambe_d[24]) |
| Bit 66 | W1's bit 0. Both codecs send it as W1's extended-Golay parity bit. mbelib decodes W1 as Golay(23,12) and carries that bit as its unused spare. This settles the question #219 left open for this card |
| Silence frame 9E 8D 32 88 26 1A 3F 61 E8 | RF -93 dBFS, mutara -81 dBFS, mbelib -58 dBFS: silent everywhere |
| Digital silence in | RF sends exactly the silence frame. mutara sends a low-level speech frame (0e 46 12 2b ...), which RF plays at -95 dBFS |
| Field meaning | the same fields with the same roles (b0 tracks pitch alike: 64 61 61 62 against 68 63 62 62), but the quantizers do not agree in detail. The cross pairs below lose 0.7 to 1.3 MOS, and RF into mutara plays 7.3 dB loud |

Linking note: ambe_dstar's `fec_golay23_decode` has the same name as `core/fec`'s. Linked together, one silently
replaces the other (here mutara's decoder crashed). `run.py` links ambe_dstar as one object that exports only its
`dstar_*` API. Anyone vendoring it needs the same, or a rename.

## 3. Speech

MOS, then LSD in dB, at 0 / 1 / 3 / 5 % bit errors.

### Countdown (10.8 s)

| Pair | MOS | LSD |
|---|---|---|
| RF → RF | 4.20 / 4.13 / 4.00 / 3.77 | 10.5 / 10.6 / 11.0 / 11.4 |
| mutara → mutara | 4.27 / 4.22 / 4.15 / 3.92 | 10.1 / 10.2 / 10.4 / 10.9 |
| mutara → mutara-q | - / 4.22 / 4.16 / 3.93 | - / 10.2 / 10.4 / 10.9 |
| mutara → RF | 3.47 / 3.45 / 3.42 / 3.32 | 13.2 / 13.1 / 13.4 / 13.5 |
| RF → mutara | 2.90 / 2.86 / 2.84 / 2.77 | 15.7 / 15.7 / 15.7 / 15.8 |
| mutara → mbelib | 3.03 / 3.04 / 2.92 / 2.72 | 16.1 / 15.8 / 16.6 / 17.3 |
| RF → mbelib | 2.40 / 2.38 / 2.34 / 2.22 | 19.2 / 19.2 / 19.4 / 20.1 |

### Transmission (2.1 s)

| Pair | MOS | LSD |
|---|---|---|
| RF → RF | 4.20 / 4.14 / 3.90 / 3.78 | 10.2 / 10.3 / 10.8 / 11.6 |
| mutara → mutara | 4.32 / 4.31 / 4.00 / 4.16 | 10.0 / 10.0 / 10.6 / 10.2 |
| mutara → RF | 3.22 / 3.21 / 3.09 / 3.22 | 13.6 / 13.6 / 14.0 / 14.0 |
| RF → mutara | 2.98 / 2.94 / 2.80 / 2.97 | 15.1 / 15.1 / 15.4 / 15.6 |
| mutara → mbelib | 2.67 / 3.15 / 2.36 / 1.95 | 15.7 / 15.7 / 16.3 / 17.1 |
| RF → mbelib | 2.88 / 2.89 / 2.72 / 2.27 | 18.0 / 18.2 / 18.9 / 19.4 |

### Hard speech cases (MOS)

| Pair | Noisy | Quiet | Near-clip |
|---|---|---|---|
| RF → RF | 3.50 / 3.36 / 3.07 / 2.85 | 4.52 / 4.50 / 4.38 / 4.11 | 4.11 / 4.03 / 3.88 / 3.80 |
| mutara → mutara | 3.61 / 3.51 / 3.39 / 3.08 | 4.53 / 4.52 / 3.74 / 3.93 | 4.23 / 4.21 / 4.10 / 3.91 |
| mutara → mutara-q | - / 3.51 / 3.39 / 3.11 | - / 4.52 / 4.46 / 4.16 | - / 4.21 / 4.13 / 3.90 |
| mutara → RF | 2.65 / 2.60 / 2.51 / 2.46 | 3.99 / 3.98 / 3.94 / 3.91 | 3.29 / 3.27 / 3.29 / 3.22 |
| RF → mutara | 2.51 / 2.46 / 2.39 / 2.34 | 3.49 / 3.51 / 3.45 / 3.34 | 2.93 / 2.93 / 2.85 / 2.85 |

In noise, RF's LSD is lower (8.9 against 13.4 dB at 0 %) while mutara's MOS is higher: mutara changes the noise
spectrum more but keeps the speech clearer. Quiet speech at 3 and 5 % is the one place where mutara's own decoder
needs its quality flag: without it a few corrupted frames play as bursts (LSD 14.7 dB, MOS 3.74); with it, 4.46.

## 4. Tones (LSD, dB)

| Pair | DTMF | Tones |
|---|---|---|
| RF → RF | 30.3 / 30.3 / 30.4 / 31.2 | 41.0 / 41.4 / 41.8 / 41.9 |
| mutara → mutara | 19.7 / 19.9 / 20.5 / 21.0 | 23.8 / 24.3 / 26.1 / 27.5 |
| mutara → RF | 41.0 / 40.9 / 40.7 / 42.3 | 55.9 / 55.9 / 55.9 / 55.8 |
| RF → mutara | 34.9 / 34.7 / 34.6 / 35.0 | 49.7 / 49.6 / 48.7 / 48.2 |

mutara's encoder detects tones by default and sends tone frames; its decoder plays them. RF has no tone frames, and
neither decoder plays the other's tones well. No pair is good enough for DTMF signaling over the codec.

## 5. Cost

| | Encode | Decode |
|---|---|---|
| RF | 7 µs | 6 µs |
| mutara | 62 µs | 19 µs |
| mbelib | - | 152 µs |

Host times only. RF is fixed point, written for the radio's MCU. mutara needs 128 KB of stack per thread, more than a
radio task has.

## 6. Reading the results

- Self-pairs: mutara is slightly ahead on speech (0.05 to 0.15 MOS clean, a little more at 5 %). It is clearly ahead on
  tones.
- Robustness: both lose about 0.4 to 0.5 MOS from 0 to 5 % on clean speech. At 5 %, mbe2400 rejects 2.8 % of frames
  as bad.
- Cross pairs: each codec plays the other's frames intelligibly but 0.7 to 1.3 MOS worse. RF's decoder handles
  mutara's frames better than the other way round.
- mbelib, the neutral decoder, plays mutara's frames better than RF's on every countdown variant. On the short
  transmission clip at 0 % it does the reverse.
- What this does not show: either codec against a real radio's vocoder chip. On the air, the far end is that chip,
  not the other codec here, so the cross-pair numbers are the closest proxy for interoperability. A recording of a
  real radio's frames, or the chip's own decode of ours, would settle it. That needs hardware and is outside this card.

## 7. Listening set

`run.py` writes six items to `<out>/listening`: countdown at 0 and 3 %, noisy at 0 %, transmission at 5 %, quiet and
near-clip at 0 %. Each item has a `ref` WAV and four WAVs, A to D, for the four RF/mutara pairs in a random order.
The key is `<out>/key.txt`. The set is not committed.
