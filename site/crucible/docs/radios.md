<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
<!-- Copyright (c) 2026 David Behnke -->
---
title: Radios
group: Start
order: 40
requires: none
summary: The radios that Crucible operates on, how to put each in update mode and what each radio does not have.
---
Crucible operates on {{radios}}. This page comes from the build settings and the data of each radio.

Use update mode only when the Crucible site tells you to.

Each radio shows the features that not all Crucible radios have. The [Features](features.md) page shows all
features.

## Compatibility and tests

[Radio compatibility](../compatibility/index.html) compares the radios in one table. It shows each version of a radio,
the releases for it, the recovery steps and the tests that people did on it. A test shows the date, the firmware and
the features that it checked.


{{radio-table}}

## Keys

These pages name the keys of a radio with a keypad: **\***, **#** and **0** to **9**. Two radios have no keypad on
the front panel. On these radios, use these keys:
<!-- unsure: {{boards/db25d}}: Is the key labeled P1 on the radio, and where is it? (Dave, radio QA) -->

| Key on these pages | {{boards/md9600}} | {{boards/db25d}} |
|---|---|---|
| **\*** | **P1**, or **\*** on the hand microphone | **P1**, or **P6** on the hand microphone |
| **#** | **P2**, or **#** on the hand microphone | **P2**, or **P7** on the hand microphone |
| **0** to **9** | The hand microphone | The hand microphone |
| DTMF **A** to **D** | **A** to **D** on the hand microphone | **P4** to **P7** on the hand microphone |

On {{boards/md9600}}, Settings > Keys covers **P1** to **P4** and the orange key. On {{boards/db25d}}, it covers
**P1**, **P2**, **P3**, **TONE**, **VOL**, **B/E** and the hand microphone's **P4** to **P7**, **\*** and **#**.

Each key has a push row and a hold row. **Default** keeps the usual function. The radio keeps your choice after
power-off.

On {{boards/db25d}}, a change applies on the Home screen and in menus. **Reverse up/down on hand mic** swaps a tap of
**\*** and **#** (also any press function you set) when those keys feel reversed.

On {{boards/md9600}}, a change to **P1** or **P2** applies only on the Home screen. In menus, **P1** is always **\***
and **P2** is always **#**. When the keys are locked, hold **P1** to unlock them.

If you change every Quick key, hold **OK** on the Home screen to open Quick. On {{boards/md9600}}, change only the
push of **P2** and leave its hold on **Default** to open the actions of **#** with a hold of **P2**. If you change
the push and the hold of **P2**, **#** has no function on the Home screen.

On {{boards/db25d}}, you can select which speaker gives the sound. Go to Settings > Sound > Speaker. Select
**Radio**, **Mic speaker** or **Both**. **Both** is the default. Each firmware update sets **Both** again.

On one radio, **Mic speaker** and **Both** make the display darker. If this occurs, select **Radio** again.

On {{boards/db25d}}, you can set the FM receive level. Go to Settings > Sound > FM receive level. Select a level from
**0 dB** to **+12 dB**. **0 dB** is the default. A higher level makes FM louder. Use it to make FM as loud as DMR.

On {{boards/db25d}}, the **\*** and **#** keys of the hand microphone move down and up. Without the hand
microphone, select an item with the knob, then push **OK**.

## {{boards/md9600}} default image

The default image of {{boards/md9600}} keeps every digital mode and Satellite. The image leaves some menus out so
the firmware fits in the radio.

- **Tools** has no **Tone search** and no **RSSI graph**. The Home signal meter stays.
- **Tools > Position** is a page of text. The page shows the fix, the satellites, the position and the altitude.
  There is no sky plot. **Settings > Location > Position format** has no **UTM**. GPS stays on for APRS and
  Satellite.
- **Settings** has no **Signaling tones**. The radio keeps its own start, end and roger sounds. The 1750 Hz tone
  burst and the roger beep stay.
- **Settings > Advanced** has no **Crash log**. After a crash the radio still starts again. A computer that is
  connected over USB can still read the crash record. Put that record in an issue. The radio does not send a
  crash report.
- A zone has no priority channel. A zone scan treats each channel the same.

## {{boards/mduv380}} and {{boards/dm1701}} default images

On {{boards/mduv380}} and {{boards/dm1701}}, **Settings > Advanced** has no **Crash log** and
**Settings > Power saving** has no **Battery graph**. This gives space for the **Last heard** list. After
a crash the radio still starts again. A computer that is connected over USB can still read the crash record. The
radio does not send a crash report.

The [Features](features.md) page shows which radio has each menu.
