<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
<!-- Copyright (c) 2026 David Behnke -->

# 014. Views: Channel and Quick Watch as resting views, five favourite slots

| | |
|---|---|
| Status | Proposed |
| Date | 2026-12-18 |
| Decides | What a view is, which views the radio rests in, how Quick Watch holds five favourite channels, its keys, its caller view, what counts as activity, and when the display timer restarts |

## Context

The owner tried Quick Watch on `releases/0.16` (2026-12-18) and reported the following.

1. **Pinning takes too many presses.** You go to the channel, then Tools > Quick Watch > Pin this channel.
2. **Noise counts as activity.** Any carrier, sync or open squelch raises the bar and stamps the history
   (`radio_sm.c`, the `SCAN_QUICK` branch that calls `quickwatch_note_signal`).
3. **You cannot choose where PTT talks.** This release has Auto only. PTT starts on pin 1 and moves only to the
   channel last talked on (`ptt_at`).
4. **Last heard has no navigation on small screens.** Up/Down scrolls it only where the screen shows it as a list
   (`qw_live_key`).
5. **The numbered boxes on the caller screen are hard to map to channels** (`ui_quickwatch_draw_pips`).
6. **The screen dims soon after a call ends.** The display timer does not restart at call end.
7. **Back stops Quick Watch.** It is a tool on top of the channel screen, so leaving a menu can cancel it.

The owner then proposed that Quick Watch is a place the operator stays in, like the channel screen, and that its five
channels are five favourites.

## Decision

### D1. Views

| View | Rests | Restored at power-on | Holds |
|---|---|---|---|
| Channel | Yes | Yes, and it is the fallback | Channels, VFO, Scan, dual watch |
| Quick Watch | Yes | Yes, if at least one slot is filled | The five favourite slots |
| Satellite | No | Never | Satellite operation |

- A view is a top-level screen with its own keys. "Mode" keeps its meaning of DMR, FM, P25 and so on.
- Backing out of any menu returns to the current view.
- The View function opens a pick list. A second press steps down the list. OK selects.
- The View function is assignable and has no default key. The main menu also has a View row.
- The Quick Watch key toggles between Channel view and Quick Watch view. The Scan key assignment stays.
- Entering Quick Watch starts its scan. Leaving it stops the scan. There is no Start row.

```mermaid
flowchart TD
  P([Power on]) --> Q{Last view was Quick Watch<br/>and a slot is filled?}
  Q -- yes --> QW[Quick Watch view]
  Q -- no --> CH[Channel view]
  CH -- View key or main menu --> PL[View pick list]
  QW -- View key or main menu --> PL
  PL --> CH
  PL --> QW
  PL --> SAT[Satellite view]
  SAT -- View key or main menu --> PL
  CH -- Quick Watch key --> QW
  QW -- Quick Watch key --> CH
  CH -- hold Quick Watch key --> PIN[Pin or unpin this channel]
  PIN --> CH
```

### D2. Five favourite slots

- Quick Watch holds five numbered slots. A slot keeps its number when another slot is cleared.
- A slot points to a channel in any zone, or holds a VFO frequency. It is a pointer, not a copy.
- There is one set of five.
- The Codeplug Editor edits the five slots.

### D3. The slot list

- The marker is the cursor. Up/Down moves it. PTT talks on the marked slot. OK acts on the marked slot.
- On a radio with digit keys, 1 to 5 put the marker on that slot. A digit for an empty slot does nothing.
- Empty slots are not drawn. Filled slots keep their numbers, so the list can read 1, 3, 5.
- With three or fewer slots filled, each row has a second line. It shows the last caller and its age. When nothing
  was heard on that slot, it shows the frequency and the mode.
- An "Add channel" row follows the filled slots when a slot is free and the row fits. The slot menu always has
  "Add channel…".
- Down from the last row goes into Last heard, which scrolls. On a 128×64 screen that is a second page.
- The corner shows AUTO or HOLD.

### D4. Slot menu and adding

| Where | OK opens |
|---|---|
| A filled slot | Hold here (or Release hold), Set channel…, Add channel…, Move up, Move down, Clear slot |
| The Add channel row | The zone list, then the channel list; a last zone row offers the VFO frequency |
| A Last heard entry | Talk here; Pin to slot N when a slot is free |
| Channel view, Quick Watch key held | Pins the current channel to the lowest free slot, or unpins it, with a toast |

A new channel goes to the lowest free slot. Move up and Move down exchange two slots' contents.

### D5. Auto and Hold

- **Auto:** the marker moves to the slot of the last call heard.
- A marker moved by hand stays until the next call heard. A call in the three seconds after a hand move does not
  take it.
- **Hold:** the marker stays until the operator selects Release hold. Scanning continues.
- After PTT, the existing sequence stays: listen on that slot, one pass of the others, then stay five seconds.

### D6. Caller view

