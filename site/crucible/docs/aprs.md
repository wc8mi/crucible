<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
<!-- Copyright (c) 2026 David Behnke -->
---
title: APRS and GPS
group: Data and tools
order: 10
requires: APRS
summary: Send and receive APRS positions and messages, and use the GPS.
---
APRS sends your position and short messages. Push **OK**, **6** and **8** to open the APRS page. The callsign is the
first word of the radio name.
<!-- spec: docs/spec/aprs.md -->

The radio does not send a beacon until you set **Automatic beacons** to on. **Send position now** sends one position
at any time. Transmit only on amateur frequencies.

| Row | What it does |
|---|---|
| **Frequency** | A regional frequency, or **Custom**. |
| **Power** | **As channel**, or a power for APRS. |
| **Path** | The default is WIDE1-1,WIDE2-1. |
| **Interval** | Off, 1, 2, 5, 10 or 30 minutes. |
| **Send via** | AFSK, DMR or both. |
| **SSID** | 0 to 15. The default is 7. |

The radio sends a beacon not more often than one time in 30 s. **PTT** always stops a beacon.

## APRS on FM
<!-- requires: APRS_AFSK -->

The radio sends AFSK packets on the APRS frequency. **KISS on USB** lets a program on the computer use the radio as
a TNC.

## APRS over DMR
<!-- requires: APRS_DMR -->

The radio sends positions to a DMR gateway ID. The default gateway is 310999.

## Receive
<!-- requires: APRS_RX -->

The radio decodes APRS on the APRS frequency in FM. **Stations heard** shows the stations. A message to you shows
for about 8 s, and the radio sends an acknowledgment.

## iGate
<!-- requires: APRS_IGATE -->

The radio can send the packets it hears to APRS-IS. This operates with `tools/aprs_gate.py` on a computer, or
in USB network mode.
<!-- spec: docs/spec/aprs.md -->

## GPS
<!-- requires: GPS -->

**Settings > Location** has these rows:

- **GPS**: on or off.
- **Position source**: **Auto** uses the GPS, then the fixed position.
- **Fixed position**: a latitude and a longitude, or a grid square.

Not all radios have a GPS module, and not all versions of one model have it. {{boards/dm32}} has a module. Some
versions of {{boards/db25d}}, {{boards/md9600}} and {{boards/mduv380}} have a module. Other versions do not.
{{boards/dm1701}} has no module from the factory, but it finds a module that you add.
<!-- unsure: {{boards/db25d}}: GPS on some versions comes from Dave's memory. Confirm on a radio (QA). -->

You do not have to know the version of your radio. The radio looks for a GPS module by itself. When it finds one,
the status bar shows a GPS symbol. When it finds none, the **GPS** rows show **No GPS on this radio** and the GPS
screen shows **No GPS, or it is off**. The radio then uses the **Fixed position**.

## Radios without GPS
<!-- requires: GPS -->

Without a GPS module, the radio uses the position and the time that you set. APRS, DMR position and satellite passes
use them.

### Set your position

1. Open **Settings > Location > Fixed position**.
2. Select **Latitude** and push **OK**.
3. Type the degrees with 4 decimal places. For 33.7490, type 337490.
4. Push **Up** or **Down** to select N or S.
5. Push **OK** to save.
6. Do steps 2 to 5 again for **Longitude**, with E or W. For 84.3880, type 843880.

Longitude has 3 digits before the decimal point. The radio adds the first 0 for 20 to 99 degrees. For 10 to 19
degrees, type the 0: for 12.5000, type 0125000.

You can type a grid square instead. Select **Grid**, push **OK**, type 4, 6 or 8 characters (for example EN82mn), then
push **OK**. The radio uses the center of the square. 6 characters are enough for APRS and satellite passes.

Set **Position source** to **Auto** or **Fixed**. **Auto** uses the GPS when it has a fix, and the fixed position at
other times. The radio keeps the fixed position when it is off. On a radio with GPS, **Save GPS position** copies the
GPS position into the fixed position.
<!-- spec: docs/spec/position.md -->

### Set the date and time
<!-- requires: CLOCK -->

1. Open **Settings > Location > Date & time**.
2. Select **UTC date** and push **OK**.
3. Type the year, the month and the day. Hold **OK** to save.
4. Select **UTC time** and push **OK**.
5. Type the hours, the minutes and the seconds in UTC. Hold **OK** to save.

Use UTC, not your local time. The **Source** row shows where the time came from and how old it is.

A radio with GPS sets its date and time from each GPS fix. A time that you type stays until the next fix. Thus a
radio with GPS does not have to do these steps after its first fix. A push from the Satellite TLE page also sets
the time.

**Warning: the radio can lose the date and time when it is off.** {{boards/dm32}} and {{boards/db25d}} have no clock
that keeps the time. Set the time again after each start. {{boards/dm1701}}, {{boards/md9600}} and
{{boards/mduv380}} keep the time in a clock through a restart. We do not know yet if this clock keeps the time when the
power is off. When the satellite list shows **No time: set it**, set the time again.
<!-- unsure: Clock across power-off (tbd, Dave's radio QA): does it keep time on {{boards/dm1701}}, {{boards/md9600}} and {{boards/mduv380}}? Is it lost on {{boards/dm32}} and {{boards/db25d}}, which have no RTC hook? -->
<!-- spec: docs/spec/clock.md -->

## Position screen
<!-- requires: GPS_SKY -->

**Tools > Position** has 4 pages: **Status**, **Sky**, **Signal** and **Grid**. Push **Up** or **Down**, or **1**
to **4**, to change the page.
