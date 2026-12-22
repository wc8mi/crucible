<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
<!-- Copyright (c) 2026 David Behnke -->

# DM-1701 and MD-UV380: DTMF transmit quality (u257)

RadioFoundry [#1872](https://github.com/RadioFoundry/RadioFoundry/pull/1872) (`c803dcdad`, MIT, Spencer Fowler N4NQV)
reports distorted DTMF on the DM-1701 and MD-UV380 family and moves the pair from the AT1846S two-tone generator to
software synthesis through the PWM microphone path. This page records what is measured here, what is only simulated, and
what a person with a radio and an SDR must still check. **Nothing here was measured on a radio.** Crucible's firmware
is unchanged by this card; the PR adds a host test and the unwired `dtmf_synth_t` helper. The existing AT1846S backend
stays as it is, and is the fallback if the software pair is never taken.

## Local behavior (base `18d54cbfc`)

| Item | State |
|---|---|
| DTMF source | AT1846S tone1 and tone2 (`tone_start` in `boards/uv380_family/radio_uvf.c`), voice_sel = both tones |
| Restore | `tone_restore` rewrites the saved 0x59, 0x79, 0x3A, 0x7A and the microphone input (`hrc 4:0xE0`) |
| PWM audio (`audio_uvf.c`) | Built only with `CONFIG_NET_USRP`, which is off in every Crucible image |
| `CONFIG_DTMF` | On wherever `CONFIG_FM` is on |

## Where the figures come from

| Source | What it is |
|---|---|
| RadioFoundry's PR text | Second-hand. An SDR bench on a DM-1701 (digits `1 5 9 3 * #`, dummy load): other line -11 dB before, -33 to -38 dB after at 12.5 kHz, twist and deviation. HIL on a DM-1701 at `db885ad3`, and a tester on an MD-UV380 and MD-UV390 on air with an earlier commit. None of it was reproduced here, and none of it ran on a Crucible build |
| This page, host test | Simulated: arithmetic on the synthesis and a model of the PWM path |
| This page, flash and RAM | Real Arm builds from pinned trees. Not run on a radio |

## Measured on the host (simulated)

`tests/host/dtmfTxSpectrumTest.c` (`make -C tests/host run-dtmf-tx-spectrum`) feeds all 16 digits through the
synthesis, then through a model of the PWM path. The duty interpolation over nine 72 kHz periods and its carried
rounding error are RadioFoundry's `pwm_fill` from `boards/uv380_family/audio_uvf.c` (MIT), copied as written. The model of
the codec on top is new here: it takes each 8 kHz sample as the mean of its nine periods, the assumption `audio_uvf.c`
states ("the codec averages the periods"). The codec's real filter is not known.

Lines are the strongest non-pair line in the band, 300 to 3400 Hz inclusive, under the high tone. They are found on a
65536-point Hann FFT of the 0.5 s block (0.12 Hz apart). The scan covers the bins whose centers lie in the band: the
first is bin 2458 (300.05 Hz) and the last is bin 27852 (3399.90 Hz). The test finds both by walking the bin centers and
checks each edge bin, and the bin outside it, on a made-up spectrum (a spur beside an edge leaks into the edge bin, so
a real tone cannot show it). The search skips 30 Hz either side of each pair tone (the Hann main lobe is 4 Hz wide). For
the line the FFT selects, a direct Hann DFT at that frequency must agree within 0.02 dB; that validates the selected
line's amplitude, not that no larger line exists. Two synthetic spurs at -39.990 and -40.010 dBc (1534.5 Hz, between
bins) must read within 0.005 dB and fall on the right side of the -40 dB limit. A digit with no pair is refused and
leaves its result untouched, and the test checks that it never reaches the measurement.

| Stage | Result | Kind |
|---|---|---|
| PCM from `dtmf_synth_t` | at least 48.0 dB under the high tone, worst at 3304.8 Hz, 16 digits | simulated |
| After the PWM model | at least 46.4 dB under, worst at 429.4 Hz | simulated |
| PWM roll-off, high tone against low | 0.5 to 1.6 dB down (more the higher the pair), under the boxcar assumption | simulated |
| A soft limiter on two equal tones (model, not the chip) | strongest other line 3115 Hz (2 x 1209 + 697), -25.8, -17.4 and -12.5 dB at drives 1, 2 and 4 | simulated, informational |

A first version scanned a 10 Hz grid and missed lines between grid points. A 1 Hz scan gives -48.1 and -46.6 dB: the
real peaks are 0.1 and 0.2 dB higher, between grid points. In the limiter model 2 x 697 + 1209 = 2603 Hz and 3115 Hz
tie to 0.05 dB; the 1 Hz scan names 2603 Hz, the FFT 3115 Hz.