- A strip above the signal bar has five positions. The active one is wide and shows its number and short name.
- The other positions show recent or older activity, or a dash for an empty slot.
- Up/Down leaves the call and tunes the next filled slot, in slot order. The marker moves with it.
- If that slot is quiet for five seconds, the scan resumes.
- The radio does not sample other slots during a call. The strip shows history from before the call.

```mermaid
stateDiagram-v2
  [*] --> Scanning: enter the view
  Scanning --> Caller: call heard, marker follows in Auto
  Caller --> Stay: call ends, display timer restarts
  Stay --> Scanning: quiet 5 s
  Stay --> Caller: call heard
  Caller --> OtherSlot: Up or Down
  OtherSlot --> Caller: call heard
  OtherSlot --> Scanning: quiet 5 s
  Scanning --> Talking: PTT on the marked slot
  Caller --> Talking: PTT
  Talking --> ReplyCheck: release
  ReplyCheck --> Caller: reply heard
  ReplyCheck --> OnePass: quiet
  OnePass --> Caller: call heard
  OnePass --> Stay: nothing heard, back on the talk slot
  Scanning --> SlotMenu: OK
  SlotMenu --> Picker: Set channel or Add channel
  Picker --> Scanning: OK
  SlotMenu --> Scanning: Back
  Scanning --> [*]: leave the view, scan stops
```

### D7. What counts as activity

| Signal | Live bar | History and Last heard |
|---|---|---|
| Digital, decoded call | Solid | Yes |
| FM, tone matches | Solid | Yes |
| FM, no tone set, held about one second | Solid | Yes |
| Anything else above the noise floor | Dim on colour, dotted on monochrome | No |

- Each slot keeps a slow average of its quiet reading. The bar measures above that floor.
- History fades as it does today: recent to 15 seconds, older to 60 seconds.

### D8. Display timer

- A call ending restarts the display timer, in every view.
- In Quick Watch, the display returns to the slot list when a call ends.

## Screens

Design sketches, not firmware output. Fonts and spacing are approximate. See [014/](014/) and the [walkthrough](014/walkthrough.html).

### MD-9600

Drawn at 128×64, enlarged.

| | |
|---|---|
| ![A. Pick the view](014/screens/md9600-a-pick-the-view.png) | **A. Pick the view.** The View key or the main menu opens this list. `Up/Down` and `OK` choose. The Quick Watch key toggles between Channel and Quick Watch. |
| ![B. First time: nothing pinned](014/screens/md9600-b-first-time-nothing-pinned.png) | **B. First time: nothing pinned.** Empty slots are not drawn. Only the Add channel row shows. `OK` opens the channel picker. |
| ![C. Add a channel: pick the zone](014/screens/md9600-c-add-a-channel-pick-the-zone.png) | **C. Add a channel: pick the zone.** The normal zone list. A last row offers the current VFO frequency. |
| ![D. Add a channel: pick the channel](014/screens/md9600-d-add-a-channel-pick-the-channel.png) | **D. Add a channel: pick the channel.** `OK` puts it in the lowest free slot and returns to Quick Watch. |
| ![E. Two slots filled](014/screens/md9600-e-two-slots-filled.png) | **E. Two slots filled.** Rows have a second line: the last caller and its age, or the frequency when nothing was heard. The Add channel row follows. |
| ![F. Three slots filled: 1, 3 and 5](014/screens/md9600-f-three-slots-filled-1-3-and-5.png) | **F. Three slots filled: 1, 3 and 5.** Slots 2 and 4 were cleared. The others keep their numbers. Three two-line rows fill the screen, so Add channel moves into the slot menu. |
| ![G. Four slots filled](014/screens/md9600-g-four-slots-filled.png) | **G. Four slots filled.** Rows go back to one line and the Add channel row returns. |
| ![H. All five filled, scanning](014/screens/md9600-h-all-five-filled-scanning.png) | **H. All five filled, scanning.** Slot 1 has a call now. Slot 3 was heard recently, slot 4 a while ago. The marker shows where PTT talks. |
| ![I. Move the marker by hand](014/screens/md9600-i-move-the-marker-by-hand.png) | **I. Move the marker by hand.** `Up/Down` moves it to slot 4. PTT now talks there. In AUTO the next call heard takes it back, but not in the first three seconds after you moved it. |
| ![J. OK on a slot: its menu](014/screens/md9600-j-ok-on-a-slot-its-menu.png) | **J. OK on a slot: its menu.** Six rows; the list scrolls to Clear slot. Hold here keeps this slot as your talk channel. |
| ![K. Held on slot 4](014/screens/md9600-k-held-on-slot-4.png) | **K. Held on slot 4.** The corner reads HOLD. Scanning continues and calls still show, but the marker does not move. The slot menu then offers Release hold. |
| ![L. A call comes in: caller view](014/screens/md9600-l-a-call-comes-in-caller-view.png) | **L. A call comes in: caller view.** The strip above the signal bar shows which slot you hear, with its name. Slot 4 shows recent activity, slot 1 older. |
| ![M. Up during the call: jump to slot 4](014/screens/md9600-m-up-during-the-call-jump-to-slot-4.png) | **M. Up during the call: jump to slot 4.** You leave the call and listen on slot 4. The marker comes with you. If it stays quiet for 5 seconds, scanning resumes. |
| ![N. Caller view with slots 2 and 4 empty](014/screens/md9600-n-caller-view-with-slots-2-and-4-empty.png) | **N. Caller view with slots 2 and 4 empty.** The strip always has five positions, so a position means the same slot. Empty slots show a dash and Up/Down skips them. |
| ![O. Past the last slot: Last heard](014/screens/md9600-o-past-the-last-slot-last-heard.png) | **O. Past the last slot: Last heard.** `Down` from the last row scrolls into Last heard, one entry per channel. `Up` from the top returns to the slots. |
| ![P. OK on a Last heard entry](014/screens/md9600-p-ok-on-a-last-heard-entry.png) | **P. OK on a Last heard entry.** Talk here goes to that channel. Pin to slot appears when a slot is free. |
| ![Q. Interference on slot 2](014/screens/md9600-q-interference-on-slot-2.png) | **Q. Interference on slot 2.** Signal with no call draws a dotted bar while it is there and leaves no history. |
| ![R. Pin from Channel view](014/screens/md9600-r-pin-from-channel-view.png) | **R. Pin from Channel view.** Holding the Quick Watch key on a channel drops it in the lowest free slot. Holding it again on a pinned channel removes it. |

