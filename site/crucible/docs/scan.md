<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
<!-- Copyright (c) 2026 David Behnke -->
---
title: Scan and dual watch
group: Operate
order: 20
requires: SCAN
summary: Scan a zone or a band, and watch two channels.
---
## Scan

To start a scan, push **OK**, **6** and **1**. You can also hold **Up** or **Down** on the Home screen, or set a
side key to **Scan**. On a channel, the radio scans the zone. In the VFO, it scans the band. To stop, push **Back**
on the Home screen, or hold **Up** or **Down** again.

During a scan:

- **PTT** transmits on the channel where the scan holds. If you push **PTT** during a search, the radio returns to
  the start. In the VFO, it restores both the receive and transmit frequencies. If the scan held on a different channel
  before, the first push only returns to the start. Push **PTT** again to transmit.
- Push the Options key on the screen to open **Skip for now**, **Stay here** and **Go to last heard channel**.
- A side key set to **Scan skip** skips the channel until the scan stops.

Set **Settings > Display > Scan display** to **Last caller** to show a **Last heard** list while the scan
continues. The list shows up to five channels, with the newest first. Each channel shows its latest caller and
talkgroup when the radio knows them.

- Push **Up** or **Down** to select a channel. The scan continues.
- Push **OK** to stop the scan and go to the selected channel. On a DMR channel, the radio also selects the
  talkgroup. The radio does not transmit.
- Push **Back** to stop the scan.

On a radio with the **Last heard** list, the scan shows that list instead. The list can then have calls from other zones.
If you push **OK** on a call from a different zone, you hear an error tone and the scan continues.

## Last heard
<!-- requires: LAST_HEARD -->

**Last heard** shows the last 20 calls that the radio decoded, with the newest call first. The list is the same on all
channels and in all zones. The list also shows calls that the radio did not play. When you set the radio to off, the
radio clears the list.

To open the list, push **OK** and select **Last heard** at the end of the menu. You can also set a side key to
**Last heard**, or set **Settings > Keys > Hold Up/Down** to **Last heard**.

The first line of a call shows the channel number, the caller and the time since the call. The second line shows the mode, the
talkgroup and the channel codes. **ENC** shows that the call is encrypted. Each caller has one entry for each talkgroup.

- Push **Up** or **Down** to select a call. The title then shows the zone of the call.
- Push **Back** to close the list.

Before you select a call, **PTT** operates as usual. When a call is selected, the bottom line shows the talkgroup that
**PTT** calls. If the line shows a reason, **PTT** does not transmit. After 30 s without a key, the selection ends.

To answer a call from a different channel:

1. Push **Up** or **Down** to select the call.
2. Push **OK**. The radio goes to the channel of the call.
3. Make sure that Home shows the correct talkgroup.
4. Push **PTT** to speak.

The talkgroup and the codes of the call are temporary. Push **Back** on Home to get your settings again. A change of
channel also removes them.

To call only the caller, push **#** and select **Reply privately**. On a radio without **#**, hold **OK**. Then push **PTT**.
This is possible for DMR, P25, NXDN and M17 calls.

| Bottom line | Cause |
|---|---|
| **Press OK to tune** | The call came on a different channel. |
| **Use Reply privately** | The call was for one radio. |
| **All call: no reply** | The call was for all radios. |
| **No target to reply to** | The call has no talkgroup to answer. |
| **Code differs** | The radio cannot find the correct code to send. |
| **Code not heard** | The radio did not receive the color code or the timeslot. |
| **Channel changed** | The channel is not the same as at the time of the call. |

If you push **PTT** immediately after a different key, the radio can show **Press PTT again**. Release **PTT**, then push it
again.
<!-- spec: docs/spec/radio-features.md#22b-last-heard-config_last_heard -->

## Scan settings

These settings are in **Settings > Talk & listen**.

| Setting | Values | Default |
|---|---|---|
| **Scan delay** | 1, 2, 3, 5, 10 or 15 s | 5 s |
| **Scan resume** | **Carrier**, **Time** or **Stop** | **Carrier** |
| **Scan hold** | 3, 5, 10, 15 or 30 s | 5 s |

