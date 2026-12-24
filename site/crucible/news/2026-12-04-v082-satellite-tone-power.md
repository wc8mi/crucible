<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 David Behnke -->
---
date: 2026-12-04
title: Crucible v0.8.2: satellite wait tone and power fixes
release: v0.8.2
seq: 4
---
Crucible v0.8.2 is out. It is a fix release. The update page selects it for your radio, and your radio keeps the
image that it has (Normal or Hotspot).

- **Satellites: quiet until the pass.** Captain Don reported this on v0.8.1. While the radio waits for a pass, it
  listens for an RX tone that no station sends (254.1 Hz). Thus no signal and no noise opens the squelch before AOS.
  Home shows **R254.1** in the warning color during the wait. This is not an error in your channel. At AOS, the tone
  goes. When you stop the satellite, your channel gets its own RX tone again. The TX tone does not change. If the
  radio has no GPS fix, use Monitor to hear a pass.
- **{{boards/dm32}}: 500 mW from the radio's own calibration.** Some radios were too weak at 500 mW for a hotspot to
  hear. Now 500 mW gives about 0.6 to 0.75 W on each radio.
- **{{boards/dm32}}: power tuning.** The Codeplug Editor's **Power tuning** now works on this radio. A restore of a
  backup keeps the power tuning of the radio. (Update: the website no longer has **Power tuning**. See
  [Saved transmit power values](https://tinker.wc8mi.net/crucible/docs/channels.html#saved-transmit-power-values).)
- **{{boards/md9600}}: no buzz from the external speaker.** During a DMR transmission at high power, the external
  speaker could buzz. Now the speaker amplifier stays off while you transmit.

The update turns **Mic AGC**, **Digital AGC RX** and **Digital AGC TX** on again, as each update does.
