<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
<!-- Copyright (c) 2026 David Behnke -->
---
title: Settings
group: Operate
order: 40
requires: UI_SETTINGS
summary: The Settings menu, keys, transmit power, the display, language and battery saver.
---
To open **Settings**, push **OK**, then **7**. You can also push **\***, then **0**
([Keys](radios.md#keys) gives the keys of a radio without a keypad). Push a number key to open a
group. The radio saves each change immediately.

## Keys
<!-- requires: KEY_ASSIGN -->

**Settings > Keys** sets the function of each side key. Each key has a row for a push and a row for a hold.

| Setting | Default |
|---|---|
| **Long press time** | 600 ms |
| **Key repeat** | 120 ms |
| **Up/Down on Home** | **Channel** |
| **Hold Up/Down** | **Scan** |
| **Knob** | **Channel** |

**Hold Up/Down** sets what occurs when you hold **Up** or **Down** on the Home screen:

- **Scan**: Push the key to go to the next channel. Hold the key to start a scan. Hold the key again to stop the scan.
- **Fast step**: Hold the key to go through the channels quickly.
- **Nothing**: Hold the key and nothing occurs.

**Knob** sets what the knob does on the Home screen. The radio shows this setting only when it has a channel knob
and no volume knob.

- **Channel**: Turn the knob to go to the next channel. This is the default.
- **Volume**: Turn the knob to change the volume. To change the channel with the knob, push **VOL** first. The knob
  changes the channel until you stop for 3 seconds or push **Back**.

Set a side key to **Knob: zones** to change the zone with the knob. Push the key. The radio shows **Knob: Zones**
and **ZONE** on the status line. Turn the knob to go to the next zone. Push the key again to stop. When the radio
starts, the knob uses the **Knob** setting.

## Transmit power
<!-- requires: TX_POWER_MENU -->

**Settings > Talk & listen > Default TX power** sets the power for the radio. On the Home screen, push **\***, then
**1**, to select a power now. Hold **OK** to save the power in the channel. When you push the power key on the Home
screen, the radio goes to the next power and shows the new power.

{{boards/md9600}} has five power levels. The names are the same on the two bands.

| Level | Power |
|---|---|
| -L | The minimum power, for a station that is very near you. About 100 mW on UHF and 250 mW on VHF. |
| L | The factory 5 W row. |
| M | The factory 10 W row. |
| H | The factory 25 W row. |
| H+ | The maximum power: 40 W or more. |

The default is L. The power of a factory row is different on each radio and on each band. Measure the power with a
wattmeter. Earlier versions had a 1 W level. A channel or a setting on 1 W is now on -L.

## Display
<!-- requires: UI_COLOR -->

**Settings > Display** sets the color of the screen.

| Setting | Values |
|---|---|
| **Theme** | **Dark**, **Light**, **High contrast** or **Night (red)**. The default is Dark. |
| **Highlight color** | The color of the selected item. |
| **Filled status bar** | On or off. The default is on. |

## Fonts
<!-- requires: FONT_AA FONT_BIG FONT_XL -->

The screen shows smooth text and a larger font. There is no setting.

## Language
<!-- requires: LANG_ES -->

**Settings > Display > Language** sets the language of the radio to English or Spanish.

## Battery saver
<!-- requires: BATTERY_SAVE -->

**Settings > Power saving > Battery saver** stops the receiver for short times on an FM channel with no signal. The
default is **Off**.

## Frequency trim
<!-- requires: REF_TRIM -->

**Settings > Advanced > Freq trim UHF** and **Freq trim VHF** correct a radio that is off frequency. Each one moves
the receive and transmit frequency together. Freq trim VHF is for frequencies below 300 MHz. Freq trim UHF is for
frequencies above 300 MHz.

1. Measure the frequency error on each band with a frequency counter or a service monitor.
2. Write the error with the opposite sign, in ppm, in the setting for that band.

The range is -10 to +10 ppm. The default is 0. After an update from a release with one Freq trim, the two settings
start at the old value.

## Diagnostics
<!-- requires: DIAG -->

Push **OK**, **6** and **7** to open **Diagnostics**. Push **\*** for the next page. Push **Back** to close.