Crucible uses a scan delay of 5 s. A radio with saved settings keeps its value. **Scan hold** applies only when
**Scan resume** is **Time**.

**Scan LED** is in **Settings > Display**.

When **Scan LED** is **On**, the green LED pulses every 2 s during a zone or VFO scan. The pulse continues while the
screen stays dark. The LED does not pulse during reception, transmit, scan hold, resume wait, pause, or dual watch. It
does not wake the screen or keypad. Every other LED signal has priority. Radios without a green LED hide this setting.
<!-- spec: docs/spec/radio-features.md -->

**Settings > Sound > Scan stop tone** plays a tone when the scan stops. It is off by default.

**Scan resume**, **Scan hold** and **Scan LED** are Crucible settings. RadioFoundry does not have them.

## Priority channel
<!-- requires: ZONE_PRIORITY -->

A zone can have one priority channel. A zone scan examines the priority channel first. It then examines it again
after each 2 other channels. When the scan holds on a different channel, the radio examines the priority channel
each 2 s.

To set the priority channel, push **OK**, then **4**. Push **#** on the zone, then push **#** on the channel. Select
**Set as priority**. In the zone, a `*` shows the priority channel. To remove it, select **Clear priority**.

## Dual watch
<!-- requires: DUAL_WATCH -->

Dual watch listens to two channels, A and B. Each channel can be in a different zone or in the VFO.

- To start or stop dual watch, push **\***, then **7**.
- To change between A and B, push **#**, then **1** (or **#**, **#**, **1** when a VFO pane is active and **VFO keys** is **Shortcuts**).
- **#** also opens **Change A**, **Change B**, **Caller** and **Stop**. On a VFO pane with **VFO keys** on **Shortcuts**, push **#** for frequency entry and **#**, **#** for these options.

During a call or a transmission, the channel with the call shows on most of the screen. It shows the caller, or why
the radio does not play the call. The other channel shows only its name and one line. The name line of the channel
with the call turns green, and a green line goes around that channel. The name line and the line around the channel
that transmits turn red. A radio without a color display shows the name line in inverse, and the word on the line
(**RX**, **TX** or **PTT**) gives the state.

**PTT** transmits on the selected channel. **Settings > Talk & listen > Dual watch delay** sets the time on each
channel. The default is 1 s. All Crucible radios have one receiver. Thus the radio can miss a call on the other
channel.

## Quick Watch
<!-- requires: QUICK_WATCH -->

Quick Watch is a view with five fixed favorite slots. Channel view is the other view of this kind. Quick Watch does not scan the whole zone or band.

1. Open **View** from the main menu (or the **View** key) and select **Quick Watch**.
2. Press **OK** on **Add channel...**, or assign **Pin to Quick Watch** in Channel view. The key pins only. Clear a slot from its menu to unpin.
3. **OK** on a slot opens its menu (**Hold here**, **Set channel...**, **Clear slot**, and more).

Push a key set to **Quick Watch** again to return to Channel view.
Or hold **Up** / **Down** again when **Hold Up/Down** is **Quick Watch**.
**Back** in the slot list does nothing.

**Skip channel for now** leaves a slot out until Quick Watch stops.
When you leave Quick Watch, the radio returns to the channel or VFO where you started.
The view shows signal bars with a history fade. Only a real call stamps history and Last heard. A decoded call that the radio does not play also counts.

On a tall display, **Down** past the last slot opens **Last heard** under the slots. On a 128×64 display, **Down** past the last slot opens **Last heard** as a second page. **Back** returns to the slots.

**OK** on a slot opens its menu. Select a call and push **#** to open **Reply privately** and **Pin to slot**. On a radio without **#**, hold **OK**. **Pin to slot** shows only when a slot is free.

A 160×128 display shows one **Heard** line for the newest call, if there is room. A 160×120 display keeps the bars and the PTT line.

When a slot holds a call, Quick Watch shows the receive screen with a five-position strip. The strip underlines the slot PTT uses when that slot differs from the one with the call.
<!-- spec: docs/spec/radio-features.md#22a-quick-watch-config_quick_watch--views-and-five-favorite-slots-adr-015 -->
