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

**Hold Up/Down** sets what occurs when you hold **Up** or **Down** on the Home screen:

- **Scan**: Push the key to go to the next channel. Hold the key to start a scan. Hold the key again to stop the scan.
- **Fast step**: Hold the key to go through the channels quickly.
- **Nothing**: Hold the key and nothing occurs.

## Transmit power
<!-- requires: TX_POWER_MENU -->

**Settings > Talk & listen > Default TX power** sets the power for the radio. On the Home screen, push **\***, then
**1**, to select a power now. Hold **OK** to save the power in the channel.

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

## Frequency check
<!-- requires: FREQ_CHECK -->

**Tools > Frequency check** measures the frequency error of your radio against a digital station that you receive.
Use a station that transmits frequently, for example a repeater. The tool is the last item in **Tools**.
It has no number key.

The screen shows these values:

- The difference in ppm. This is the station frequency minus the radio frequency.
- The band, the channel and the difference in Hz.
- **Steady** or **Unsteady**. Use only a **Steady** value.
- **Signals**. This is the number of transmissions in the value.

If the screen shows **Not calibrated**, the radio cannot measure the error on this band yet.

To apply the value to the Freq trim of that band:

1. Wait for **Steady**.
2. Push **OK**.
3. Select **Yes, apply** and push **OK**.

Apply the value only if the station frequency is accurate. A repeater can also have a frequency error.
After you apply the value, the measurement starts again. A new value near 0.00 ppm shows that the trim is correct.

## Diagnostics
<!-- requires: DIAG -->

Push **OK**, **6** and **7** to open **Diagnostics**. Push **\*** for the next page. Push **Back** to close.
