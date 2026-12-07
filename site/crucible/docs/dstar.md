<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
<!-- Copyright (c) 2026 David Behnke -->
---
title: D-STAR
group: Modes
order: 70
requires: DSTAR
summary: D-STAR DV voice: receive, and transmit to a station or a repeater.
---
Crucible receives and transmits D-STAR digital voice (DV). D-STAR is a registered trademark of Icom Incorporated.
<!-- spec: docs/spec/dstar.md -->

## Make a D-STAR channel

On the [**Codeplug** page](../channels/index.html), set the channel **Mode** to D-STAR. Then set these fields:

| Field | What it does |
|---|---|
| **UR** | The station that the call is for. Empty is a call to all (CQCQCQ). |
| **RPT1** | A repeater and its module, for example `N0ABC B`. Empty for simplex. |
| **RPT2** | The gateway of the repeater, for example `N0ABC G`. Empty for simplex. |

Set RPT1 and RPT2 together, or keep the two empty. When the two are empty, the radio sends DIRECT in the two fields.
For a personal access point, use its callsign in RPT1 and RPT2.

The **Radio** tab has **MY callsign**, **Suffix**, **TX message** and **Show D-PRS position**.

## Transmit
<!-- requires: DSTAR_TX -->

Push PTT on a D-STAR channel to talk. The radio sends:

- your callsign and suffix, and the UR, RPT1 and RPT2 of the channel;
- your voice;
- the TX message, when the **Radio** tab has one;
- your position (D-PRS), when **Send D-PRS** is on and the radio has a position.

Your callsign is the **D-STAR callsign** in **Settings > My radio**. When it is empty, the radio uses the YSF callsign.
When the radio has no callsign, the Home screen shows "No callsign" and PTT does not transmit.

To link or unlink a reflector, type the command in UR of a channel. For example, `REF001CL` links to reflector REF001
module C, and `U` unlinks.

## On the radio

- **Settings > My radio** has **D-STAR callsign**, **D-STAR suffix**, **Show D-PRS** and **Send D-PRS**. When
  the callsign is empty, the radio uses the YSF callsign.
- In the VFO, D-STAR comes after M17 in the mode list. A transmission from the VFO is simplex to CQCQCQ.
- The Home screen shows D-STAR and the power. During a call, it shows the caller, the station that the call is for
  and the text message of the caller.
- The call screen shows the caller, the suffix, the repeater (or Direct) and the message. With **Show D-PRS** on,
  it also shows the grid square of the caller.
- Dual watch shows the caller of a D-STAR call.
- Quick setting **6**, or **Monitor**, operates. Quick settings **3** and **8** are for FM only.

## The last message and position

**Tools > D-STAR heard** shows the last message and the last D-PRS position that the radio received. They stay after
the call. A call without a message or a position does not remove them.

- The top lines show the station, the time since the message came in, and the full message.
- Under the message, the page shows the station of the position, its grid square and the time since it came in.
- When the radio has its own position, the page also shows the distance and the direction to the station.
- The radio keeps a position only when **Show D-PRS** is on.

## What does not operate

- Fast data (DD mode) and data from a computer.
- Reflector control from a menu. Use UR in a channel.
- The radio as an access point for other D-STAR radios.

## Limits

We tested receive and transmit with simulated signals only. Calls with D-STAR radios on the air are untested.
<!-- unsure: Do Icom and Kenwood radios decode the voice of a Crucible radio? -->
