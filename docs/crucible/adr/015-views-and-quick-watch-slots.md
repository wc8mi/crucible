<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
<!-- Copyright (c) 2026 David Behnke -->

# 015. Views: Channel and Quick Watch as resting views, five favorite slots

| | |
|---|---|
| Status | Proposed |
| Date | 2026-12-18 |
| Decides | What a view is, which views the radio rests in, how Quick Watch holds five favorite channels, its keys, its caller view, what counts as activity, and what wakes the display |

## Context

The owner tried Quick Watch on `releases/0.16` (2026-12-18) and reported the following. An independent review
corrected several facts in the first draft; this text includes them.

1. **Pinning takes too many presses.** You go to the channel, then Tools > Quick Watch > Pin this channel. The zone
   editor also has a pin row (`ui_menus.c`, `ui_quickwatch_toggle_channel`). There is no way to pin from the channel
   screen with one key.
2. **Noise counts as activity.** Any carrier, sync or open squelch raises the bar and stamps the bar history
   (`radio_sm.c`, the `SCAN_QUICK` branch that calls `quickwatch_note_signal`). Last heard is written only on a hold
   with a signal the scan stops for; a signal-only hold is listed as "-".
3. **You cannot choose where PTT talks.** PTT keys on the channel the scan is tuned to at that moment. The ">"
   marker (`ptt_at`) is drawn only: it starts on pin 1 and moves to the pin last transmitted on. The marker and the
   transmitter can differ.
4. **Last heard has no navigation on small screens.** The list shows only on tall screens (`qw_list_shown`). A
   128×64 screen has no Last heard list.
5. **The numbered boxes on Home during a call are hard to map to channels** (`ui_quickwatch_draw_pips`).
6. **The screen dims soon after activity.** The display timer already restarts when a played call ends
   (`ui_backlight.c`, `radio_view_wakes`); upstream RadioFoundry does the same. Two gaps fit the report: a call that
   is decoded but not played does not wake the screen, and Quick Watch swaps between its bars and Home with no wake.
   The default is dim after 30 seconds.
7. **Back stops Quick Watch.** Back on the live screen ends the session (`qw_live_key`). Quick Watch is a tool on top
   of the channel screen, not a place the operator stays.

The owner then proposed that Quick Watch is a place the operator stays in, like the channel screen, and that its five
channels are five favorites.

Quick Watch is built for three radios today: MD-9600, DM-32UV and DM-36 (`config/crucible.mk`).

## Decision

### D1. Views

| View | Rests | Restored at power-on | Holds |
|---|---|---|---|
| Channel | Yes | Yes, and it is the fallback | Channels, VFO, Scan, dual watch |
| Quick Watch | Yes | Yes, if at least one slot is filled | The five favorite slots |
| Satellite | No | Never | Satellite operation |

- A view is a top-level screen with its own keys. "Mode" keeps its meaning of DMR, FM, P25 and so on.
- Quick Watch view is its own base screen. It is not a state of the Channel (Home) screen.
- Backing out of any menu returns to the current view. Back in Quick Watch view does nothing.
- The View function opens a pick list. A second press steps down the list. OK selects.
- The View function is assignable and has no default key. The main menu also has a View row.
- The Quick Watch key function toggles between Channel view and Quick Watch view. From Satellite it goes to Quick
  Watch.
- Leaving Satellite returns to the view the operator came from.
- Entering Quick Watch starts its scan and ends dual watch. Leaving it stops the scan and returns to the channel or
  VFO the operator had before. It does not start dual watch again.
- The Scan function does nothing in Quick Watch view. Hold Up/Down set to Scan does nothing there. Hold Up/Down set
  to Quick Watch toggles the view.
- The quick menu of ADR 009 keeps its key. On a radio with no QUICK key, a long OK opens it, as on Home.
- Views, the pick list and the two key functions are built only where `CONFIG_QUICK_WATCH` is on.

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
  SAT -- leave --> PREV[The view you came from]
  CH -- Quick Watch key --> QW
  QW -- Quick Watch key --> CH
  CH -- Pin to Quick Watch key --> PIN[Pin or unpin this channel]
  PIN --> CH
