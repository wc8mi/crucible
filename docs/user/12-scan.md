<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 David Behnke -->

# Scan and Dual Watch

Which radios have scan and dual watch verified is in the [Radio reference](23-radios.md).

## Starting and stopping

| Start | Stop |
|---|---|
| **OK**, **6** (Tools), **1** (Scan) | **Back** on Home |
| A side key set to **Scan** (Settings > Keys) | The same key again |
| Hold **Up** or **Down** on Home (**Settings > Keys > Hold Up/Down** is **Scan**, the default) | Hold **Up** or **Down** again. With the **Last caller** scan display, press **Back** instead ([While scanning](#while-scanning)) |
| **View > Quick Watch**, or a side key set to **Quick Watch** (Settings > Keys; no default) | The **Quick Watch** key again (returns to Channel view) |
| **Hold Up/Down** set to **Quick Watch** | Hold **Up** or **Down** again |

**Quick Watch** is a resting view with five fixed favorite slots. Open **View** from the main menu or the **View**
key to pick **Channel**, **Quick Watch** or **Satellite**. The **Quick Watch** key toggles between Channel and Quick
Watch. Assign **Pin to Quick Watch** to pin the channel you are on. If the channel is already in a slot, the radio
shows **Already in slot N**. Unpin from the slot menu (**Clear slot**). In a zone's channel actions, **Pin this
channel** / **Unpin this channel** still toggles the pin. Empty slots are not drawn. **OK** on a slot opens its menu
(**Hold here**, **Set channel...**, **Add channel...**, **Move up**, **Move down**, **Clear slot**). **Back** in the
slot list does nothing. Signal bars use style A with fading history; only a real call (digital decode, FM with a
matching tone, or FM with no tone open for one second) raises history and Last heard, including a decoded call the
radio does not play. Noise on FM still opens the speaker and can hold the scan. On a tall display, **Down** past the
last slot (or **Add channel...**) opens the **Last heard** list under the slots. On a 128×64 display, **Down** past
the last slot (or **Add channel...**) opens **Last heard** as a second page. **Back** returns to the
slots. **OK** on a slot still opens its menu. **OK** on a call offers **Pin to slot** when a slot is free. On a radio with the radio-wide [Last heard](#last-heard) list, **Down** past
the last slot opens that list on every display size. **OK** on a highlighted call then leaves Quick Watch and goes to the call's channel. Press **#** for the
menu with **Pin to slot**, or hold **OK** on a radio without **#**. On 160×128 the view shows one
**Heard** line. On 160×120 the view keeps the bars and the PTT line and leaves the Heard line out. PTT does not
transmit when no slot is filled or while you pick a channel. With a Last heard call highlighted, PTT answers a call
heard on the marked slot's channel. While you hold **PTT** or the radio is transmitting, the marked slot cannot be
changed.
When a slot holds a call, a colour screen shows the caller large, with one detail line that changes about every
two seconds. The line shows the fields that call provides and skips empty ones. If only one field is left, that
field stays. A new call starts that line at the first field again. When the call has no callsign, the large text is
the name or the ID. Digital calls show the receive AGC pair when the radio has both readings, even if
**Settings** receive audio levels is off. An FM call shows the channel's stored CTCSS or DCS. A 128×64 screen
keeps the usual one-line receive text. The five-position strip underlines the slot PTT will use when that slot
is not the one being heard. After you transmit, the radio checks that slot for a reply first, then may pass the
others once and hold the reply slot up to five seconds after it goes idle.

On a channel the radio scans the current zone ("Scanning this zone"). In the VFO it sweeps the band the VFO frequency
is in ("Scanning the band"). The status line shows SCAN, and the channel name changes as the scan moves.

A scan needs at least one other channel to go to. The radio doesn't scan in All channels
([All channels](07-channels-zones-vfo.md#all-channels)): it shows "No scan in All channels". It doesn't run in hotspot mode or while you transmit.

If dual watch is running, starting a scan stops it. The radio stays on the selected channel and scans from there.

## How the scan moves

- The scan visits the zone's channels in order, from the one it started on. It skips empty positions and channels
  the codeplug marks to skip. FM, DMR, P25 and NXDN channels can be mixed. P25 trunked channels are skipped.
- On each channel it listens for up to 150 ms. It leaves a clearly empty channel sooner: an FM, P25, NXDN, YSF or
  M17 channel after 25 ms, and a DMR channel after 50 ms (75 ms when a reading is unclear). Digital channels leave
  early only once the scan has stopped on 4 digital channels. A VFO scan leaves an empty FM frequency after 75 ms
  and a digital one after 100 ms. An FM channel stops the scan when the squelch opens (with the channel's tone,
  if it needs one). While an FM carrier is present, scan waits up to 700 ms from tuning the channel for a matching CTCSS tone.
  If the carrier drops before the tone matches, the scan moves on. A DMR, P25 or NXDN channel stops the scan when
  the radio plays a call. On a signal it listens up to 1.5 s for a call it would play.
- Turn on [digital monitor](09-dmr.md) before you start the scan to stop on a call to any talkgroup, not only
  the channel's talkgroup and RX group list. It stays on at every channel and on the one the scan ends on. Pressing
  **Monitor** on a DMR channel during the scan turns it off or on for the rest of the scan.
- On a signal the scan holds. By default it moves on 5 s after the signal ends, and stays if the signal comes back. Change the
  wait with **Settings > Talk & listen > Scan delay** (1 to 15 s; [Settings](17-settings.md)). A radio updated from
  older firmware keeps its old 2 s if a setting such as Key tones, TX timeout or Backlight was changed since its last
  factory reset: set it there.
- **Settings > Talk & listen > Scan resume** chooses when the scan leaves a signal:

  | Scan resume | The scan moves on |
  |---|---|
  | Carrier (default) | Scan delay after the signal ends. It stays as long as the signal lasts |
  | Time | After **Scan hold** (3 to 30 s, default 5 s) of continuous signal, even if it goes on (the count restarts with each over), or Scan delay after the signal ends |
  | Stop | Never: the scan ends on the first signal and the radio stays on that channel. Scan delay isn't used |

  A change takes effect at once, in a scan already running too. Dual watch always waits for the signal to end.
- **Settings > Display > Scan LED** (Off by default; shown on radios with a controllable green LED): when On,
  pulses the green LED briefly (150 ms on, 1.85 s off) every 2 s while a zone or VFO scan is actively searching,
  including while the screen is asleep. It does not pulse during reception, transmit, scan hold, resume wait, pause, or
  dual watch, and never wakes the screen or keypad. Every other LED signal takes priority, and stopping the scan or
  turning Scan LED off restores ordinary LED indications immediately.
- Holding **Monitor** pauses the scan.
- A zone can have a **priority channel** (**Set as priority** in the channel's actions, [Editing a
  zone](07-channels-zones-vfo.md#editing-a-zone), or the Codeplug Editor's Zones view). A scan of that zone starts
  on it and checks it after every 2 other channels. While the scan holds on another channel, it checks the priority
  channel every 2 s. Each check takes the held channel off for less than 0.1 s; on a DMR call you lose about 0.4 s,
  because the radio must join the call again. A call on the priority channel moves the scan there. Scan resume
  stays as you set it. A build without zone priority treats every channel the same. The codeplug's priority keys
  stay and are not read. Scan itself stays.

## While scanning

**Settings > Display > Scan display** chooses what Home shows as a zone scan searches. **Traditional**, the default,
shows the channel the receiver is checking. **Last caller** shows **Scanning** and a **Last heard** list of up to
five channels the scan stopped on, the newest first. Each channel appears once, with its latest caller and talkgroup
when the radio knows them. FM shows only the channel name. A sixth channel replaces the oldest. Home shows the usual
receive screen while a call plays. Starting a new zone scan clears the list.

| Key | Does, while a zone scan runs with **Last caller** |
|---|---|
| **Up**, **Down** | Select an entry. The scan keeps running, and holding the key does not stop the scan |
| **OK**, an entry selected | While the list is on the screen, stops the scan and goes to the selected channel. On DMR, the talk target is also the talkgroup heard there, until you change the channel or press **Back**. Nothing is transmitted |
| **Back** | Stops the scan |

On a radio with the radio-wide [Last heard](#last-heard) list, the scan shows the newest calls of that list instead. The
list also has calls from other channels and zones, and a new scan does not clear it. The keys then do this:

| Key | Does, on a radio with the radio-wide list |
|---|---|
| **Up**, **Down** | Highlight a call. The scan keeps running, and the bottom line shows whom **PTT** calls |
| **OK**, a call highlighted | Stops the scan and goes to the channel of the call, in any zone. If that channel was changed or deleted since the call, or the radio is busy, the radio shows a message and the scan goes on |
| **OK**, nothing highlighted | Opens the full list |
| **PTT**, a call highlighted | Works as in [Last heard](#last-heard) |
| **Back** | Stops the scan |

A new call does not move your selection to a different entry. To stop on the newest channel without its talkgroup,
open the scan actions and select **Go to last heard channel**.

<img src="../ux/screens/160x120i5/scan_last_caller.png" width="200" alt="Last caller display after a DMR call">

| Key | Does |
|---|---|
| **PTT** | While the scan holds on a signal or waits to resume, talks on that channel. During search, returns to the starting channel or restores both starting VFO frequencies before it transmits. If the scan has held on another channel since it started, the first press only returns to the start, and the next press transmits. If the starting channel is no longer in the codeplug, the radio beeps and does not transmit |
| **#** or **P2** (as shown) | Opens the scan actions |
| **Back** | Stops the scan |
| Changing channel, zone or VFO yourself | Ends the scan where you put it |

<img src="../ux/screens/160x120i5/scan_actions.png" width="200" alt="Scan actions">

The scan actions:

| # | Action | Does |
|---|---|---|
| 1 | Skip channel for now | Skips the channel until the scan stops ("Skipped until the scan stops") |
| 2 | Stay here | Stops the scan on this channel |
| 3 | Always skip | Not built yet. Edit scan lists in qdmr |
| 4 | Go to last heard channel | In either zone scan display, stops the scan and selects the last channel heard, even after the receiver has moved on. Available after the scan hears its first signal |

A noisy channel takes two presses this way (**#**, then **1**). Set a side key to **Scan skip** in
[Settings > Keys](17-settings.md), on its press or its long press, and one press does what action 1 does.
With no scan running the key only says "Not scanning".

## Last heard

**Last heard** lists the last 20 calls the radio decoded, the newest first, whatever channel, zone or mode they came on.
Which radios have the list is in the [feature matrix](../feature-matrix.md). To open the list, use any of these:

- **Last heard** at the end of the main menu
- a key set to **Last heard** in [Settings > Keys](17-settings.md)
- holding **Up** or **Down**, with **Settings > Keys > Hold Up/Down** set to **Last heard**

<img src="../ux/screens/160x120i5/last_heard.png" width="200" alt="The Last heard list">

Each call shows the channel's number in its zone, the caller and how long ago. The second line shows the mode, the talkgroup
and the channel's codes. **ENC** marks an encrypted call. A caller has one entry for each talkgroup, and a new call moves the
entry to the top. An FM channel has one entry with the channel's name. The list also has calls that the radio did not
play. The list is empty after the radio is turned off.

| Key | Does |
|---|---|
| **Up**, **Down**, the knob | The first press highlights the newest call, then the highlight moves. The title shows the zone of the highlighted call |
| **PTT**, nothing highlighted | Talks as usual. Opening the list changes nothing |
| **PTT**, a call highlighted | Answers the call if it came on the channel you are on. The bottom line shows whom **PTT** calls and with which timeslot and code, for example **PTT: TG 3100 TS2 CC1**, or why the radio does not transmit |
| **OK**, a call highlighted | Goes to the channel of the call. The radio does not transmit until you press **PTT** |
| **#** (hold **OK** on a radio without **#**) | Opens the actions for the highlighted call: **Reply privately** and, in Quick Watch, **Pin to slot** while a slot is free |
| **Back** | Closes the list and ends the highlight |

To answer a call from another channel, highlight the call, press **OK**, then press **PTT**. The channel comes up with the
talkgroup and the codes that were heard. They are temporary: Home marks the channel as changed, and your settings return when you
press **Back** on Home, change the channel or pick another talk target. A talkgroup you dialed on that channel before is
cleared. If the call has nothing to answer, **OK** goes to
the channel with its own settings.

To call one caller, open the actions with **#** and select **Reply privately**, then press **PTT**. DMR, P25, NXDN and M17
have private calls. **PTT** does not transmit while the actions are open: press **Back** first.

When **PTT** does not transmit, the bottom line says why:

| Text | Meaning |
|---|---|
| Press OK to tune | The call came on another channel |
| Use Reply privately | The call was to one radio, not to a group |
| All call: no reply | The call was to every radio |
| No target to reply to | The call did not give a talkgroup, or the channel is trunked |
| Code differs | The call came with another code than the channel's, and the radio does not know which code to send |
| Code not heard | The radio did not receive the color code or the timeslot of the call. Wait for the next call |
| Channel changed | The channel was edited or deleted, or the VFO is on another frequency |

While you transmit, you can open **Contacts** or another list of talk targets. The call stays highlighted, and **Back** returns to it.
If you press **PTT** on a contact or talkgroup in that list, the radio calls that contact or talkgroup instead.

The highlight stays on its call when new calls arrive. If the same caller calls again, **PTT** still answers the call you
highlighted. The highlight ends after 30 seconds without a key press or a call from that
caller or talkgroup. **PTT** then uses the channel's own talkgroup again. If you press **PTT** in the second after the end, the radio shows **Row timed out** and does not
transmit.

If you press **PTT** right after another key, the radio finishes that key's action first. If that takes longer than half a second,
the radio shows **Press PTT again**. The same message appears when the screen is off with a call highlighted: the first
press of **PTT** turns the screen on, and the second press answers the call.

## Dual watch

Dual watch listens on two channels, A and B, and you talk on one of them. Each can be any channel of any zone, or the
VFO. It is two frequencies, not the two timeslots of one DMR frequency.

- **A** is the channel you are on when you start. **B** is the one you add. The first time, B is the next channel of
  the zone.
- One of them is **selected**. **PTT** talks on it. Up, Down, the knob, the quick settings, the talk target and the
  menus act on it, as they do on the normal Home, even while the radio is listening to the other channel. Dual watch
  goes on after you transmit.
- During a call, the channel heard takes most of the screen, its name row turns green and a green outline goes around
  it. While you transmit, the selected channel's name row and outline turn red; the radio stays on the dual watch
  Home. On a display without color the row
  is inverse, and its pill (**RX**, **TX** or **PTT**) and the status strip say which.
- Each channel keeps its changes for now (power, squelch, tones, talk target and the like) while the radio goes back
  and forth between them.
- The radio has one receiver, so it alternates between A and B. A call on one can be missed while the radio is on the
  other. A radio with two receivers would hear both and show a call on each channel at once. No radio has that yet
  ([Radio reference](23-radios.md#dual-watch-on-each-radio)).
- A or B can be a P25 or NXDN channel, but not a trunked P25 channel. On a radio with two receivers, the second one
  doesn't take P25 or NXDN: the radio alternates when the channel not selected is one.

### Start it

1. Go to the channel you want as A.
2. Press **\***, then **7** (the **Dual watch** quick tile). The first time, B is the next channel in A's zone
   (in a zone of one channel: the first channel of the next zone, or the VFO). Later it starts with the last B. Two
   presses are all it takes. Holding the **A/B** key does the same.

Home shows both channels, A over B, and "DUAL" in the status strip.

If dual watch is on when you switch the radio off, it starts again when you switch it on. The radio also keeps the
last B when you switch it off. It is found again by its channel number: in A's zone first, then in
the first zone that holds it. If the channel is gone from the codeplug, B is the next channel again.

If you stop dual watch with B selected, the radio stays on B. The next start watches the same two channels.

### Change B

Select B (**A/B** key, or **#**, **1**; press **#**, **#**, **1** when the selected channel is a VFO and **VFO keys** is **Shortcuts**) and change its channel the way you do on Home: **Up**, **Down**, the
knob, digits, Find, Zones, or the **VFO** key. The same goes for A.

Or press **#**, **3** (or **#**, **#**, **3** on a VFO pane with **VFO keys** on **Shortcuts**) for Change B. The list shows the channels of the zone you are in, with their frequency and mode. Press a channel's number, type part
of its name, or move to it and press **OK**. The channel you are on is dimmed with "A": it can't be B.

<img src="../ux/screens/160x120i5/dual_pick.png" width="200" alt="Pick B: the channels of a zone">

For a channel of another zone, or the VFO, go up to the **Zone** row and press **OK**. The list shows **VFO** first,
then the zones. Pick a zone to see its channels, or **VFO** to watch a VFO frequency.

<img src="../ux/screens/160x120i5/dual_zones.png" width="200" alt="Zone for B: the VFO or a zone">

### Read Home

<img src="../ux/screens/240x320/home_dual_rx_b.png" width="200" alt="Dual watch Home, a call coming in on B">

Each channel has a letter, its name, what **PTT** talks to (the talkgroup, or the frequency on FM), its frequency and
its zone. The selected channel has an arrow under its letter.

While a call comes in or you transmit, that channel takes most of the screen. It shows the caller large (a name and
location from the ID database, an ID, or a callsign), then the talkgroup, DG-ID or CAN, or why the call isn't played.
When you transmit, it shows TALKING and the time. The other channel shrinks to its name and one line. When the call
ends, both channels are the same size again.

<img src="../ux/screens/240x320/home_dual_rx_nxdn.png" width="200" alt="Dual watch Home, an NXDN call on A">
<img src="../ux/screens/240x320/home_dual_not_played.png" width="200" alt="Dual watch Home, a call that is not played">
DMR AES-256 channels show **DMR**, with their timeslot and color code. When caller details are not available, an
incoming call says **DMR call**. For AES reception, the radio must hear the opening privacy header; alternating
between channels can miss the header. If AES calls remain silent, stop dual watch and stay on the AES channel before
the next call ([DMR privacy](09-dmr.md#privacy)).

| You see | It means |
|---|---|
| **PTT**, a filled letter and an arrow | This is the selected channel: **PTT** talks here |
| **TX** (red) and TALKING | You are transmitting on this channel |
| **RX** (green) | A call is coming in on this channel. The channel shows who is calling |
| "B Joe Smith TG 91 10s ago" | The last calls, newest first, with their channel |
| "Heard 7s ago" (on the channel) | When the last call on this channel ended, where it fits: amber for the newest call, dim for the other channel |
| **Busy** (green, on the channel) | The radio is waiting for a reply on the other channel and found a signal here. It is not played yet: the radio goes to it when the wait ends |
| "# 1 talk on B" | A call came in on B in the last 10 s. **#**, **1** talks back there ("# # 1 talk on B" when a VFO pane is selected with **VFO keys** on **Shortcuts**) |
| "# 1 back to A" | Talk back is on and **PTT** is on B (see below; "# # 1 back to A" on a VFO pane with **VFO keys** on **Shortcuts**) |

By default a call on the other channel never moves **PTT**. You choose.

### The wait after a call

The radio has one receiver, so it switches between A and B. When a call ends, it stays on that channel for 1 s so it
hears the reply. While it waits, it takes short looks at the other channel. A call there shows **Busy** but doesn't
interrupt: when the wait ends, the radio goes to it. Change the wait with **Settings > Talk > Dual watch delay**
(0.5 s to 5 s). Shorter finds the other channel sooner; longer keeps more of a reply that starts late. An FM reply
is held as soon as its squelch opens, even when a look was about to start (at squelch 0 only with a carrier).

### Talk back

Turn on **Settings > Talk > Dual watch talk back** (off by default) and **PTT** follows the call. When a call ends on
the other channel, that channel becomes the selected one ("Talk back on B"), so **PTT** answers there. The 10 s timer
starts over with each reply and each call there. After it, the selection goes back ("Talking on A"). **#**, **1** (or **#**, **#**, **1** on a VFO pane with **VFO keys** on **Shortcuts**), the
**A/B** key or **Left** / **Right** go back at once. While it is on, the hint row says "# 1 back to A  Back stop" (or "# # 1 back to A  Back stop" on a VFO pane with **VFO keys** on **Shortcuts**).
DMR that names no caller or talkgroup (a repeater's idle signal) shows "DMR call" while it lasts but is not a call: it
starts no talk back and is not listed under the panes.

<img src="../ux/screens/240x320/home_dual_talk_back.png" width="200" alt="Talk back on B">

### Talk on B

Press **#**, **1** ("Talk on B", or **#**, **#**, **1** when a VFO pane is selected with **VFO keys** on **Shortcuts**). B is now the selected channel. On a radio with a Left / Right pair, **Right** selects B and **Left** selects A. A press of the **A/B** key
switches, and so does any side key set to **A/B** (Settings > Keys). With dual watch off, the **A/B** key only says "Turn on dual watch first". Hold **PTT** to talk. The watch goes on after you let go. You cannot change sides while you hold **PTT** or while the radio is transmitting.

<img src="../ux/screens/160x120i5/home_dual_on_b.png" width="200" alt="Dual watch Home with B selected">

### Change A or B

Press **#** on Home (or **#**, **#** when a VFO pane is selected with **VFO keys** on **Shortcuts**). The actions are:

| # | Action | Does |
|---|---|---|
| 1 | Talk on B (or A) | Selects the other channel |
| 2 | Change A | Opens the picker for A |
| 3 | Change B | Opens the picker for B |
| 4 | Caller | The actions for the last caller (dim until a call was heard) |
| 5 | Stop, stay on A (or B) | Ends dual watch on the selected channel |

<img src="../ux/screens/160x120i5/dual_actions.png" width="200" alt="Dual watch actions">

A channel can't be both A and B. Changing A or B clears the calls listed for it.

**Up** / **Down** and the knob move the selected channel through its zone, skipping the other channel. On the VFO they
step the frequency. In a zone with no other channel to go to, the radio says so ("Only one channel in this zone").

A channel you pick in Find, Channels or Zones becomes the selected channel; picking the other channel selects it. The
**VFO** key puts the selected channel on a VFO, and a second press takes it back to its channel. Copy to VFO copies
the selected channel into a VFO. A and B each get their own VFO, so both can be VFOs on different frequencies; the
radio remembers both. To set a VFO pane's frequency, select it and type the frequency. The digits appear on that pane
as you type; **Back** deletes a digit. Press **OK** or **#** to tune. Dual watch continues on the new frequency. With
no frequency being typed, **#** opens the dual watch actions (when **VFO keys** is **Shortcuts**, **#** opens an empty
frequency field first, and a second **#** opens the dual watch actions). Hotspot mode and a codeplug write don't stop dual watch.

The zone keys (**Previous zone** and **Next zone**) move the selected channel to the
previous or next zone, on the zone's first channel that isn't the other one ("A zone: Simplex"). The VFO is a stop
before the first zone, as on Home: the selected channel goes to the VFO the other one isn't on ("B: VFO"). Dual watch
goes on.
The **Home zone** key moves it to the first zone. If **Up** / **Down** are set to **Zone** (Settings > Keys), they do
the same, and the knob still steps the channel.

### Stop it

Press **Back** twice on Home. The first press says "Press Back again to stop dual watch", so a stray press doesn't stop
it. If you entered a frequency or changed a setting for now, **Back** clears that first. The radio stays on the
selected channel ("Dual watch off: on B"). These stop it too: **\***, **7**; holding the **A/B** key; **#**, **5**; and a side
key set to **Dual watch**. Starting a scan (**OK**, **6**, **1**, or the **Scan** key) stops it, staying on the selected
channel. Nothing else stops it. If the radio can't go on with a channel (it was deleted, for example), Home says where
the radio is: "Dual watch off: on COUNTY DMR".

### Keys

| Key | Does |
|---|---|
| **PTT** | Talks on the selected channel |
| **#** | The dual watch actions (on a VFO pane with **VFO keys** on **Shortcuts**: **#** opens the frequency field, and **#**, **#** opens the dual watch actions) |
| **\*** | The quick settings of the selected channel |
| **Up** / **Down**, the knob | The selected channel moves through its zone (VFO: a step) |
| **A/B** key (a press, or Settings > Keys), **Left** / **Right** | The other channel / A / B. With dual watch off, the **A/B** key says "Turn on dual watch first" |
| **Previous zone**, **Next zone**, **Home zone** | The selected channel goes to another zone |
| **Monitor** (held) | Opens the squelch on the selected channel. Dual watch waits there until you let go |
| **Dual watch** key (Settings > Keys), hold the **A/B** key | Starts (with the last B) and stops |
| **VFO** | The selected channel to the VFO, and back |
| **Back**, twice | Stops, staying on the selected channel |

Starting dual watch stops a zone scan. With **Large text** on (Settings > Display) Home shows one line per channel, the selected one
marked with an arrow.

[Design and layouts for every display](../ux/dual-watch.md)

The radio core can also scan a VFO range set by two frequencies. There is no menu item for that yet.
