<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
<!-- Copyright (c) 2026 David Behnke -->
---
title: Repeater
group: Data and tools
order: 41
requires: HOTSPOT SFR HOTSPOT_SPLIT
summary: Install the Repeater image, and use the radio as the RF part of an MMDVM hotspot or repeater.
---
The Repeater image is a second firmware for {{boards/md9600}}. With it, the radio is the RF part of an MMDVM hotspot
or repeater. A computer with Pi-Star or MMDVMHost does the network work. The radio sends and receives the DMR calls.

The Repeater image has the DMR and FM modes, the hotspot and the single frequency repeater (SFR). It does not have
P25, NXDN, YSF, M17, D-STAR, APRS or scan. For a radio that you use to talk, use the Normal image.

Other radios have the hotspot in their only image. For them, read the [Hotspot](hotspot.md) page. They do not show an
**Image** choice.

## Install the Repeater image

Use the Crucible installer, as for each update. The installer shows an **Image** choice for this radio.

1. Connect the radio, as on the **Update** page.
2. Under **Image**, select **Repeater**.
3. Read the warning. Then select **I want the Repeater image**.
4. Select a version, and click **Update**.

Your settings and channels stay. Each later update keeps the image that the radio has.

To return to the Normal image, do the same steps and select **Normal**. Then the radio has all the modes again. A
hotspot or repeater that uses the radio stops.

## One radio as a hotspot

Connect the radio to the computer with its USB cable. Then prepare Pi-Star or MMDVMHost as
[Prepare MMDVMHost](hotspot.md#prepare-mmdvmhost) tells: a simplex DMR hotspot, one frequency, network slot 2.

The radio does not decode the voice. Thus the AMBE codec file is not necessary.

## One radio as a single frequency repeater

In MMDVM SFR, the radio repeats each call from timeslot 1 on timeslot 2 of the same frequency. It also sends the call
to the network. Use MMDVMHost: Pi-Star cannot start the SFR. These lines of `MMDVM.ini` are different from the hotspot
lines:

```
[General]
Duplex=1

[Info]
RXFrequency=438800000
TXFrequency=438800000
```

- The receive and transmit frequencies must be equal. With two different frequencies, the radio is a simplex hotspot,
  but MMDVMHost operates as for a duplex modem.
- The radios near the repeater transmit on timeslot 1 and listen on timeslot 2.
<!-- spec: docs/spec/mmdvm-protocol.md#6-our-extensions-not-part-of-mmdvm -->

[MMDVM SFR](hotspot.md#mmdvm-sfr) on the Hotspot page tells more about the SFR.

## Two radios as a duplex repeater

This feature is experimental. Two radios, each on a USB port of one computer, operate as one full duplex repeater. One
radio receives on the input frequency. The other radio transmits on the output frequency.

Pi-Star and MMDVMHost cannot use the two radios yet. Today only `tools/split_duplex_host.py` from the Crucible source
operates them. This tool starts the two radios and keeps their clocks together, for a test on a bench.
<!-- spec: docs/spec/split-duplex.md -->

```
python3 tools/split_duplex_host.py --info /dev/ttyACM0
python3 tools/split_duplex_host.py --tx /dev/ttyACM0 --rx /dev/ttyACM1 \
    --freq-in 433.000 --freq-out 438.000 --repeat
```

- `--info` shows which radio is on a port.
- The frequencies are examples. Use the frequency pair that your band plan or coordinator gives.

Keep the two antennas apart, and use two frequencies far apart in the band. A transmitter near a receiver can make
the receiver deaf.

## Transmit limits

The radio limits its transmissions in each role, also in a duplex repeater.
[Transmit limits](hotspot.md#transmit-limits) on the Hotspot page gives the limits and tells what you see during a
cool-down.