```

### D2. Five favorite slots

- Quick Watch holds five numbered slots. A slot keeps its number when another slot is cleared.
- A slot points to a channel in any zone, or holds a VFO frequency. It is a pointer, not a copy.
- A VFO slot is simplex receive, as today.
- A channel or frequency can be in one slot only. A second pin shows "Already in slot N".
- A slot whose channel was deleted shows "Missing". The scan skips it. Clear slot or Set channel repairs it.
- There is one set of five.
- The Codeplug Editor edits the five slots.

### D3. The slot list

- The marker is the cursor. Up/Down moves it. The radio keeps scanning while it moves. OK acts on the marked slot.
- On a radio with digit keys, 1 to 5 put the marker on that slot. A digit for an empty slot does nothing.
- Empty slots are not drawn. Filled slots keep their numbers, so the list can read 1, 3, 5.
- An "Add channel" row follows the filled slots when a slot is free. The slot menu also has "Add channel...".
- With no slot filled, the view shows only the Add channel row and does not scan.
- The corner shows AUTO or HOLD.

| Screen | Rows | Last heard |
|---|---|---|
| 128×64 | One line per slot, always | A second page below the last row. First cut if flash is short (owner, 2026-12-18) |
| 160×128 and larger | Two lines per slot with three or fewer filled, else one line | Under the slots, scrolls |

The second line shows the last caller and its age. When nothing was heard on that slot, and always for a VFO slot, it
shows the frequency and the mode.

### D4. Slot menu and adding

| Where | OK opens |
|---|---|
| A filled slot | Hold here (or Release hold), Set channel..., Add channel..., Move up, Move down, Clear slot |
| The Add channel row | The zone list, then the channel list; a last zone row offers the VFO frequency |
| A Last heard entry | Talk here; Pin to slot N when a slot is free |

- A new channel goes to the lowest free slot. Move up and Move down exchange two slots' contents.
- Clear slot on the marked slot moves the marker to the next filled slot and releases Hold.
- **Pin to Quick Watch** is a new key function, separate from the Quick Watch function. It has no default. In Channel
  view it pins the current channel to the lowest free slot, or unpins it, with a toast. The owner assigns it to a
  press or a hold.
- The zone editor's pin row stays. It calls the same function.

### D5. PTT, Auto and Hold

- **PTT** stops the scan, tunes the marked slot, then transmits. If a call plays on another slot, PTT still goes to
  the marked slot.
- **Auto:** the marker moves to the slot of the last call heard.
- A marker moved in the slot list stays until the next call heard. A call on another slot in the three seconds after
  that move does not take it.
- **Hold:** the marker stays until the operator selects Release hold. Scanning continues, and calls on other slots
  still play.
- After PTT, the existing sequence stays: listen on that slot, one pass of the others, then stay five seconds.

### D6. Caller view

- A strip above the signal bar has five positions. The active one is wide and shows its number and short name.
- The other positions show recent or older activity, or a dash for an empty slot. The strip replaces the numbered
  boxes on Home.
- Up/Down leaves the call and tunes the next filled slot, in slot order. The marker moves with it. The three-second
  rule in D5 does not apply, because the marker is on the tuned slot.
- If that slot is quiet for the Scan delay setting (five seconds by default), the scan resumes.
- The radio does not sample other slots during a call. The strip shows history from before the call.

```mermaid
stateDiagram-v2
  [*] --> Empty: enter the view, no slot filled
  Empty --> Scanning: a slot is filled
  [*] --> Scanning: enter the view
  Scanning --> Empty: last slot cleared
  Scanning --> Caller: call heard, marker follows in Auto
  Caller --> Stay: call ends, display wakes
  Stay --> Scanning: quiet for the Scan delay
  Stay --> Caller: call heard
  Caller --> OtherSlot: Up or Down
  OtherSlot --> Caller: call heard
  OtherSlot --> Scanning: quiet for the Scan delay
  Scanning --> Talking: PTT, tune the marked slot
  Caller --> Talking: PTT, tune the marked slot
  Stay --> Talking: PTT, tune the marked slot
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

| Signal | Live bar | Bar history and Last heard |
|---|---|---|
| Digital, a decoded call, played or not | Solid | Yes |
| FM, tone matches | Solid | Yes |
| FM, no tone set, squelch open for one second with no gap | Solid | Yes |
| Anything else above the noise floor | Dim on color, dotted on monochrome | No |

- Each slot keeps a slow average of its quiet reading, in RAM only. It starts from the first quiet reading and has an
  upper limit, so a steady carrier cannot hide a real signal.
- The floor moves the zero of the bar. It does not decide whether a signal is activity.
- History fades as it does today: recent to 15 seconds, older to 60 seconds.
- A signal-only hold no longer makes a "-" entry in Last heard.

### D8. What wakes the display

- A call that counts as activity in D7 wakes the display and restarts its timer when the call ends. This applies in
  every view and includes a decoded call that is not played.
- A signal that is not activity does not wake the display. On FM this replaces "any open squelch".
- Quick Watch wakes the display when it returns to the slot list after a call.

## Screens

