<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
<!-- Copyright (c) 2026 David Behnke -->

# Satellite pass map on 128x64 screens: proposal

On the larger screens, the Satellite screen shows a round "radar" map of the pass: the sky seen from above, with
north at the top. On the 128x64 screen there is no room for it under the text, so today that screen shows text only.

This proposal puts the same radar map **beside** the text on the 128x64 screen. Nothing else changes: the text is the
same, and the larger screens stay exactly as they are.

These pictures come from the screen simulator, enlarged 4 times. The radio draws the same pixels. They are mockups:
pick one, and the final version follows.

## How to read the map

| Part | What it shows |
|---|---|
| Outer circle | The horizon |
| Inner circle | 45° above the horizon |
| Cross | North-south and east-west; the center is straight up |
| N | North |
| Curved line | The path the satellite takes across the sky during the pass |
| Small square | Where the satellite is now (only while it is visible) |

The text on the left is the text the screen shows today:

| Row | What it shows |
|---|---|
| RX | The frequency you listen on, in MHz, corrected for Doppler |
| TX | The frequency you transmit on, in MHz |
| ↑ | When the satellite rises: "Now" while it is visible, else hours:minutes from now |
| ↓ | When it sets, in hours:minutes from now |

To make room, "MHz" is left off the frequencies. The map uses no new keys: Up and Down still pick the satellite.

## Today

The 128x64 screen today: text only, no map.

![Today: text only](today-128x64.png)

## Layout A: the map above the key hints

The map takes the right side of the screen, between the title and the key hint row at the bottom. The key hints stay
as they are.

Satellite visible now:

![Layout A, satellite visible now](a-visible-now.png)

Satellite rises later (no square, since it is not up yet):

![Layout A, satellite rises later](a-rise-later.png)

## Layout B: the map down to the bottom of the screen

The map also takes the key hint row's height, so it is a little larger. The key hints are cut short on the left.

Satellite visible now:

![Layout B, satellite visible now](b-visible-now.png)

Satellite rises later:

![Layout B, satellite rises later](b-rise-later.png)

## Other screens: unchanged

The larger screens keep the map under the text, as today. These are enlarged 2 times.

160x128:

![160x128, unchanged](other-160x128.png)

160x120:

![160x120, unchanged](other-160x120i5.png)

240x320:

![240x320, unchanged](other-240x320.png)
