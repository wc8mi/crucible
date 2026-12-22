<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
<!-- Copyright (c) 2026 David Behnke -->

# DM-1701 and MD-UV380: DTMF transmit quality (u257)

RadioFoundry [#1872](https://github.com/RadioFoundry/RadioFoundry/pull/1872) (`c803dcdad`, MIT, Spencer Fowler N4NQV)
reports distorted DTMF on the DM-1701 and MD-UV380 family and moves the pair from the AT1846S two-tone generator to
software synthesis through the PWM microphone path. This page records what is measured here, what is only simulated, and
what a person with a radio and an SDR must still check. **Nothing here was measured on a radio.** Crucible's firmware
is unchanged by this card; the PR adds a host test and the unwired `dtmf_synth_t` helper.

## Local behavior (base `18d54cbfc`)

| Item | State |
|---|---|
| DTMF source | AT1846S tone1 and tone2 (`tone_start` in `boards/uv380_family/radio_uvf.c`), voice_sel = both tones |
| Restore | `tone_restore` rewrites the saved 0x59, 0x79, 0x3A, 0x7A and the microphone input (`hrc 4:0xE0`) |
| PWM audio (`audio_uvf.c`) | Built only with `CONFIG_NET_USRP`, which is off in every Crucible image |
| `CONFIG_DTMF` | On wherever `CONFIG_FM` is on |

## Measured on the host (simulated)

`tests/host/dtmfTxSpectrumTest.c` (`make -C tests/host run-dtmf-tx-spectrum`) feeds all 16 digits through the candidate
synthesis and through a model of the PWM path (`pwm_fill`'s interpolation over nine 72 kHz periods, carried rounding
error, then the codec's 8 kHz average). Lines are the strongest non-pair line from 300 to 3400 Hz under the high tone.

| Stage | Result | Kind |
|---|---|---|
| PCM from `dtmf_synth_t` | at least 48.6 dB under, 16 digits | simulated |
| After the PWM model | at least 46.8 dB under | simulated |
| PWM roll-off, high tone against low | 0.5 to 1.6 dB down (more the higher the pair) | simulated, the codec's real filter is unknown |
| A soft limiter on two equal tones (model, not the chip) | strongest other line at 2 x 1209 - 697 = 1721 Hz, -27 to -14 dB by drive | simulated, informational |

The limiter model shows the mechanism #1705 reports (third-order products near 1720 Hz) but is not calibrated to the
AT1846S. Only RadioFoundry's SDR bench figure (-11 dB before, -33 to -38 dB after, on a DM-1701) is evidence about the
chip, and it was not taken on Crucible's build. The PWM roll-off means the 2.4 dB pre-emphasis tilt in
`DTMF_SYNTH_PEAK_LOW` and `_HIGH` was tuned on a bench that included it; whether the result is flat enough here depends
on the radio, so the bench decides it.

## Flash and RAM (real builds, not run on a radio)

Arm GNU 15.2.1, `make BOARD=<b> BUILD=<isolated>`; "candidate" is the base with #1872 applied (the PWM path built for
DTMF without `CONFIG_NET_USRP`, FM tone code removed, upstream `audio_uvf.c` conflict resolved by hand). The linker's
flash and RAM lines, bytes; the app region is 737,280 B (720 KB).

| Image | Flash base | Flash candidate | Delta | Room left, candidate | RAM delta |
|---|---|---|---|---|---|
| DM-1701 default | 733,376 | 734,424 | +1,048 | 2,856 | +1,472 |
| DM-1701 Hotspot | 559,872 | 560,892 | +1,020 | | +1,472 |
| DM-1701 `debuglink-dmrip` extra (tight) | 736,636 | **737,664** | +1,028 | **-384, does not link** | +1,472 |
| DM-1701 `CONFIG_DMR=n` (FM only) | 453,852 | 454,832 | +980 | | +1,464 |
| MD-UV380 default | 735,084 | 736,112 | +1,028 | 1,168 | +1,464 |
| MD-UV380 Hotspot | 561,248 | 562,232 | +984 | | +1,464 |

Findings:

- Software synthesis costs about 1 KB of flash and 1.5 KB of RAM (the PWM buffer, 720 B for each half, and the DMA
  handler). The MD-UV380 default keeps 1,168 B.
- Taken as it is, #1872 does not link in the DM-1701 `debuglink-dmrip` image, which fits by 644 B today. Making it fit
  would drop a feature, which Crucible does not do without the owner's word (`CRUCIBLE.md`). That is a decision for
  the owner, not part of this card.
- The maximal builds were not measured. They list `NET_USRP` in `MAXIMAL_SKIP`, so wiring DTMF to the PWM path adds it
  there too.

## Bench steps (owner, with a radio; no radio was touched for this page)

Per radio (DM-1701, MD-UV380), lowest power into a dummy load, SDR on the demodulated audio, digits `1 5 9 3 * #`:

1. Send each digit from the base image at 12.5 kHz. Record the strongest line other than the pair, in dB under the
   stronger tone, and the twist (high against low) on the carrier. RadioFoundry's figures for comparison: -11 dB, twist
   -0.1 to +0.2 dB.
2. Check a DTMF decoder (an ASL3 node or any Q.23 decoder) reads every digit, 100 ms tone, 60 ms gap.
3. Repeat on a build with the candidate wiring (apply `c803dcdad`, resolve `audio_uvf.c`). Compare spectrum, twist
   after a 750 us de-emphasis (RadioFoundry: -0.4 to +1.8 dB), deviation and decoder result.
4. Restore: after the last digit and PTT release, check the microphone transmits at its usual level, a 1750 Hz burst
   and a CTCSS or DCS channel still work, and an FM transmit after DTMF has no tone left on the carrier.
5. Hold a digit and press another without releasing PTT; check no click and no leftover of the earlier digit.

Record the results in the bring-up records (`tools/bringup.py`), not in this page.

## Attribution

`dtmf_synth_t`, its peaks and its function names are RadioFoundry's (`c803dcdad`, MIT), kept unchanged so the next
upstream merge is clean. The test is Crucible's, after RadioFoundry's `dtmfSynthTest`. See [CREDITS.md](../../CREDITS.md).