Design sketches, not firmware output. Fonts and spacing are approximate. See [015/](015/) and the [walkthrough](015/walkthrough.html).

### MD-9600

Drawn at 128×64, enlarged. One line per slot at this size.

| | |
|---|---|
| ![A. Pick the view](015/screens/md9600-a-pick-the-view.png) | **A. Pick the view.** The View key or the main menu opens this list. `Up/Down` and `OK` choose. The Quick Watch key toggles between Channel and Quick Watch. |
| ![B. First time: nothing pinned](015/screens/md9600-b-first-time-nothing-pinned.png) | **B. First time: nothing pinned.** Empty slots are not drawn. Only the Add channel row shows. `OK` opens the channel picker. |
| ![C. Add a channel: pick the zone](015/screens/md9600-c-add-a-channel-pick-the-zone.png) | **C. Add a channel: pick the zone.** The normal zone list. A last row offers the current VFO frequency. |
| ![D. Add a channel: pick the channel](015/screens/md9600-d-add-a-channel-pick-the-channel.png) | **D. Add a channel: pick the channel.** `OK` puts it in the lowest free slot and returns to Quick Watch. |
| ![E. Two slots filled](015/screens/md9600-e-two-slots-filled.png) | **E. Two slots filled.** One line per slot on this screen. The Add channel row follows the filled slots. |
| ![F. Three slots filled: 1, 3 and 5](015/screens/md9600-f-three-slots-filled-1-3-and-5.png) | **F. Three slots filled: 1, 3 and 5.** Slots 2 and 4 were cleared. The others keep their numbers. Empty slots are not drawn. |
| ![G. Four slots filled](015/screens/md9600-g-four-slots-filled.png) | **G. Four slots filled.** The Add channel row shows while a slot is free. |
| ![H. All five filled, scanning](015/screens/md9600-h-all-five-filled-scanning.png) | **H. All five filled, scanning.** Slot 1 has a call now. Slot 3 was heard recently, slot 4 a while ago. The marker shows where PTT talks. |
| ![I. Move the marker by hand](015/screens/md9600-i-move-the-marker-by-hand.png) | **I. Move the marker by hand.** `Up/Down` moves it to slot 4. PTT now talks there. In AUTO the next call heard takes it back, but not in the first three seconds after you moved it. |
| ![J. OK on a slot: its menu](015/screens/md9600-j-ok-on-a-slot-its-menu.png) | **J. OK on a slot: its menu.** Six rows; the list scrolls to Clear slot. Hold here keeps this slot as your talk channel. |
| ![K. Held on slot 4](015/screens/md9600-k-held-on-slot-4.png) | **K. Held on slot 4.** The corner reads HOLD. Scanning continues and calls still show, but the marker does not move. PTT goes to slot 4 even while another slot is talking. The slot menu then offers Release hold. |
| ![L. A call comes in: caller view](015/screens/md9600-l-a-call-comes-in-caller-view.png) | **L. A call comes in: caller view.** The strip above the signal bar shows which slot you hear, with its name. Slot 4 shows recent activity, slot 1 older. |
| ![M. Up during the call: jump to slot 4](015/screens/md9600-m-up-during-the-call-jump-to-slot-4.png) | **M. Up during the call: jump to slot 4.** You leave the call and listen on slot 4. The marker comes with you. If it stays quiet for 5 seconds, scanning resumes. |
| ![N. Caller view with slots 2 and 4 empty](015/screens/md9600-n-caller-view-with-slots-2-and-4-empty.png) | **N. Caller view with slots 2 and 4 empty.** The strip always has five positions, so a position means the same slot. Empty slots show a dash and Up/Down skips them. |
| ![O. Past the last slot: Last heard](015/screens/md9600-o-past-the-last-slot-last-heard.png) | **O. Past the last slot: Last heard.** `Down` from the last row opens Last heard as a second page. On the MD-9600 this page is the first cut if flash runs short. `Up` from the top returns to the slots. |
| ![P. OK on a Last heard entry](015/screens/md9600-p-ok-on-a-last-heard-entry.png) | **P. OK on a Last heard entry.** Talk here goes to that channel. Pin to slot appears when a slot is free. |
| ![Q. Interference on slot 2](015/screens/md9600-q-interference-on-slot-2.png) | **Q. Interference on slot 2.** Signal with no call draws a dotted bar while it is there and leaves no history. |
| ![R. Pin from Channel view](015/screens/md9600-r-pin-from-channel-view.png) | **R. Pin from Channel view.** The Pin to Quick Watch key function, assigned to a hold, drops this channel in the lowest free slot. Using it again on a pinned channel removes it. |

### Color handheld

