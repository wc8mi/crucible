<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
<!-- Copyright (c) 2026 David Behnke -->
---
title: Hotspot
group: Data and tools
order: 40
requires: HOTSPOT
summary: Use the radio as a DMR modem for MMDVMHost or Pi-Star, and as a single frequency repeater.
---
In hotspot mode the radio is a DMR modem for a computer with MMDVMHost, Pi-Star or a similar program. The computer
connects the radio to a DMR network, for example BrandMeister or TGIF. The radio sends and receives the calls of radios
near it on one frequency.
<!-- spec: docs/spec/mmdvm-protocol.md -->

The radio does not decode the voice in hotspot mode. Thus a radio without the AMBE codec file can be a hotspot.

## What is necessary

- A computer with MMDVMHost (Linux or macOS), or a Raspberry Pi with a Pi-Star image.
- The USB cable of the radio, or its programming cable on a radio without USB.
- **Settings > Connections > Hotspot allowed** on. This is the default.

## Prepare MMDVMHost

Set the modem port of MMDVMHost to the serial port of the radio. Use a simplex DMR hotspot. These are the important
lines of `MMDVM.ini`:

```
[General]
Duplex=0

[Info]
RXFrequency=438800000
TXFrequency=438800000

[Modem]
Protocol=uart
UARTPort=/dev/ttyACM0
UARTSpeed=115200

[DMR]
Enable=1
ColorCode=1

[DMR Network]
Enable=1
Slot1=0
Slot2=1
```