The limiter model shows the mechanism #1705 reports, third-order products, but is not calibrated to the AT1846S. Only
RadioFoundry's bench figure is evidence about the chip. #1872 sends the pair through the same PWM path (`audio_uvf.c`),
so RadioFoundry's own bench figures include whatever that path does; its `DTMF_SYNTH_PEAK_HIGH` is 2.4 dB over
`DTMF_SYNTH_PEAK_LOW` so that the pair arrives near equal after a receiver's 750 us de-emphasis. The boxcar roll-off in
the table above is only this page's model of the codec, so it says nothing about that tilt. The twist on a Crucible
build is unverified until the bench steps are run.

## Candidate for the size measurements

Base `18d54cbfc` (`origin/releases/0.16` when measured), plus RadioFoundry #1872 applied unchanged:

```
git worktree add --detach /tmp/cand 18d54cbfc && cd /tmp/cand
git cherry-pick -n c803dcdad        # one conflict, boards/uv380_family/audio_uvf.c, in the file header comment only
```

Resolve it by keeping our path `platform/stm32f4/hrc/i2s_pcm.c` and upstream's words "for USRP and DTMF, and the audio
probe. The PCM stream is DMR only; the FM transmit audio is built for DTMF without DMR too." Then
`git add -A && git diff --cached --full-index | shasum -a 256` gives
`0d70235a3f4fa24b0ebcc6dc687fd47f4a86808f68a66437cf23fd410626aa16` (8 files, 196 insertions, 35 deletions). The
base is a second worktree at `18d54cbfc`. Third-party sources, as pinned by `18d54cbfc`: FreeRTOS-Kernel `3a22924e0`,
cmsis-core `b7487de13`, cmsis-device-f4 `0fa0e489e`, codec2-fixed-point `3da0b7e47`, stm32f4xx-hal-driver `b6f0ed382`,
tinyusb `1a0e4020e`; point `RFOUNDRY_THIRD_PARTY` at a checkout of them ([building](../dev/building.md#worktrees)). The
maximal flags are `tools/ci.sh`'s: every `make print-config` switch except `print-unsupported`, `print-not-written`,
`print-maximal-skip` and `BENCH_DIAG P25_PARROT DEBUGLINK_DMRIP M17_TX_CAPTURE`, plus `print-maximal-vars`, with a
switch's missing parent dropped. Extras are the `[ci] extra` lists of each `boards/*/board.toml`.

Recipe for one row, the DM-1701 `debuglink-dmrip` extra, run again on a fresh tree for this page (the patch sha256 above
reproduced too):

```
export RFOUNDRY_THIRD_PARTY=<checkout>/third_party
make BOARD=dm1701 BUILD=/tmp/out CONFIG_DEBUGLINK_DMRIP=y CONFIG_SNMP=n CONFIG_RSSI_GRAPH=n CONFIG_BATTERY_GRAPH=n
# 737,664 B: over the 737,280 B region
sed -i '' 's/^COMMON := \$(CPUFLAGS) \$(OPT) /COMMON := $(CPUFLAGS) $(OPT) $(XOPT) /; s/^LDFLAGS += \$(OPT) -flto=auto/LDFLAGS += $(OPT) $(XOPT) -flto=auto/' Makefile   # macOS sed; GNU sed: -i
make BOARD=dm1701 BUILD=/tmp/out2 XOPT=-fno-jump-tables CONFIG_DEBUGLINK_DMRIP=y CONFIG_SNMP=n CONFIG_RSSI_GRAPH=n CONFIG_BATTERY_GRAPH=n
# 736,448 B
```

All builds: Arm GNU 15.2.1, isolated `BUILD=`, nothing flashed.

## Flash and RAM (real builds, not run on a radio)

The app region is 737,280 B (720 KB). "Room" is region size minus image; a negative number is a link failure. The
candidate adds 1,464 to 1,472 B of RAM on every image (131,068 B region, 108,368 B used at most).

| Image | Base | Room | Candidate | Room | Candidate + `-fno-jump-tables` | Room | Flag saves (base / candidate) |
|---|---|---|---|---|---|---|---|
| DM-1701 default | 733,376 | 3,904 | 734,424 | 2,856 | 733,144 | 4,136 | 1,260 / 1,280 |
| DM-1701 `debuglink-dmrip` | 736,616 | 664 | 737,664 | **-384** | 736,448 | 832 | 1,180 / 1,216 |
| DM-1701 `bench-diag` | 733,660 | 3,620 | 734,672 | 2,608 | 733,712 | 3,568 | 940 / 960 |
| DM-1701 maximal | 737,176 | 104 | 738,224 | **-944** | 737,024 | 256 | 1,180 / 1,200 |
| DM-1701 `chinese` | 722,280 | 15,000 | 723,436 | 13,844 | 722,000 | 15,280 | 1,416 / 1,436 |
| DM-1701 Hotspot | 559,872 | 177,408 | 560,892 | 176,388 | 560,476 | 176,804 | 392 / 416 |
| MD-UV380 default | 735,044 | 2,236 | 736,112 | 1,168 | 734,832 | 2,448 | 1,224 / 1,280 |
| MD-UV380 10 W | 735,088 | 2,192 | 736,152 | 1,128 | 734,872 | 2,408 | 1,228 / 1,280 |
| MD-UV380 maximal | 735,048 | 2,232 | 736,116 | 1,164 | 734,836 | 2,444 | 1,224 / 1,280 |
| MD-UV380 10 W maximal | 735,128 | 2,152 | 736,156 | 1,124 | 734,876 | 2,404 | 1,264 / 1,280 |
| MD-UV380 `chinese` | 723,924 | 13,356 | 725,100 | 12,180 | 723,664 | 13,616 | 1,396 / 1,436 |
| MD-UV380 Hotspot | 561,212 | 176,068 | 562,232 | 175,048 | 561,816 | 175,464 | 376 / 416 |

"Flag saves" compares the same tree with and without the flag. The DM-1701 `CONFIG_DMR=n` image was not rebuilt in
this round (an earlier round: +980 B flash).

Findings:

- Software synthesis costs about 1 KB of flash (+1,012 to +1,176 B) and 1.5 KB of RAM (the 1,440 B PWM buffer, the
  handler and the synthesis).
- Taken unchanged, it does not link in the DM-1701 `debuglink-dmrip` image (384 B over) or the DM-1701 maximal image
  (944 B over). Every MD-UV380 image keeps at least 1,124 B.
- Shipped images already link with LTO and LTO_3P (`platform/stm32f4/config.mk`), so that lever is used. Other measures
  on the candidate's DM-1701 maximal image (738,224 B, 944 B over):

  | Change | Image | Room |
  |---|---|---|
  | `-flto-partition=one` | 742,328 | -5,048 |
  | Arm GNU 13.3 in place of 15.2.1 | 739,932 | -2,652 |
  | `-fno-tree-switch-conversion` | 738,328 | -1,048 |
  | `-fno-inline-small-functions` | 738,052 | -772 |
  | `-fno-jump-tables` | 737,024 | **+256** |

- `-fno-jump-tables` is the only option tried that makes every measured row fit (the table is every row built; the other
  options were tried on the DM-1701 maximal image alone), with no feature, mode or backend dropped. It is a
  compiler flag for the whole tree (the scratch build adds `$(XOPT)` after `$(OPT)` in `COMMON` and in the LTO link
  line of the Makefile, then `XOPT=-fno-jump-tables`), so it changes the code of every image. Not measured: run time
  of the `switch` statements it turns into compare chains, the stack check, the other four boards of the platform, and
  every behavior on a radio. It is **not** applied in this PR.
- The candidate's own code is small: the 460 B of PWM code, `tx_dtmf` 438 B, `tone_sine` and its 65 B table. Trimming
  it by hand saves about 100 to 200 B and would change the backend, so it was not tried.
- Operator impact today: none, because no firmware changed. If the software pair were shipped as it is, the DM-1701
  `debuglink-dmrip` and maximal images would not build; only the flag above, an owner decision, avoids a cut.

## Bench steps (owner, with a radio; no radio was touched for this page)

Per radio (DM-1701, MD-UV380), lowest power into a dummy load, SDR on the demodulated audio. Digits: RadioFoundry's
bench table covers `1 5 9 3 * #`. Digits `0 4 8` are not in it and `* #` were not seen on a Crucible build, so use
all 16 on both images, at least `0 4 8 * #` beside the first set.

1. Send each digit from the base image at 12.5 kHz. Record the strongest line other than the pair, in dB under the
   stronger tone, and the twist (high against low) on the carrier. RadioFoundry's figures for comparison: -11 dB, twist
   -0.1 to +0.2 dB.
2. Check a DTMF decoder (an ASL3 node or any Q.23 decoder) reads every digit, 100 ms tone, 60 ms gap. RadioFoundry's
   HIL decoder result is not reproduced here.
3. Repeat on a build with the candidate (recipe above). Compare spectrum, twist after a 750 us de-emphasis
   (RadioFoundry: -0.4 to +1.8 dB), deviation and decoder result.
4. Restore: after the last digit and PTT release, check the microphone transmits at its usual level, a 1750 Hz burst
   and a CTCSS or DCS channel still work, and an FM transmit after DTMF has no tone left on the carrier.
5. Hold a digit and press another without releasing PTT; check no click and no leftover of the earlier digit.

Record the results in the bring-up records (`tools/bringup.py`), not in this page.

## Attribution

`dtmf_synth_t`, its peaks and its function names are RadioFoundry's (`c803dcdad`, MIT), kept unchanged so the next
upstream merge is clean. The test keeps RadioFoundry's MIT notice. From RadioFoundry it takes the Hann-windowed level,
the dB helper and the per-digit loop of `dtmfSynthTest`, and the PWM duty interpolation and rounding of `pwm_fill`
(Spencer Fowler N4NQV, MIT). New in Crucible: the codec-as-mean model, the FFT peak search and its band checks, the
limiter model and the failure handling. See [CREDITS.md](../../CREDITS.md).