Drawn at 160×128. Color lets history fade through shades of green and leaves room for Last heard under the slots.

| | |
|---|---|
| ![Five filled, with Last heard](015/screens/color-five-filled-with-last-heard.png) | **Five filled, with Last heard.** Bright green is live, mid green recent, dark green older. Slot 2 shows grey interference. On a keypad radio, `1` to `5` put the marker on that slot. |
| ![Three filled: 1, 3 and 5](015/screens/color-three-filled-1-3-and-5.png) | **Three filled: 1, 3 and 5.** Two-line rows show the last caller and its age. The Add channel row follows. |
| ![Caller view with the slot strip](015/screens/color-caller-view-with-the-slot-strip.png) | **Caller view with the slot strip.** The active slot is bright with its name. Neighbours with recent activity glow dimmer green. |
| ![Held on slot 4](015/screens/color-held-on-slot-4.png) | **Held on slot 4.** HOLD turns amber. The marker stays on slot 4 while calls on other slots still show. |


## Alternatives considered

| Alternative | Why not |
|---|---|
| Scan as its own view | The owner placed it in Channel view; it needs no resting state |
| VFO as its own view | It is a state of Channel view today |
| Quick Watch as a state of the Home screen | Home's digit keys, long OK and Back already have jobs there |
| Restore Satellite or Scan at power-on | Neither is useful without a pass or an operator present |
| A key that cycles views | Blind presses; a pick list shows where you are |
| A default View key on the MD-9600 | Every default key has a function; nobody loses one they use |
| Press toggles the view and hold pins, on one key | A key holds one function for press and one for hold; a second function needs no new mechanism |
| Store the five as a real zone | Zones are scanned, edited and reordered in ways that do not fit five fixed slots |
| Close the gap and renumber on clear | Numbers lose their meaning for the strip and for digit keys |
| Draw empty rows | Wastes a third or more of a 128×64 screen |
| Two-line rows on 128×64 | Three rows need 48 pixels in the 5×8 font; 47 are free |
| Always let the next call take the marker | A call that arrives as the operator keys up would move PTT to another channel |
| In Hold, PTT answers the call that is playing | Hold means the talk channel does not move; Up/Down reaches the call in one press |
| Record any carrier as history | The owner's noise report; Yaesu radios show history only for activity |
| Sample other slots during a call | Audio gaps, and lost frames on DMR |

## Consequences

- **Boards.** Only the MD-9600, DM-32UV and DM-36 build Quick Watch, so only they get views. Other boards do not
  change. The CI matrix builds with `QUICK_WATCH` off; the three boards' own images are the build check.
- **The UI base screen.** Today the resting screen is Home at the bottom of the screen stack, and `ui_go_home()` has
  about 43 callers. Each must return to the current view. This is the largest UI change.
- **The radio core.** PTT must tune the marked slot. Slot stepping in `radio_sm.c` assumes a dense list and must
  index five slots with gaps. The one-second FM rule and the noise floor are new per-slot state.
- **Display wake is shared code.** The FM rule in D8 changes when the screen lights on every board, with or without
  Quick Watch.
- **Stored data.** The Quick Watch record keeps its 5 × 8 byte layout, so old records read unchanged as slots 1 to N.
  The reader stops closing gaps. The last view is one new stored bit in the settings record.
- **Tools > Quick Watch** goes away; the view replaces it.
- **Flash.** The MD-9600 has about 7.5 KB free. Build and measure first. If it does not fit, the Last heard page on
  128×64 is cut first. Any further drop is the owner's decision.
- **PR #561** was written before this record. It is a held draft. Decide after acceptance whether to build on it or
  close it.
- **Discovery.** With no default View key, a new user finds Quick Watch from the main menu. The user documents must
  lead with that.
- **Steady interference on an FM channel with no tone** can still pass the one-second rule. The user documents must
  say so.
- **Work that comes with it:** a UI flow test that opens the view, a gallery render, a layout check at 128×64 and
  160×128, a host test for each rule (marker, three-second rule, slot gaps, noise floor, PTT tune, power-off and
  restore), the specs (`radio-features.md`, `ui.md`), user and site documents, the feature matrix, and translation
  keys in every catalog.

## Not verified

- No part of this ran on a radio, and nothing was built. Flash figures come from the feature matrix, not a build.
- Which of the two display gaps in Context 6 the owner saw is not confirmed.
- What is stored if power goes off while the scan sits on a slot is not traced. Channel view must come back on the
  channel the operator had before Quick Watch.
- The 128×64 sketches were not checked against the UI simulator's fonts.
- The default of the Home keys setting, and which keypad radios have digit keys, are not checked.
