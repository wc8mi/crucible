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

## Position screen
<!-- requires: GPS_SKY -->

**Tools > Position** has 4 pages: **Status**, **Sky**, **Signal** and **Grid**. Push **Up** or **Down**, or **1**
to **4**, to change the page.
