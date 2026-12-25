<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 David Behnke -->
---
date: 2026-12-04
title: Crucible v0.7.1: satellite passes and power tuning fixes
release: v0.7.1
seq: 1
---
Crucible v0.7.1 is out. It is a fix release. The update page selects it for your radio.

- **Satellite passes from a digital channel.** If you started a pass from a P25, NXDN, YSF, M17 or DMR AES channel,
  the radio did not open the squelch and did not transmit. Now the pass uses FM, and the radio goes back to your
  channel after the pass.
- **Power tuning on the {{boards/md9600}}.** On some radios, a factory value is below the minimum that the radio
  accepts, and the radio refused the save. Now the Channels page shows each value that the radio refuses, with the
  reason and the values that you can use. **Review changes** waits until you correct them. (Update: the website no
  longer has power tuning. See [Saved transmit power values](https://tinker.wc8mi.net/crucible/docs/channels.html#saved-transmit-power-values).)

Your settings and channels stay the same.
The update turns **Mic AGC**, **Digital AGC RX** and **Digital AGC TX** on again, as each update does.
