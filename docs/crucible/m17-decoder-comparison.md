<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
<!-- Copyright (c) 2026 David Behnke -->

# M17 receive: two integer Codec 2 decoders

Regula u86. Crucible decodes M17 voice with codec2-fixed-point 0.1.1 (`third_party/codec2-fixed-point`). The
DM32-nxdn-p25 fork has a second integer decoder, its "hi-fi" decoder. This page measures both against the
floating-point Codec 2 decoder, on a host and in emulators, without radios. It gives numbers only. Whether Crucible
takes the hi-fi decoder is the owner's decision.

## Decoders

| Tag | Decoder | Source | License |
|---|---|---|---|
| ref | Upstream Codec 2 (David Rowe), float, `codec2_decode` 3200 | 310777b | LGPL-2.1-only |
| mod | Codec2-mod (the M17 Project), float | 7c33428 | LGPL-2.1-only |
| fxp | codec2-fixed-point 0.1.1: Crucible today | this tree's submodule, 3da0b7e | LGPL-2.1-only |
| hifi | DM32-nxdn-p25's `codec2_hifi_3200_dec.c` (`CONFIG_M17_HIFI_DEC`), Henri Lavikainen OH6HL | dad941c3, in `integration/current/m17-codec2-hifi-decoder.patch` | LGPL-2.1-only |

No code from these decoders is in this tree.

The hi-fi decoder is two files, 1,071 and 35 lines. It needs only `unpack()` and `WO_BITS`/`E_BITS` from Codec 2;
codec2-fixed-point has both. The file says it is derived from Codec 2's decoder functions, step by step, but carries
only its author's copyright line. A copy would also need David Rowe's line.

The fork reports 4.5-6 dB SNR against the float decoder for its own earlier decoder (`m17-fixed-rx.patch`). That
decoder is not codec2-fixed-point, so the figure does not apply to Crucible.

## Method

