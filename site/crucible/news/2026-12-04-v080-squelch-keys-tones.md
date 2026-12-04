<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 David Behnke -->
---
date: 2026-12-04
title: Crucible v0.8.0: squelch, keys and digital tones
release: v0.8.0
seq: 2
---
Crucible v0.8.0 is out. The update page selects it for your radio.

- **Satellite passes are quiet until the pass.** Captain Don reported this on v0.7.1. Before the pass, the squelch
  could open on noise. Now the radio stays quiet until the satellite comes up, then opens the squelch. **Open**
  counts as the default level until you set a level during the pass. Captain Don is checking the fix on satellites
  now.
- **Experimental squelch closes after an unkey.** On a repeater, the squelch could stay open after the other station
  stopped. Now it closes.
- **Up and Down change the channel.** With the knob on Volume or Zone, Up and Down on Home, and the arrows on the hand
  microphone, changed the volume. Now they change the channel.
- **New key functions.** **Settings > Keys** has **Quick menu** and **OK**. On the {{boards/db25d}}, you can set the
  hand microphone's **P6** and **P7** keys.
- **Digital tones in each digital mode.** The digital start, end and idle tones play in DMR, P25, NXDN, YSF and M17.
- **Mic input auto.** On by default. While you talk in a digital mode, the radio sets **Mic input** for you.
- **New tools.** **Tools > RSSI graph**, the UTM position format and the battery voltage in **Tools > Diagnostics**.
- **Squelch for each FM channel.** Set it in the Codeplug Editor, with **Always open** as a new choice.

D-STAR is not in this release. Calls from a real D-STAR radio played at a high pitch. It comes back in a later
release when the cause is found.

The update turns **Mic AGC**, **Digital AGC RX** and **Digital AGC TX** on again, as each update does.
