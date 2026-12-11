<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 David Behnke -->
---
date: 2026-12-04
title: Crucible v0.8.1: a hotspot image for each radio
release: v0.8.1
seq: 3
---
Crucible v0.8.1 is out. Each radio now has two images in the same release: the normal image and a **Hotspot**
image. The update page selects the normal image. Your radio keeps the image that it has.

The Hotspot image makes the radio an MMDVM hotspot for Pi-Star or MMDVMHost, in DMR, YSF, NXDN and M17. It can also
be a single frequency repeater. Two radios can be one duplex repeater, but not with the {{boards/db25d}}. The Hotspot
image does not have P25, D-STAR, APRS and scan. About shows "Hotspot build".

- **Pick it.** On the update page, select **Image > Hotspot**. To go back, install the **Normal** image. Your
  settings and channels stay.
- **Transmit limits.** The hotspot uses at most 25 % power, 180 s for each transmission and a duty budget. Then it
  stops to cool, and the hotspot screen shows COOLING. You must check the power, the duty cycle and the cooling of
  your station.
- **The hotspot screen** shows the caller first, the age of the call and the calls before it.

This is a patch release by choice: the normal images do not change. The {{boards/dm1701}}, {{boards/mduv380}} and
{{boards/md9600}} run the hotspot for the first time. See the [Hotspot](https://tinker.wc8mi.net/crucible/docs/hotspot.html) page.
