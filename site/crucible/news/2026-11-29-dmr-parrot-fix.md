<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 David Behnke -->
---
date: 2026-11-29
title: Crucible v0.3.1 plays your DMR parrot
release: v0.3.1
seq: 2
---
Crucible v0.3.1 fixes two DMR problems. The update page selects it for your radio.

- **The DMR parrot on simplex plays.** A hotspot parrot that answered quickly could show "Other TG: not played".
  Now the radio plays it. Through a repeater, a parrot that answers right after your echo also plays.
- **A DMR call that restarts stays one call.** When the radio lost the call before any voice, it now continues the
  same call when the call comes back.

Your settings and channels stay the same. The update turns **Mic AGC**, **Digital AGC RX** and **Digital AGC TX** on
again, as each update does.

The site has a menu at the top now: **Codeplug**, **Satellites** and **Docs**. The channel editor has the name
Codeplug.
