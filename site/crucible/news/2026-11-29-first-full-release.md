<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 David Behnke -->
---
date: 2026-11-29
title: Crucible v0.3.0, the first full release
release: v0.3.0
---
Crucible v0.3.0 is out, and it is a full release: the update page selects it for your radio. The earlier test
releases are removed from the update page. There is no v0.2.0; that number was never released.

New in this release:

- **YSF VW and V/D mode 1**, beside DN. Set the voice mode and the deviation for each channel. Quick setting 6
  changes between DN and VW.
- **M17 voice** calls, receive and transmit, with your M17 callsign.
- **One call screen for P25, YSF and M17:** the caller's callsign shows in large letters. Dual watch panes show it
  too.
- **Settings > My radio** shows all your IDs in one list: DMR ID, NXDN ID, P25 ID, the YSF and M17 callsigns, the
  YSF radio ID, the radio name and the boot text.
- **A stored P25 radio default:** set the NAC and the talkgroup in **Settings > Talk & listen > P25**.
- **M17 destinations** can be a "#" address, for example #ECHO, or @ALL.
- **DMR privacy** is now a switch in **Settings > Privacy**. It is off by default, and each update turns it off.
- **Conventional NXDN** repeater access with your unit ID, and digital monitor on NXDN and P25.
- **Satellites:** 18 satellites, listen-only satellites, a UTC clock and pass squelch.
- **Install** on a radio with the manufacturer's firmware, on every Crucible radio.
- **[Documentation and FAQ](https://tinker.wc8mi.net/crucible/docs/)**, and **Make a backup** and **Restore** pages.
- **Audio:** each update turns **Mic AGC**, **Digital AGC RX** and **Digital AGC TX** on again. You can turn each
  off until the next update. The {{boards/dm32}} transmits DMR, NXDN and YSF at -30 dBFS, like the other radios.
- Fixes to dual watch, scan, P25 (also P25 Talk to) and APRS. Some came from two other firmware projects; CREDITS.md
  names them.

**The quick menu changed. Your keys move:**

| Key | Now |
|---|---|
| **3** | The setting of the mode: Tone, CC, Rooms, Rate, NAC or CAN. |
| **5** | TX frequency. Set it in the VFO. On a channel, set it in the channel. |
| **6** | The monitor: Monitor on FM, DMon on DMR, NXDN, P25 and M17. On YSF, Voice mode. |
| **8** | Who you call: Talk to on DMR, Talkgroup on NXDN and P25, Target on M17. |

DMon (DMR, NXDN, P25) and FM Monitor move from 5 to 6. NXDN Rate moves from 8 to 3. VOX is in **Settings** now, not in
the quick menu. The privacy key is gone: use **Settings > Privacy**.

YSF is still not complete: Group Monitor and data do not operate. The
[changelog](https://github.com/wc8mi/crucible/blob/main/docs/kf8sfork/CHANGELOG.md) lists all the changes.
Crucible's features are opinionated and some are not tested.
