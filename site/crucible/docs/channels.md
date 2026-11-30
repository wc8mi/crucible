<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
<!-- Copyright (c) 2026 David Behnke -->
---
title: Channels, zones and contacts
group: Operate
order: 10
requires: CHANNEL_LIST
summary: Channels, zones, contacts and the VFO on the radio, and how to edit them on the Crucible site.
---
You can change channels, zones and contacts on the radio. For many changes, use the
[**Codeplug** page](../channels/index.html) of the Crucible site.

## The channel list

Push **OK**, then **5**. The list shows each channel by number and name. Each row shows the receive frequency and
the talk group or **FM**. Push letters to find a channel.

- Push **OK** on a channel to open its settings.
- Push **#** to go to the channel.
- **New from current** makes a new channel from the current channel or the VFO.

The radio has space for 1024 channels.

## The channel editor
<!-- requires: CHANNEL_EDIT -->

- Push **OK** on a row with two values to change it.
- On a row with more values, turn the knob or push **Up** or **Down**. Then push **OK**.
- Write a tone with the number keys. **8 8 5** is 88.5 Hz. A first **0** gives a DCS code.

Hold **OK**, or select **Save**, to save the channel. If you push **Back** before you save, the radio asks first.
The radio does not save a channel without a name or with a receive frequency outside its bands.

To write a name, push the number keys as on a telephone. Push **#** to change between ABC, 123 and abc. **Back**
deletes a character. A name has up to 16 characters.

## Zones
<!-- requires: ZONE_EDIT -->

Push **OK**, then **4**. The list shows the VFO first, then each zone. The last row is **Create New Zone**.

To change a zone, push **#** on it. The radio saves each change immediately.

- **Add channel** adds a channel to the zone.
- Push **#** on a channel to move it up or down, copy it, change it or remove it from the zone.
- **Zone options** renames, copies or deletes the zone.

## Contacts
<!-- requires: CONTACT_EDIT -->

You can make a contact in three ways:

- Open **Contacts** and select **New contact**.
- In **Find**, write a number and select **Create contact**.
- In the actions of a call, select **Save as contact**.

A contact has a name, an ID, a type and a timeslot. Hold **OK** to save. The radio has space for 1024 contacts. You
cannot change or delete a contact on the radio yet. When you write channels from a computer, the radio replaces the
contacts that you made on the radio.

## The VFO
<!-- requires: VFO VFO_FM VFO_DMR -->

The VFO lets you write a frequency. To go to the VFO, push **VFO/MR**, or push **OK**, **4** and select the VFO.

1. Write the frequency from the hundreds of MHz down. Below 100 MHz, start with **0**.
2. Push **OK**.

**Settings > Talk & listen > VFO step** sets the step. To copy a channel to the VFO, push **\***, then **4**. In the
VFO, **\*** and **4** change the mode. For a repeater offset, push **\*** and **5**.

## The **Codeplug** page
<!-- requires: CPS_FAST -->

The [**Codeplug** page](../channels/index.html) edits the channels of the radio in your browser. It sends nothing to a
server. Use Google Chrome, Microsoft Edge or Opera on a computer.

1. Connect the radio with the programming cable. Set the radio to USB serial mode, not network mode.
2. Click **Read from Radio** and select the port.
3. Change the channels, zones and contacts.
4. Click **Write to Radio**.

The page writes only the changed data and examines it after the write. The radio does not start again. Errors in
**Problems** stop the write. Warnings do not stop the write.

**Made for** examines each channel against each Crucible radio. Select one radio, or **All radios**. **Problems**
then shows the radios that cannot use a channel. **Mode** shows only the modes that one of the selected radios has.

### Find channels

Use the filters above the table to show only some rows:

| Filter | Shows |
|---|---|
| **Mode** (Channels only) | The channels of one mode. |
| **Zone** (Channels only) | The channels of one zone. **In no zone** shows the channels that are not in a zone. |
| Column list and text | The rows that contain the text. **All columns** looks in all of the columns. Select a column to look only in that column. |

The filters work together. When a filter is on, the page shows the number of rows, for example "124 of 860 shown".
Click **Clear filters** to show all rows again. The filters stay when you change tabs. They go away when the page
starts again.

The check boxes, **Bulk Edit**, **Delete** and the other buttons change only the rows that you can see. A filter
removes the check from the rows that it hides.

## CSV files

The **Codeplug** page opens and saves CSV files: one file for each table. For example, `channels.csv` and
`contacts.csv`. Records refer to each other by name.

An import deletes the rows that are not in the file. Columns that are not in the file keep their values. CSV files
do not contain systems or keys.

## CHIRP files

The **Codeplug** page opens a CHIRP CSV file with **Open File**. If the radio has channels, select one of two
methods:

| Method | Result |
|---|---|
| **Add to the codeplug** (default) | The channels, zones and contacts stay. The new channels go after the last channel, in a new zone with the name of the file. |
| **Replace channels and zones** | The page deletes the channels and zones. The new channels go in their place. The contacts stay. |

A CHIRP file contains only FM settings. The page uses only the FM and NFM rows. A list shows each row that the page
does not use, by row number. DMR, DN, P25 and NXDN rows are in that list: add them manually.

The radio holds 1024 channels and 68 zones. The list also shows the rows that do not fit. **Undo** removes all of the import.

To save the FM channels for CHIRP, click **Save** and then **CHIRP channel list (.csv)**. The file does not contain
DMR, P25, NXDN, YSF or M17 channels.

## qdmr
<!-- requires: CPS_OPENFW -->

qdmr can read and write the channels of a Crucible radio. After a write from qdmr, the radio starts again.

## DMR ID database
<!-- requires: IDDB_COMPACT -->

The DMR ID database gives names to the DMR IDs of callers. On the **Codeplug** page, open **DMR ID Database**.

1. Download `user.csv` from RadioID.
2. Open the file on the page.
3. Select the regions, the prefixes or an ID range.
4. Click **Write ID Database**.

The radio keeps the database in a compact format. Thus the same space holds about two times the names. If the
database is too large, the page shows **Cut to Fit**.
