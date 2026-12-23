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

## Talkaround and repeater reverse
<!-- requires: REPEATER_OPERATION -->

Assign **Talkaround** or **Repeater reverse** in [Settings > Keys](settings.md#keys). Stop scan or dual watch
before you use either function.

On a saved FM or conventional DMR repeater channel, **Talkaround** transmits on the receive frequency. Nearby
stations can hear you directly. On a saved FM repeater channel, **Repeater reverse** swaps the receive and
transmit frequencies and tones.

Home shows **DIR** or **RVS** when there is room. Push the same key again, push **Back** on Home, or change
channels to return to the stored settings. A channel save keeps the stored frequencies and tones. **Copy to VFO**
and **New from current** use the frequencies and tones in use.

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
<!-- requires: VFO FM DMR -->

The VFO lets you write a frequency. To go to the VFO, push **VFO/MR**, or push **OK**, **4** and select the VFO.

1. Write the frequency from the hundreds of MHz down. Below 100 MHz, start with **0**. When **VFO keys** is **Shortcuts**, push **#** first to open the frequency field.
2. Push **OK** (or **#** when the field is open).

**Settings > Talk & listen > VFO step** sets the step. To copy a channel to the VFO, push **\***, then **4**. In the
VFO, **\*** and **4** change the mode. For a repeater offset, push **\*** and **5**.

## Identify a signal
<!-- requires: MODE_SEARCH -->

The radio can find the digital mode of a signal on the VFO frequency. The radio only receives during the search.

1. Go to the VFO. Stop the scan and dual watch.
2. Write the frequency of the signal.
3. Push **OK**, then select **Tools > Identify signal**.
4. Select **Start search** while a station transmits.
5. When the screen shows the mode, select **Use on VFO** to keep it.

The screen also shows the code of the signal, for example **P25 NAC 293**. For DMR, **Use on VFO** also sets the color
code and the timeslot. For the other modes, set the code.

The search stops after 30 seconds and shows **Not identified** if it finds no mode. **PTT** and **BACK** stop the
search. **PTT** does not transmit during the search.
<!-- spec: docs/spec/radio-features.md -->

## The **Codeplug** page
<!-- requires: CPS_FAST -->

The [**Codeplug** page](../channels/index.html) edits the channels of the radio in your browser. It sends nothing to a
server. Use Google Chrome, Microsoft Edge or Opera on a computer.

1. Connect the radio with the programming cable. Set the radio to USB serial mode, not network mode.
2. Click **Read from Radio** and select the port.
3. Change the channels, zones and contacts.
4. Click **Write to Radio**.
5. Select the data to write, then click **Write to Radio** again.

| Data | Contents |
|---|---|
| **Channels, zones, contacts and other data** | Also the group lists, DTMF contacts, APRS and systems |
| **Identity** | The name, DMR ID, start text and call signs |
| **Radio settings** | The hang times and tones |
| **Key mappings** | The functions of the keys |
| **DMR ID database** | The names for the DMR IDs |

The data that you do not select stays the same on the radio. The page selects the radio settings, the keys or the
database only if you changed them in the editor. A row that is the same on the radio is not available.

For **Identity**, select one of these options:

| Option | Result |
|---|---|
| **The radio's own** | The radio keeps its identity |
| **This codeplug's** | The radio gets the identity from the editor |
| **Someone else's, for this write only** | The radio gets the identity that you enter on this page |

The page selects **This codeplug's** if you changed the identity in the editor, or if the radio has no DMR ID.

Use the last option to program the radio of a different person. The data in the editor does not change. Some channels
can have a DMR ID of their own. The page shows a warning for these channels.

The page writes only the changed data and examines it after the write. The radio does not start again. Errors in
**Problems** stop the write. Warnings do not stop the write.

**Duplicate** copies the selected rows. Each copy goes directly after its original. The rows after it go one place
down the list, with a number one higher. The copy gets the name of the original with the next free number:
`Repeater` gives `Repeater 2`, then `Repeater 3`. If the name is too long, the page shortens it to 16 characters and
keeps the number.

A copy of a channel goes into each zone of the original, directly after the original. A zone with 80 channels is
full: the page does not put the copy in it and shows the names of these zones. After **Duplicate**, the copies are
selected. **Undo** removes all the copies.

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
removes the check from the rows that it hides. **Move Up** and **Move Down** do not
work while a filter is on.

### The zones of a channel

Open a channel. **Zones** shows a box for each zone, with the number of channels in the zone.

- Select a box to add the channel to the end of that zone.
- Clear a box to remove the channel from that zone.
- The page changes the zones when you click **Save**. One **Undo** removes all of the change.

A zone holds 80 channels. If a zone is full, the page does not add the channel and shows the name of the zone. On the
**Zones** tab, **Add** does not add more channels than the zone holds. The page shows how many channels it did not
add. These channels stay in **Available**.

If there are zones, **Problems** shows a warning for each channel that is in no zone.

### Change the order of rows

You can move rows in each table of the **Codeplug** page, and the channels of a zone or the contacts of an RX list.

| To do this | Do this |
|---|---|
| Move one row | Drag the row by its handle (the six dots at its left side). A line shows where the row goes. |
| Move many rows | Select the rows, then drag one of them by its handle. The rows move together and keep their order. |
| Move with the keyboard | Select the rows. Push Alt+Up or Alt+Down. **Move Up** and **Move Down** do the same. |
| Move to a number | Select the rows and click **Move To**. Type the number of the first row. |
| Stop a drag | Push Esc before you release the row. |

On a touch screen, put your finger on the handle and move it. Touch the row in a different area to scroll.

The rows keep the numbers of the table. Zones, RX lists and channels that refer to a moved row keep the same row.
Click **Undo** once to put the rows back.

You cannot drag rows when a sort or a filter is on: the rows do not show in their true order. Click **Clear
sort and filter** to drag again.

## Change many rows

1. Select the rows. Click the box at the start of a row. To select a range, click the first row, then hold
   **Shift** and click the last row. To add or remove one row, hold **Ctrl** (**Cmd** on a Mac) and click it. The box
   at the top selects all of the rows that the filter shows.
2. Click **Bulk Edit**.
3. Select the box of each field that you want to change, and set its value. A field without a selected box does not
   change.
4. Click **Apply**.

From the keyboard, hold **Shift** and push the up arrow or the down arrow to select rows.

For channels, **Bulk Edit** shows all of the fields of the channel form. Some fields apply only to one mode, or only
to channels that transmit. Below each selected field, the dialog shows how many channels the field skips. If you also
change **Mode**, the dialog uses the new mode.

If the selected rows have different values in a field, the field shows **Mixed**. The fields that apply to none of the
selected rows are in a closed list. Click the list to open it.

**Add to zone** and **Remove from zone** put the selected channels in a zone or remove them from a zone. A zone holds
80 channels. When a zone is full, the dialog shows how many channels the page does not add.

**Undo** removes all of the change. **Problems** examines the channels again.

## Calibrate the transmit power
<!-- requires: PA_TUNE PA_LEVEL_GUIDE PA_LEVEL_MENU -->

The editor does not set the transmit power. The radio calibrates its power itself, from its own menu. The editor can
save the calibration to a file, and put the calibration back from the file. Use the file to keep a copy before an
update, or to move a calibration to another radio of the same model. The radios with the menu are in the features
table. On a radio without the menu, the levels from an earlier calibration stay in use.

### Calibrate on the radio

**CAUTION:** Too much power can damage the radio. Connect a dummy load, and calibrate only where you can transmit.

The radio keeps up to four calibrations (slots). A slot sets the power of all channels in its 10 MHz block. Each
block has one slot. The user never types a power number.

1. Disconnect the programming cable. On some radios, the cable can operate PTT. Connect the wattmeter to the radio.
   Connect the dummy load to the wattmeter.
2. On the radio, open **Settings > Advanced > Power calibration**. Push **OK**.
3. Select a slot. For an empty slot, type the frequency. Push **OK**.
4. Select a power level.
5. Hold **PTT** and read the wattmeter. Push **Up** or **Down** to change the power.
6. When **Busy Channel Lockout** is on, the radio does not transmit on a busy channel, and the test stops. Release
   **PTT**. When the channel is clear, push **Up** or **Down** to start the test again. To test the same value, push
   **Back** and select the level again. Then hold **PTT** again.
7. Release **PTT**. The radio also stops after 30 seconds or at the transmit time limit.
8. Push **OK** to keep the value. Set the other levels in the same way.
9. Select **Save slot**. Read the list and the 10 MHz block. Push **OK**.

The screen shows the change and the stored value. For example, **+3 (68)** is three steps above the radio's own
value, and the radio stores 68. The radio tells you when a level reaches its limit. On most radios, a level cannot
pass the level above it or below it.

At a limit, the arrow to the limit does not change the value, and it does not start a stopped test again. To test
the value at the limit, push **Back** and select the level again. You can also push the other arrow one time, then
push the arrow to the limit.

On some radios, you set the range. A level can have a value from 1 to 255, and the other levels do not limit it. The
screen shows **Above factory High** when the value is more than the factory **High** value.

**CAUTION:** Nobody has measured a value above the factory **High** value. It can damage the radio.

A saved slot applies to all channels in its 10 MHz block. For example, a slot at 446.00000 MHz applies from 440.00000
to 449.99999 MHz. The save page and the clear page show the block. Outside the blocks of the slots, the radio uses its
own levels.

A calibration from an older version can have two slots in one block. Then each of these slots applies only on its own
frequency. When you clear one of them, the other slot applies to all of the block. The clear page shows this before
you confirm.

**Undo last save** puts a slot back as it was before the last change. **Clear slot** returns the block to the radio's
own levels, or to the other slot in the block. After a restore from a file, **Undo last save** in a restored slot
puts back all the slots that the restore changed.

After you clear one slot of a pair, **Undo last save** puts that slot back, and the pair applies again. The radio does
not do the Undo while a different slot is in the block. That is the other slot of the pair after a change, or a slot
that you saved in the block after the clear. Then the radio shows the slot that stops the Undo. If you clear the two
slots of the pair, **Undo last save** puts back only the slot that you select. That slot then applies to all of the
block.

A factory reset keeps your calibration. An update from Crucible `v0.15.10` keeps the slots and **Undo last save**.

A level can show **Not used**. Its stored value is outside the limits of the radio, so the radio does not use it. The
next save removes it.

Crucible does not support a calibration from a test build that Crucible did not release. When the radio cannot
read such a calibration, the radio uses its own levels, and the **Power calibration** page shows a message. Calibrate
the levels again. After an update from such a build, measure each level with a wattmeter before you use the radio on
the air.

### Save and restore the calibration

The radio must have the calibration menu and Crucible `v0.15.10` or a later version. The editor tells you when the radio
cannot save or load a calibration file.

Only one program at a time can use the port of the radio. Close all other programs that use the radio before you
start, for example the manufacturer's CPS or a debug tool.

1. Click **Read from Radio**.
2. Open the **Radio** tab. Below **Connected Radio**, click **Calibration backup…**.
3. To save, click **Save calibration to file**. The editor saves a `crucible-calibration` file.
4. To put the slots back, click **Load calibration from file** and select the file.
5. To empty one slot, click **Clear slot** for the slot, then confirm.

Before the editor writes a slot, the radio VFO moves to each frequency of the file for a short time. The radio does
not transmit. The editor examines each slot of the file at its frequency. Then the editor writes the slots and reads
them back. The radio shows a list of the slots.

After the load, the editor puts back the frequencies, the transmit offset, the mode and the tones of the VFO. If the
editor cannot put back a setting, the editor tells you which setting. Then examine the VFO before you transmit.

When the radio uses a temporary channel, the editor stops before the editor changes the radio.

The result of a load is different for each firmware version on the radio:

| Firmware on the radio | Before the first write | If a load stops before the end | **Undo last save** after a load | Two slots in one block |
|---|---|---|---|---|
| This release | The radio examines each slot, also each slot that the load clears. | The radio keeps no slot of the load. Load the file again. | Puts back all the slots of the load. | The load puts back the two slots. |
| A test build that examines the slots, but keeps each write immediately | The radio examines each slot, also each slot that the load clears. | The editor tells you the number of writes and the slots that it wrote. Load the file again. | Puts back all the slots of the load, or one slot on a `v0.15` test build. | The editor does not load the file. |
| Crucible `v0.15.10` | The editor examines each slot with the rules of that version. | The editor tells you the number of writes and the slots that it wrote. Load the file again. | Puts back one slot. | The editor does not load the file. |
| A different version | The editor does not load the file. | The editor writes nothing. | No change. | The editor does not load the file. |

The radio can stop the answers at the last write of a load. Then the editor reads the slots again to find the
result. If the editor cannot read the slots, the editor tells you that the result is unknown. Then examine the
slots before you transmit.

When the VFO has a split, Crucible `v0.15.10` cannot put the split back. Then the editor stops before the editor changes
the radio. Set the VFO to simplex, or update the radio, and try again.

A radio keeps three slots, or four slots with the calibration menu. A file with three slots loads on a radio with four
slots, and the fourth slot stays empty.

A file can hold two slots in one block, from a radio with a calibration from an older version. The editor marks these
slots in the file, and a load puts back the same two slots. A file with three slots can hold two such slots without
the mark, because those versions kept each slot on its own frequency. A file with four slots from Crucible `v0.15.10`
also has no mark. That version used the first slot of a block on all frequencies of the block. After a load, each of
the two slots applies only on its own frequency again.

Before the editor clears a slot, the editor tells you what then applies in the block. The radio refuses the clear if a
slot in the block changes after you confirm. Then the editor writes nothing and asks you again. Only this release can
examine the block. On an older version, the editor does not clear slots. To clear a slot with the editor, update the
radio.

Only this release can put back two slots in one block. On a different version, the editor also does not load some
files for a radio with two slots in one block. A stop between two writes can leave one of the two slots alone, and that
slot then sets the power for all of the block.

For example, the editor does not load a file that clears the two slots. The editor loads a file that changes one of the
slots and then clears the other slot. A stop between these two writes keeps the two slots in the block.

After a load, a slot alone in its block sets the power for all of the block. The editor tells you each slot that had
only its own frequency before.

| The file | Result |
|---|---|
| Is for a different model of radio | The editor does not load the file. |
| Has four slots, and the fourth is in use, and the radio keeps three | The editor does not load the file. |
| Has two slots in one 10 MHz block, and the radio does not have this release | The editor does not load the file. |
| Can leave one of two slots on the radio alone in a block if the load stops, and the radio does not have this release | The editor does not load the file. |
| Has two slots on one frequency | The editor does not load the file. |
| Has a drive that the radio does not allow | The editor does not write a slot. |
| Has levels that the radio does not accept together | The editor does not write a slot. |
| Came from another radio of the same model | The editor asks first. The power can be different. Measure each level after you load the file. |

**CAUTION:** Each radio has its own factory values. A calibration from another radio can give too much power. Measure
each level with a wattmeter and a dummy load before you use the radio on the air.

A firmware without the calibration menu keeps three slots, and removes the four slots of the menu. Save the
calibration to a file before you install such a firmware.

## Set the keys
<!-- requires: KEY_ASSIGN -->
<!-- spec: docs/spec/ui.md#31-key-assignment -->

The **Keys** section of the **Radio** tab is the same as Settings > Keys on the radio. It shows the function of each
key for a short push and for a long push. **Default** keeps the usual function of the key.

1. Click **Read from Radio**.
2. Open the **Radio** tab and go to **Keys**.
3. For each key to change, select a function for a short push or a long push.
4. Click **Write to Radio**. Make sure that **Key mappings** is selected. The page shows each key that the write
   changes, with its old and new function.
5. Make sure that the list is correct, then click **Write to Radio** again.

Each radio has its own keys. The table shows the keys of the radio that you connected. With no radio connected, it
shows the keys of the radio in **Made for**, or of the radio that you select above the table.

A list shows only the functions that the firmware of that radio has. An older firmware has fewer functions.

| You see | What it tells you |
|---|---|
| **(on Home)** after a key | The key does the function on the Home screen only. On other screens, it does its usual function. |
| "(not on this radio)" | The channel file has a function that this radio does not have. The radio uses **Default** for that key. Select a different function to remove the message. |

To set all keys back to **Default**, click **All keys to Default**. A change that you make on the radio in Settings >
Keys is in the channel file too. The next read shows it.

## CSV files

The **Codeplug** page opens and saves CSV files: one file for each table. For example, `channels.csv` and
`contacts.csv`. Records refer to each other by name.

An import deletes rows absent from the file. Rows the file names keep any values from columns it omits.
The editor sets a new channel to receive-only if its TX frequency is absent, blank, or invalid. The import report
lists each affected row. For a new simplex channel that should transmit, enter its RX frequency in **TX Frequency (MHz)** as well.
CSV files do not contain systems or keys.

For conventional P25, **RX NAC** and **TX NAC** hold the receive and transmit codes. Use hexadecimal digits.
If **TX NAC** is blank, the editor keeps a separate TX code. A TX code that uses the default follows the RX code.
To transmit on a receive-only P25 channel, set **RX Only** to **No** and supply a valid **TX Frequency (MHz)**.

If P25 encryption is necessary on a channel, the editor exports its CSV row as receive-only.
Save a **codeplug file** to keep the encryption requirement.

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

## qdmr YAML files
<!-- spec: docs/spec/qdmr-yaml.md -->

The **Codeplug** page opens and saves the YAML files of qdmr.

An import replaces all of the channels, zones, contacts, RX group lists and APRS configurations on the page. To keep
a copy, save a file before you open the qdmr file. **Undo** removes all of the import.

- To open a file, click **Open File** and select a `.yaml` or `.yml` file.
- To save a file, click **Save** and then **qdmr YAML (.yaml)**.

The page writes the file in the format of qdmr 0.15.1. The page also opens files of other qdmr versions. If the
file is not a qdmr file, the page shows an error and does not change the data.

The import also sets the DMR ID, the radio name, the boot text and the DMR hang times from the file. The VFOs keep
their frequencies, but lose their contacts, RX group lists and APRS configurations.

The page saves P25, NXDN, YSF and M17 channels as FM channels. Their mode and their systems go in a
`radioFoundry` block. Open the file on the page again, and these channels return. If you save the file in qdmr,
these channels become FM channels, because qdmr does not keep the block.

If the page changes a part of the file or does not use it, a list shows it.

### Open a file

The radio holds 1024 channels, 1024 contacts, 76 RX group lists, 63 DTMF contacts, 68 zones and 8 APRS
configurations.

| In the file | Result |
|---|---|
| A channel that is not FM or DMR, or has no valid frequency | The page does not use the channel. |
| A sub-tone that is not CTCSS or DCS | The page uses the channel without the tone. |
| A channel with the TX timeout off | The channel uses the TX timeout of the radio. Set it in **Settings > Talk & listen > TX timeout**. |
| A name that is too long | The page shortens the name. A channel, zone or contact name has up to 16 characters. The radio name and an APRS name have up to 8 characters. An APRS comment has up to 23 characters. |
| A radio ID that is not a DMR ID | The page does not use the ID. |
| A contact that is not a DMR or DTMF contact | The page does not use the contact. |
| A zone with channels in list A and list B | The page makes two zones: "*name* A" and "*name* B". |
| A zone with more than 80 channels | The page keeps the first 80 channels. |
| An RX group list with more than 32 contacts | The page keeps the first 32 contacts. |
| More rows than the radio holds | The list shows the number of rows that do not fit. |
| An APRS path with more than two entries | The page keeps the first two entries. |
| A qdmr APRS icon that the radio does not have | The page uses the car symbol. |
| APRS beacon periods | The page does not use them. Set the period on the radio. |
| DMR position reports, scan lists, roaming channels and zones, encryption keys | The page does not use them. The radio scans zones. |

### Save a file

| On the page | Result in the file |
|---|---|
| A channel location | A 6-character grid locator. The accuracy is about 5 km. |
| The 1750 Hz tone burst | The file does not contain it. |
| A power level that qdmr does not name | The default power of the radio. |
| The keys of a system | The file does not contain keys. If you open the file on a page that has the same system, the system keeps its keys. If not, add the keys again. |
| The fixed positions of APRS configurations | Only the first fixed position. When you open the file, all of the APRS configurations use that position. |
| The APRS call sign | The first 6 letters and digits of the radio name. If the radio name has no letters or digits, the file uses N0CALL. |
| An APRS frequency with no FM channel on that frequency | No APRS channel for that configuration. |
| An APRS symbol with no qdmr icon | No icon for that configuration. |
| The silent beacon and position ambiguity of APRS | The file does not contain them. |

## Write the radio with qdmr
<!-- requires: CPS_OPENFW -->

qdmr can read and write the channels of a Crucible radio. After a write from qdmr, the radio starts again.

## DMR ID database
<!-- requires: IDDB_COMPACT -->

The DMR ID database gives names to the DMR IDs of callers. On the **Codeplug** page, open **Caller ID**.

1. Download `user.csv` from RadioID.
2. Open the file on the page.
3. Select the regions, the prefixes or an ID range.
4. Click **Write ID Database**.

The radio keeps the database in a compact format. Thus the same space holds about two times the names. If the
database is too large, the page shows **Cut to Fit**.

The DMR ID database has priority over the NXDN callsigns, which use the same area. If a larger DMR ID database leaves
less space for them, the page asks you first ([NXDN](nxdn.md)).
