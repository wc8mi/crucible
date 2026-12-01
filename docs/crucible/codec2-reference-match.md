<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
<!-- Copyright (c) 2026 David Behnke -->

# Codec 2 3200 against other coders

Crucible's M17 voice codec (codec2-fixed-point 0.1.1, `third_party/codec2-fixed-point`, called by
`core/m17/m17_voice.c` with no gain of its own) was measured against three independent Codec 2 coders, without
radios. It already matches them: no change to the codec was needed. This page records the method and the numbers.

## Coders

| Tag | Coder | Source |
|---|---|---|
| fx | Crucible: codec2-fixed-point 0.1.1, integer only | this tree's submodule, 3da0b7e |
| mu | mutara-codecs' Codec 2: float, the reference | its `third_party/codec2` at ad7cae7, read only. The build used here gives mutara's own reference frames byte for byte |
| up | Upstream Codec 2 (David Rowe), `c2enc` and `c2dec` 3200 | 310777b |
| mod | Codec2-mod (the M17 Project), float | its main branch |
| o2 | Open25-DM32's `third_party/codec2-fxp` | codec2-fixed-point 0.1.0: the same code as fx, and the same output |

No code from these coders is in this tree. Each was wrapped in a command-line tool that encodes 16-bit PCM to 8-byte
frames and decodes them back.

## Method

| Item | What |
|---|---|
| Speech | seven 8 kHz clips: the two of `tests/data/voice`, and one clean voice as is, under fan noise, clipped, 12 dB quieter and hot |
| Tones | 300 to 3000 Hz at -6 and -20 dBFS |
| Level signals | white noise and pink-tilted noise at rms 1500; buzzes at 110 and 180 Hz, rms 3000 |
| Metrics | PESQ narrowband (mean of the seven clips); clipped samples; level out against in; frames byte for byte against mu's encoder; each 20 ms block's level against mu's decoder on the same frames |
| Paths | every encoder into every decoder |

## Results

| Path | Speech level | PESQ | Clipped samples |
|---|---|---|---|
| fx to fx | -1.91 dB | 2.326 | 0 |
| fx to mu | -1.90 dB | 2.311 | 6 |
| mu to fx | -1.91 dB | 2.343 | 0 |
| mu to mu | -1.89 dB | 2.325 | 12 |
| up to up | -1.89 dB | 2.323 | 12 |
| mod to mod | -1.91 dB | 2.317 | 0 |
| up to fx | -1.91 dB | 2.337 | 0 |
| mod to fx | -1.91 dB | 2.331 | 0 |

The speech level is the mean over the clips; the -1.9 dB is the codec's own, the same on every path. White noise,
pink noise and both buzzes come out within 0.1 dB of each other on every path.

| Check | fx | Spread among the float coders |
|---|---|---|
| Frames as mu's encoder writes them (speech) | 76-98 %; the rest a step of an energy or LSP index | mu and up 100 %; mod 99.6 % |
| Block level against mu's decoder, loud speech | within 0.15 dB on average at every loudness | mod: the same |
| Peak on the hot clip | 29,977 | mu 32,767 (clips) |

Our encoder's integer analysis breaks near-ties the other way on a few frames (codec2-fixed-point's README says so);
the decoder sees no level difference from it.

### Pure tones

A steady sine is a poor input for Codec 2: its LPC analysis is close to singular. Every coder loses 12 to 25 dB on a
-6 dBFS tone, and the float coders disagree with each other by up to 8 dB. Here fx's encoder differs most: on a
1 kHz tone at -6 dBFS it picks a pitch that is not a subharmonic of the tone (index 126, where the others pick 75),
and on -20 dBFS tones it writes 9 to 11 dB more energy than the float coders, which agree exactly. The decoders agree
on the same frames. Speech does not show it, so the codec is left as it is.

## Checks that hold it

| Test | What |
|---|---|
| `tests/host/codec2RefTest.c` | mu's frames for the test voice set (`codec2_ref.h`) decode here at mu's decoder's level (the set within 0.3 dB, loud frames 0.3 dB on average, 1.5 dB at worst); our encoder writes mu's frames for at least 70 % of them, and our pair plays at mu's pair's level within 0.5 dB |
| `tests/host/m17VoiceTest.c` | the codec's output bit for bit (hashes) |

Listening on radios against other makes is still to be done.