- On Linux the port is `/dev/ttyACM0` or the next number. On macOS it is `/dev/cu.usbmodem` and a number.
- Use one frequency for receive and transmit. The frequency must be in a band of the radio.
- The radio uses timeslot 2 only. Set network slot 2 on and slot 1 off.
- On USB the radio does not use the baud rate. The value 115200 is correct.
- `RFLevel` selects a power step. The [transmit limits](#transmit-limits) keep the power at 25 % or lower: on most
  radios, the lowest step.
- Set the other modes (D-Star, YSF, P25, NXDN, POCSAG, FM) to off. The radio refuses them.

On Pi-Star, select a USB MMDVM modem on the serial port of the radio, and use the settings above.

The radio gives its name to the computer as Crucible, the radio model and the firmware version.

## Start and stop

The radio starts hotspot mode when the computer opens the port and sends its first request. The screen then shows the
hotspot screen: the state, the frequency, the color code, the power and the last call. Push **OK**, **6** and **3**
(**Tools > Hotspot**) to see how to start hotspot mode.

In hotspot mode:

- **\*** changes between the hotspot screen and the diagnostics page.
- **PTT** does not transmit. The radio shows "Hotspot mode: PTT off".
- When the computer asks for a CW ID, the radio sends it in Morse on FM, on the hotspot frequency.

The radio stops hotspot mode and goes back to its channel when:

- you push **OK** or hold **Back**;
- the computer closes the port, or you disconnect the cable;
- the computer sends nothing for 20 s.

To prevent hotspot mode, set **Settings > Connections > Hotspot allowed** to off.

## Transmit limits

The makers design mobile and portable radios for short transmissions. As a hotspot or SFR, the radio limits its
transmissions to keep its power amplifier cool:

| Limit | Value | What the radio does |
|---|---|---|
| Power | 25 % at most | A higher `RFLevel` in `MMDVM.ini` gives this power. |
| Longest transmission | 180 s | It stops a transmission at this time. |
| Duty cycle | 50 % | It keeps a count that increases while it transmits and decreases at half that rate. A full count (after 10 minutes of transmission without a stop) stops the transmission. |
| Cool-down | 20 s at least | After a stop, it does not transmit until the cool-down is complete. |

<!-- unsure: these values are temporary; Dave's test on a dummy load sets them (ADR 013, step 6) -->

Thus, if the radio transmits for more than half of the time, the count becomes full. After a stop for the duty
cycle, the cool-down continues until the count is half full again: about 5 minutes with the limits above.
<!-- spec: docs/spec/mmdvm-protocol.md#215-the-transmit-guard -->

### What you see during a cool-down

- The radio receives and sends the calls that it hears to the network.
- The radio does not transmit. Calls from the network do not go out.
- MMDVMHost and Pi-Star show a NAK from the modem for each frame from the network. They then see that the modem has
  no space for frames.
- The hotspot screen shows **COOLING**.
<!-- unsure: MMDVMHost's log text for a NAK (Dave, Pi-Star check, step 6) -->

If the radio stops often, set a lower `RFLevel`. Also make the hang time of the repeater shorter, or turn it off. The
radio then stops its transmission between calls.

## M17 in hotspot mode
<!-- requires: HOTSPOT_M17 -->
<!-- spec: docs/spec/hotspot-m17.md -->
The hotspot can also be an M17 modem for MMDVMHost with M17Gateway. The computer codes the M17 frames, and the radio
sends and receives them. The radio does not decode the voice.

For an M17 hotspot, set DMR to off and M17 to on. These lines of `MMDVM.ini` are different from the DMR lines above:

```
[DMR]
Enable=0

[DMR Network]
Enable=0

[M17]
Enable=1
CAN=0

[M17 Network]
Enable=1
LocalAddress=127.0.0.1
LocalPort=17011
GatewayAddress=127.0.0.1
GatewayPort=17010
```

- `CAN` is the channel access number of the radios near the hotspot (0 to 15). MMDVMHost checks it, not the radio.
- Set the reflector in M17Gateway.
- With DMR and M17 both on, the radio listens for DMR. The radio does not hear an M17 call from a radio near it.
- The hotspot screen shows M17, the CAN of the last call and the callsigns of the last call. `@ALL` is a call to all
  stations.
- While M17 is on, MMDVM SFR does not start. The radio is a simplex hotspot.

## MMDVM SFR
<!-- requires: SFR -->
<!-- spec: docs/spec/sfr.md -->
In MMDVM SFR (single frequency repeater) the hotspot repeats a call from timeslot 1 on timeslot 2 of the same
frequency. It also sends the call to the network. Radios near the hotspot hear both.

To start MMDVM SFR, set `Duplex=1` in MMDVMHost and set the receive and transmit frequencies equal. `Duplex=0` or two
different frequencies stop it. An M17 mode that is on also stops it.

## Standalone SFR
<!-- requires: SFR -->
This feature is experimental. Some calls through a standalone SFR do not come through, and between some radios no call
comes through.

A channel can be a single frequency repeater without a computer. A different channel can be a user of that repeater.
Set the SFR role of the channel on the **Codeplug** page. The channel must have one frequency for receive and transmit.

In the DMR VFO, **Tools > Single-freq repeater** sets a role with no change to the channels. **Role** selects Off, User,
User (ERDM), Repeater or Repeater (ERDM style). **Inbound slot** selects TS1 or TS2.

| Role | What the radio does |
|---|---|
| Repeater | Repeats each call from the inbound slot on the other slot, 90 ms later. **PTT** does not transmit. |
| User | Transmits on the inbound slot, at the time that the repeater sets. Plays the copy that the repeater sends. |

All radios on the frequency must use the same inbound slot.

### SFR receive
<!-- requires: SFR_DUALPATH_RX -->
**Settings > Talk & listen > SFR receive** lets a user also take the copy of the talker. With **Dual-path RX**, the
radio takes each damaged voice frame from the other copy.

### SFR CW ID
<!-- requires: SFR_CWID -->
**Settings > Talk & listen > SFR CW ID** makes a repeater send its callsign in Morse every 5 to 30 minutes, after
traffic.

## Two radios as a duplex repeater
<!-- requires: HOTSPOT_SPLIT -->
<!-- spec: docs/spec/split-duplex.md -->
This feature is experimental. Two radios, each on a port of one computer, operate as one full duplex repeater. One radio
receives and the other transmits. The computer runs `tools/split_duplex_host.py` from the Crucible source.
