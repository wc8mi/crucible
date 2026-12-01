<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
<!-- Copyright (c) 2026 David Behnke -->

# Full-rate IMBE against other coders

Crucible's full-rate IMBE codec (`core/mbe`, P25 and YSF VW voice) was measured against three independent coders,
without radios. The levels and phases were then matched to one of them. The values are in
[mbe.md](../spec/mbe.md) 2.2. This page records the method and the numbers.

## Coders

| Tag | Coder | Source |
|---|---|---|
| rf | Crucible before this change: RadioFoundry's `core/mbe`, unchanged from upstream | this tree, `origin/main` at a212e6948 |
| fw | Crucible after this change | this tree |
| mu | mutara-codecs, imbe-native: the reference the levels were matched to | a local checkout, read only |
| yz | Pavel Yazev's imbe_vocoder (as in OP25) | the copy in P32 (`core/p25/imbe`) |
| o2 | Open25-DM32's fixed-point IMBE (MIT, from TIA-102.BABA-A) | `third_party/imbe` there |

No code from these coders is in this tree. Each was wrapped in a command-line tool that encodes 16-bit PCM to 11-byte
frames (u0 to u7, most significant bit first) and decodes them back. All coders read each other's frames.

## Method

| Item | What |
|---|---|
| Speech | seven 8 kHz clips: two from `tests/data/voice`, and one clean voice as is, under fan noise, clipped, 12 dB quieter and hot |
| Tones | 500, 1000, 1500 and 2000 Hz at -6 dBFS |
| Level signals | white noise and pink-tilted noise at rms 1500; buzzes at 110 and 180 Hz, rms 3000 |
| Metrics | PESQ narrowband (mean of the seven clips); clipped samples (all clips); tone SNR, the power within 40 Hz of the tone against the rest; level out against level in |
| Paths | every encoder into every decoder |

## Results

PESQ is the mean of the seven speech clips. Tone SNR is at 1000 and 2000 Hz. Clip is the count of samples at full
scale over all clips.

| Path | Speech level | PESQ | Clip | Tone SNR 1 kHz | Tone SNR 2 kHz |
|---|---|---|---|---|---|
| rf to rf | -0.6 dB | 2.66 | 1830 | 18.0 dB | 8.9 dB |
| rf to mu | -10.8 dB | 2.75 | 0 | 48.0 dB | 50.0 dB |
| mu to rf | +9.5 dB | 2.32 | 8113 | 18.7 dB | 15.7 dB |
| o2 to rf | +9.6 dB | 2.31 | 8879 | | |
| fw to fw | -0.5 dB | 2.79 | 31 | 42.5 dB | 43.5 dB |
| fw to mu | -0.7 dB | 2.89 | 0 | 46.8 dB | 48.7 dB |
| mu to fw | +0.2 dB | 2.82 | 30 | 38.3 dB | 43.0 dB |
| o2 to fw | +0.5 dB | 2.83 | 44 | | |
| mu to mu | -0.1 dB | 2.86 | 0 | 42.4 dB | 48.2 dB |
| o2 to mu | +0.2 dB | 2.96 | 0 | | |
| yz to fw | +1.6 dB | 2.49 | 3 | | |
| yz to mu | +1.3 dB | 2.55 | 0 | | |

The o2 and yz encoders take a subharmonic for some pure tones; those tone results say nothing about the decoders and
are left out. The yz and o2 decoders are noisier on steady tones: on our frames their 2 kHz tone SNR is 21 and 10 dB.

Level signals, out against in, after the change:

| Signal | fw to fw | fw to mu | mu to fw | mu to mu |
|---|---|---|---|---|
| White noise | -2.4 dB | -2.4 dB | -2.4 dB | -2.4 dB |
| Buzz, 110 Hz | -0.8 dB | -0.8 dB | -0.9 dB | -0.9 dB |
| Buzz, 180 Hz | -0.9 dB | -0.8 dB | -0.3 dB | -0.2 dB |

Before the change, white noise came through rf to rf at about 0 dB but through rf to mu at -15 dB: the encoder wrote
unvoiced bands 5 dB under mu's encoder, besides the 10 dB of the output gain.

## What was wrong

| Fault | Effect on the air |
|---|---|
| Output gain log2 7 (mbelib's), not the 2.27 of the other coders. The encoder divided by the same gain | Other radios heard Crucible about 10 dB quiet. Crucible played other radios about 10 dB hot: loud frames clipped in the decoder, before the receive AGC |
| Unvoiced noise synthesized 5 dB over the other decoders', the encoder 5 dB under to match | Fricatives (s, sh, f) about 15 dB quiet in other radios; hiss and high-band roughness in ours |
| Random phase offsets drawn anew each frame for the upper three quarters of the harmonics (TIA-102.BABA's rule, applied one harmonic early) | Each harmonic's phase broke at every frame boundary: a rough, gargled voice, noise around steady tones |

## Checks that hold it

| Test | What |
|---|---|
| `tests/host/mbeTest.c` | frames from the mu encoder (noise and a buzz) decode at the mu decoder's level, within 0.5 dB; the float reference decoder's level less 9.76 dB; an unvoiced band at 0.672 times its amplitude |
| `tests/host/imbeEncTest.c` | white noise through encoder and decoder 2.4 dB under the input, as through mu's pair |
| `tests/host/mbeExactTest.c` | the codec's output bit for bit (new CRCs) |

Listening on radios against other makes is still to be done.
