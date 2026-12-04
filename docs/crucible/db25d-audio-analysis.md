<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
<!-- Copyright (c) 2026 David Behnke -->

# DB25-D audio investigation

Reviewed on December 1, 2026. The installed firmware tag and the radio's RF hardware ID are unknown. The newest
Crucible tag checked was `v0.5.1`. The DBB hardware uses the BK4819. Older D64, D66 and D6T batches use the FD6818
receive path. Tools > Diagnostics shows the RF hardware under `rf`. [Radio reference](../user/23-radios.md)

## FM receive volume

Crucible `v0.5.1` uses separate volume maps for the two sources feeding the speaker amplifier. On DBB, FM comes
from the BK4819 and the volume control steps the low nibble of register `0x48`. Digital speech and beeps come from the
HR_C7000 line out, where the top step gives a nominal +12 dB. Each map can change the level by a different amount
at the same displayed step. [DB25-D hardware, section 3.3](../spec/hardware-db25d.md#33-keys-encoder-power-leds-audio)

Open RadioFoundry PR #1190 bench-tested a common 2 dB-per-step curve. It holds the BK4819 DAC nibble at 15 and
uses the chip's two receive gain fields to set the FM level. The HR_C7000 line-out path follows the same curve with
a separate +15 dB trim. Using the same recorded voice through each mode, the PR reports FM and digital levels
within 0.5 dB at steps 3, 7, 12 and 16 for the modes compared at each step. Wide and narrow FM were within 0.4 dB
at steps 12 and 16. The PR leaves the FD6818 volume mapping equivalent and reports no bench test of that hardware.
The DB25-D volume commit `a291324de` is absent from Crucible `v0.5.1` and RadioFoundry's checked `main`.
[RadioFoundry PR #1190](https://github.com/RadioFoundry/RadioFoundry/pull/1190)

The BK4819 FM path targets the same top-setting gain word (`0xB3BF`) in both versions. The PR addresses the
relative level between modes. If FM is still too quiet at step 16, compare the same source at known narrow- and
wide-FM deviation and measure the chip output and speaker level. For a DBB unit, compare `v0.5.1` with the PR's
volume change at steps 3, 7, 12 and 16 with the same recording. Check full-volume clipping and mute. If the radio
uses FD6818, measure that path before choosing a gain change.
[Current board volume path](../../boards/db25d/radio_db25d.c) [BK4819 gain initialization](../../drivers/rf/bk4819/bk4819.c)

## Hand-microphone speaker

Radioddity documents a stock Appendix > Headset+Speaker / HandMic+Speaker menu. `LoudSpeaker`, `MicroSpeaker`
and `Loud+Mic Spkr` select the radio's loudspeaker output, the hand-microphone speaker or both. The radio's RJ45
connector carries speaker audio on pin 8. [Radioddity extended manual, section 10.9.5](https://radioddity.s3.amazonaws.com/2025-05-01_Extended_manual_for_Radioddity_DB25-D_PRO_-_DB40-D_-_GD-88_-_v3.4.pdf#page=106)
[RadioFoundry issue #177](https://github.com/RadioFoundry/RadioFoundry/issues/177)

Crucible drives the radio's speaker and has no output selector. The board notes identify PTA24 and PTA15 as the
active-low body and microphone speaker enables. Driving PTA15 low darkened the LCD backlight on the bench unit,
so the driver holds it high. The LCD backlight runs on PTA16's PWM, with PTA15 also required high in the current
display setup. [DB25-D hardware, section 3.3](../spec/hardware-db25d.md#33-keys-encoder-power-leds-audio)
[Radio driver](../../boards/db25d/radio_db25d.c) [Display driver](../../boards/db25d/display_db25d.c)

Compare stock speaker-only, mic-only and both at a fixed display brightness on the affected revision. Observe
PTA15, PTA24 and the backlight PWM while playing receive audio. If stock can run the mic speaker with a lit
display, the pin states and timing give a reference for the board implementation. Once the routing is verified,
the settings UI can expose Radio, Hand mic and Both. Check both FM and modem audio through each selection.

## P25 transmit pitch

The upstream port decoded all 72 P25 voice frames from the bench on the DB25-D. That test run heard neither P25
nor FM from the DB25-D transmit setup, so it supplied no evidence about transmitted pitch. The later C4FM
deviation correction measured the DM-32UV and DM-1701. Measure the DB25-D's own outer deviation and frame error
rate before attributing a received warble to the encoder.
[RadioFoundry PR #636](https://github.com/RadioFoundry/RadioFoundry/pull/636)
[RadioFoundry PR #644](https://github.com/RadioFoundry/RadioFoundry/pull/644)

Crucible PR #83 set the alternating sync bit in each transmitted IMBE frame. The tags `v0.3.0` through `v0.5.1`
contain it. The 87 vocoder parameter bits, including pitch, are independent of that sync bit.
[Crucible PR #83](https://github.com/wc8mi/crucible/pull/83)

The current checkout and `v0.5.1` use identical IMBE encoder code. `imbeEncTest` passed 58,871 checks,
including 308 settled voiced frames after alternating strong and weak pulses. The baseline and leveled
`p25VoiceTest` builds passed, and both synthesized speech fixtures matched their stored IMBE bytes. A temporary
host probe encoded a steady 155 Hz harmonic signal and a two-second 90–240–90 Hz sweep at 8 kHz, with and without
attenuating the low harmonics using a 350 Hz two-pole high-pass magnitude response. After skipping four startup
frames, each case had 96 voiced frames with zero octave jumps. Worst pitch error was 13 cents. These cases cover
steady and changing synthetic pitch. The stored speech bytes test repeatability and have no reference pitch track.
[Estimator and encoder tests](../../tests/host/imbeEncTest.c) [Speech fixture check](../../tests/host/imbeVoiceGen.c)

For a repeatable warble, compare the same phrase through a local P25 calibration build (`CONFIG_P25_PARROT=y`,
off by default) and a P25 transmission. Local playback exercises the mic and IMBE without RF. If it warbles, replay
the captured microphone PCM through the host encoder and compare its voiced pitch to the input. Inspect input
clipping, DC bias and timing first. The default P25 path already applies DC blocking. Compare the default
`-20 dBFS` P25 target against manual mic gain with both **Digital AGC TX** and **P25 TX level** Off to see whether
input leveling affects the symptom. If local playback is clean, compare the encoded frames with those recovered
by an independent receiver. `p25.tx_filler`, `p25.tx_underruns` and `p25v.tx_dropped` help locate delivery gaps.
The `txmic` view reports the raw mic mean and discontinuity across the two halves of each 20 ms block. If it
shows breaks, the shared HR_C7000 audio driver also counts incoming blocks overwritten before the audio task
reads them. The existing off-air test checks framing, timing and bit errors. Record deviation and carrier error
in the same run.
[P25 microphone and calibration spec](../spec/p25.md#52-microphone-input-leveling)
[P25 off-air test](../../tests/hil/test_p25.py) [Debug link views](../spec/debuglink.md)
[HR_C7000 PCM driver](../../platform/hrc7000/audio_pcm.c)

This investigation used source inspection and host tests. The installed build, hardware revision and a recording
of the reported P25 symptom remain unknown.
