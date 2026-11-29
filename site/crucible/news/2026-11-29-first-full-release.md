<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 David Behnke -->
---
date: 2026-11-29
title: Crucible v0.3.0, the first full release
release: v0.3.0
---
Crucible v0.3.0 is out, and it is a full release: the update page selects it for your radio. The earlier test releases
are still there when you select **Show test releases**. There is no v0.2.0; that number was never released.

New in this release:

- **YSF VW and V/D mode 1**, beside DN. Set the voice mode and the deviation for each channel. Quick setting 6
  changes between DN and VW.
- **M17 voice** calls, receive and transmit, with your M17 callsign.
- **Callsigns on the screen** for YSF and M17 calls, also in each dual watch pane.
- **Conventional NXDN** repeater access with your unit ID, and digital monitor on NXDN and P25.
- **Satellites:** 18 satellites, listen-only satellites, a UTC clock and pass squelch.
- **Install** on a radio with the manufacturer's firmware, on every Crucible radio.
- **[Documentation and FAQ](https://tinker.wc8mi.net/crucible/docs/)**, and **Make a backup** and **Restore** pages.
- Fixes to dual watch, scan, P25 and APRS. Some came from the Open25-DM32 and DM32-nxdn-p25 projects; CREDITS.md
  names them.

YSF is still not complete: Group Monitor and data do not operate. The
[changelog](https://github.com/wc8mi/crucible/blob/main/docs/kf8sfork/CHANGELOG.md) lists all the changes.
Crucible's features are opinionated and some are not tested.