| Item | What |
|---|---|
| Speech | the two clips of `tests/data/voice` (synthesized); LibriSpeech test-clean (CC BY 4.0), 20 speakers, 60 clips each nominal, loud, quiet and with noise at 15 dB SNR, plus four synthetic signals (silence, transitions, white noise at -40 and -60 dBFS): 244 files, from codec2research's eval set |
| Frames | `c2enc 3200` (ref's encoder), as another M17 radio sends them; for the test voices also fxp's encoder, as a Crucible radio sends them |
| Bit errors | random independent flips of 0.5, 1, 2 and 5 % of the codec bits, one fixed seed per file. This models errors left after M17's FEC; it is not a channel model |
| Envelope LSD | the distance of the spectral envelopes from ref's output on the same frames: 16 bands of 250 Hz, 20 ms frames, dB RMS, speech frames only. The main quality number |
| Per-bin LSD, SNR | the same against ref's waveform. Both also count differences of synthetic phase and of the unvoiced noise, which change the waveform but not the spectrum |
| STOI | intelligibility against the source speech (pystoi), 0 to 1 |
| Level | speech-frame level against ref, dB |
| Robustness | fxp and hifi under AddressSanitizer and UndefinedBehaviorSanitizer on every frame file above, plus 20,000 frames of random bytes |
| Cost | instruction counts per frame in QEMU with a counting plugin: Cortex-M4 (mps2-an386) and CK803S (XuanTie QEMU 0258f62b, smartl), Crucible's compiler flags (`-Os`, function sections, `--gc-sections`). Flash and static RAM from linked probe images; stack by painting |
| Output check | on both emulated CPUs each decoder's output is bit for bit the host's (checksums over 1,184 frames) |

PESQ is not used: its ITU reference code has its own license terms.

## Quality

All speech files of the corpus (240), frames from ref's encoder. Medians, except where marked.

| Bit errors | Decoder | Envelope LSD (dB) | 90th percentile | SNR (dB) | STOI minus ref's | STOI, worst file | Level (dB) |
|---|---|---|---|---|---|---|---|
| 0 % | fxp | 1.84 | 2.48 | 16.4 | 0.0000 | -0.0173 | 0.00 |
| 0 % | hifi | 0.30 | 1.43 | 27.9 | 0.0000 | -0.0064 | 0.00 |
| 1 % | fxp | 1.91 | 2.52 | 11.1 | +0.0002 | -0.0079 | -0.01 |
| 1 % | hifi | 0.24 | 1.48 | 26.1 | 0.0000 | -0.0035 | 0.00 |
| 2 % | fxp | 1.94 | 2.52 | 8.5 | +0.0001 | -0.0071 | -0.04 |
| 2 % | hifi | 0.35 | 1.43 | 20.6 | 0.0000 | -0.0068 | 0.00 |
| 5 % | fxp | 2.07 | 2.60 | 5.1 | +0.0009 | -0.0057 | -0.12 |
| 5 % | hifi | 0.53 | 1.61 | 12.4 | 0.0000 | -0.0101 | 0.00 |

Per condition, clean frames, envelope LSD median (fxp / hifi): nominal 1.83 / 0.67, loud 1.86 / 0.53, quiet
1.30 / 0.29, noisy 2.43 / 0.02.

The test voices, clean frames (two clips):

| Frames from | Decoder | Envelope LSD (dB) | SNR (dB) | STOI | ref's STOI |
|---|---|---|---|---|---|
| ref's encoder | fxp | 1.74 | 22.5 | 0.639 | 0.641 |
| ref's encoder | hifi | 0.62 | 40.5 | 0.641 | 0.641 |
| fxp's encoder | fxp | 1.72 | 22.6 | 0.639 | 0.639 |
| fxp's encoder | hifi | 0.06 | 53.4 | 0.639 | 0.639 |

- hifi follows ref closely: on many files within 0.1 dB and above 40 dB SNR. On some files a small difference in
  one frame moves the synthetic phase, and from there the waveform differs. Clean speech, per file: 0.01 to 2.16 dB.
- fxp differs from ref in the envelope on every file: 0.59 to 2.87 dB on clean speech, per file. mod differs from
  ref by 0.14 dB on the short test voice, so this is fxp's own and not a difference between the float decoders.
- Intelligibility (STOI) is the same for all three decoders to within 0.02 on every file, clean and with errors.
- Both play at ref's level: medians within 0.12 dB.
- codec2-fixed-point's README reports PESQ 2.676 for it and for mod, and that its author preferred it to mod in
  blind listening. Closeness to ref is not the same as sounding better. The listening set below is for that.

### Robustness

| Decoder | Sanitizer runs | Failures |
|---|---|---|
| fxp | 1,489 | 0 |
| hifi | 1,489 | 0 |

## Cost

### Instructions per 20 ms frame

1,184 frames: both test voices with clean frames, then the countdown with 1 % bit errors. Emulator instruction
counts, not cycles: memory wait states (CK803S code runs from SPI flash) are not in them.

| CPU | Decoder | Mean | 99th percentile | Worst | Decoder start |
|---|---|---|---|---|---|
| Cortex-M4 | fxp | 449,650 | 480,198 | 484,042 | 4,567 |
| Cortex-M4 | hifi | 356,908 | 460,498 | 537,892 | 91,751 |
| CK803S | fxp | 468,706 | 501,964 | 505,796 | 2,348 |
| CK803S | hifi | 418,524 | 546,847 | 639,280 | 14,502 |

A frame at 168 MHz is 3.36 M cycles. hifi's worst frame is 11 % over fxp's on the Cortex-M4 and 26 % on the CK803S.
Its start copies 11 KB of tables into its state.

The fork measured hifi on a CK803S radio: 4.7 to 12.6 ms a frame, against 2.5 to 6.5 ms for its earlier decoder, in
an 18 ms budget. codec2-fixed-point's README gives no radio timing for fxp. `core/m17/m17_bench.c` times the codec
on a radio through the debug link; it would need hifi added to time both.

### Flash and RAM

Probe images that call only the parts in use. The radios always link the encoder (for transmit), so the cost of a
change is the encoder-plus-decoder row.

| CPU | Parts | Code | Constants | Flash | State |
|---|---|---|---|---|---|
| Cortex-M4 | encoder + fxp | 14,524 | 12,000 | 26,524 | encoder 4,504, decoder 3,060 |
| Cortex-M4 | encoder + hifi | 13,912 | 22,632 | 36,544 | encoder 4,504, decoder 11,640 |
| CK803S | encoder + fxp | 15,906 | 11,981 | 27,887 | the same |
| CK803S | encoder + hifi | 16,354 | 22,872 | 39,226 | the same |

hifi adds 10,020 B of flash on the Cortex-M4 and 11,339 B on the CK803S.

| Stack in decode | fxp | hifi |
|---|---|---|
| Cortex-M4 | 1,188 B | 7,248 B |
| CK803S | 1,132 B | 7,240 B |

hifi's `synth_frame` alone has 6,832 B of local arrays.

### Fit in Crucible today

| Item | Today | With hifi as written |
|---|---|---|
| `m17_voice_mem_t` (encoder and decoder in a union) | 4,720 B | 11,856 B |
| Where it lives: C-SKY radios | the vocoder lend, `HAL_VOCODER_LEND_BYTES` 7,168 B | does not fit |
| Where it lives: STM32 radios with P25 | P25's idle block, 5,584 B on the DM-1701 | does not fit |
| Audio task stack, which runs the decoder | C-SKY 6,144 B, STM32 5,120 B | the decoder alone needs 7.2 KB |
| DM-1701 image | flash 91.5 %, RAM 80.8 %, CCM RAM 99.6 % | about 10 KB more flash |

To fit, a port would have to change the decoder, not only copy it:

- Keep the 11,276 B of tables in flash, as constants: the state drops to about 364 B. On the CK803S that costs speed
  (the fork copies them to RAM because its code and constants run from SPI flash).
- Move `synth_frame`'s arrays out of the stack: into the state (which then grows by the same amount) or into a
  buffer the caller lends.
- Or give M17 voice and the audio task more RAM.

## Listening

A blind set for the owner is in `~/ci-logs/m17-bench/` on the maintainer's machine: eight recordings, each decoded
by ref, fxp and hifi as A, B and C in a shuffled order. The key is in a separate file. It is never committed: part of
it is LibriSpeech speech.

## Reproducing

The harness is outside this tree, in `~/src/m17-bench` (host tools, the metrics, the emulator images and the
counting plugin) and `~/src/m17-bench-ck` on the C-SKY build host. Nothing in it builds into the firmware.
