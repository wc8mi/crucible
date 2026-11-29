<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
<!-- Copyright (c) 2026 David Behnke -->
---
title: Satellites
group: Data and tools
order: 20
requires: SATELLITE_TLE
summary: Find satellite passes and track FM satellites with Doppler correction.
---
The radio finds the passes of FM satellites and corrects the Doppler shift during a pass. It must have orbital data
(TLEs), your position and the time.
<!-- spec: docs/spec/satellite.md -->

## Load the orbital data

Use the [Satellite TLE page](../tools/satellite/index.html) of the Crucible site.

1. Connect the radio with the programming cable.
2. Click **Load latest TLEs (AMSAT and PE0SAT)**.
3. Select up to 18 satellites.
4. Click **Push to radio over USB/serial**.

The push replaces the satellite list of the radio. It does not change your channels. The radio shows a warning when
the TLEs are 14 days old.

## Track a satellite

1. Push **OK**, then **6**, and select **Satellite**.
2. Select a pass. The list shows the time to the start of each pass.
3. Push **OK** to track the pass.
4. Push **OK** again to stop.

The radio tracks in FM at 12.5 kHz. For SO-50, hold **OK** to send the 74.4 Hz tone for 2 s.

**Settings > Talk & listen > Pass squelch** sets the squelch during a pass. The default is **Open**.

## Date and time
<!-- requires: CLOCK -->

Pass predictions must have your correct position and the correct time in UTC. A radio with GPS gets both from a
GPS fix. A push from the Satellite TLE page also sets the time. On a radio without GPS, set both before you
track a satellite: see [Radios without GPS](aprs.md#radios-without-gps).

When the radio has no position, the pass list shows **No position: set it**. When it has no time, the list shows
**No time: set it**. Push **OK** on that row to open the setting.

Some radios lose the time when they are off: see the warning in [Set the date and time](aprs.md#set-the-date-and-time).
<!-- spec: docs/spec/clock.md -->
