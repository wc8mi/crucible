<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
<!-- Copyright (c) 2026 David Behnke -->
---
title: D-STAR
group: Modes
order: 70
requires: DSTAR
summary: D-STAR DV voice, receive only.
---
Crucible receives D-STAR digital voice (DV). It does not transmit D-STAR. On a D-STAR channel, the radio does not
transmit when you push PTT. D-STAR is a registered trademark of Icom Incorporated.
<!-- spec: docs/spec/dstar.md -->

## Make a D-STAR channel

On the [**Codeplug** page](../channels/index.html), set the channel **Mode** to D-STAR. Then set these fields:

| Field | What it does |
|---|---|
| **UR** | The station that the call is for. Empty is a call to all (CQCQCQ). |
| **RPT1** | A repeater and its module, for example `N0ABC B`. Empty for simplex. |
| **RPT2** | The gateway of the repeater, for example `N0ABC G`. Empty for simplex. |

Set RPT1 and RPT2 together, or keep the two empty. The radio does not use these fields to receive. They are for
transmit in a later release.

The **Radio** tab has **MY callsign**, **Suffix**, **TX message** and **Show D-PRS position**. The radio does not
send the TX message, because it does not transmit D-STAR.

## On the radio

- **Settings > My radio** has **D-STAR callsign**, **D-STAR suffix** and **D-PRS position**. When the callsign is
  empty, the radio uses the YSF callsign.
- In the VFO, D-STAR comes after M17 in the mode list.
- The Home screen shows D-STAR and RX only. During a call, it shows the caller, the station that the call is for and
  the text message of the caller.
- The call screen shows the caller, the suffix, the repeater (or Direct) and the message. With **D-PRS position** on,
  it also shows the grid square of the caller.
- Dual watch shows the caller of a D-STAR call.
- Quick setting **6**, or **Monitor**, operates. Quick settings **3** and **8** are for FM only.

## What does not operate

- Transmit.
- Fast data (DD mode) and data from a computer.
- Reflector control from the radio.

## Limits

We tested receive with simulated signals only. Calls from D-STAR radios on the air are untested.