### Colour handheld

Drawn at 160×128. Colour lets history fade through shades of green and leaves room for Last heard under the slots.

| | |
|---|---|
| ![Five filled, with Last heard](014/screens/colour-five-filled-with-last-heard.png) | **Five filled, with Last heard.** Bright green is live, mid green recent, dark green older. Slot 2 shows grey interference. On a keypad radio, `1` to `5` put the marker on that slot. |
| ![Three filled: 1, 3 and 5](014/screens/colour-three-filled-1-3-and-5.png) | **Three filled: 1, 3 and 5.** Two-line rows show the last caller and its age. The Add channel row follows. |
| ![Caller view with the slot strip](014/screens/colour-caller-view-with-the-slot-strip.png) | **Caller view with the slot strip.** The active slot is bright with its name. Neighbours with recent activity glow dimmer green. |
| ![Held on slot 4](014/screens/colour-held-on-slot-4.png) | **Held on slot 4.** HOLD turns amber. The marker stays on slot 4 while calls on other slots still show. |


## Alternatives considered

| Alternative | Why not |
|---|---|
| Scan as its own view | The owner placed it in Channel view; it needs no resting state |
| VFO as its own view | It is a state of Channel view today |
| Restore Satellite or Scan at power-on | Neither is useful without a pass or an operator present |
| A key that cycles views | Blind presses; a pick list shows where you are |
| A default View key on the MD-9600 | Every default key has a function; nobody loses one they use |
| Store the five as a real zone | Zones are scanned, edited and reordered in ways that do not fit five fixed slots |
| Close the gap and renumber on clear | Numbers lose their meaning for the strip and for digit keys |
| Draw empty rows | Wastes a third or more of a 128×64 screen |
| Always let the next call take the marker | A call that arrives as the operator keys up would move PTT to another channel |
| Record any carrier as history | The owner's noise report; Yaesu radios show history only for activity |
| Sample other slots during a call | Audio gaps, and lost frames on DMR |

## Consequences

- **Navigation changes on every board.** Back no longer leaves Quick Watch. The Tools > Quick Watch list goes away or
  becomes a shortcut to the view.
- **Flash.** The MD-9600 had about 7.5 KB free after voice prompts were dropped. Build and measure before any other
  drop; the owner decides drops.
- **Stored data.** The Quick Watch record changes from a dense list to five fixed slots. Existing pins migrate to
  slots 1 to N. The last view needs a stored setting.
- **PR #561** was written before this record. It is a held draft. Decide after acceptance whether to build on it or
  close it.
- **Quick menu.** ADR 009 defines one quick menu across modes. This record must not take its key in Channel view.
  Which key opens the slot menu in Quick Watch needs a check against 009.
- **Discovery.** With no default View key, a new user finds Quick Watch from the main menu or the hold-to-pin
  shortcut. The user documents must lead with those.
- **Steady interference on an FM channel with no tone** can still pass the one-second rule. The noise floor reduces
  it and does not remove it.

## Not verified

- No part of this ran on a radio. The descriptions of today's behaviour come from reading
  `core/radio/quickwatch.h`, `core/ui/ui_quickwatch.c` and `core/radio/radio_sm.c` on `releases/0.16`.
- How RadioFoundry treats the display timer at call end is not checked.
- How the Channel, VFO and Satellite screens are structured in code is not sized.
- What digit keys 1 to 5 do today on the keypad radios is not checked. If they have a function on that screen, D3's
  digit rule needs a second look.
