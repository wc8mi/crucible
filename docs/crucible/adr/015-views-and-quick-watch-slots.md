<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
<!-- Copyright (c) 2026 David Behnke -->

# 015. Views: Channel and Quick Watch as resting views, five favorite slots

| | |
|---|---|
| Status | Accepted (amendment 1). [Amendment 3](#amendment-3-the-chosen-channel-of-quick-watch) applies from 0.17 |
| Date | 2026-12-18 |
| Decides | What a view is, which views the radio rests in, how Quick Watch holds five favorite channels, its keys, its caller view, what counts as activity, and what wakes the display |

Where this record and [Amendment 1](#amendment-1-ptt-persist-wake-and-the-view-states) differ, Amendment 1 is in force.
Amendment 3 changes nothing for 0.16.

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

Amendment 1 replaces this flowchart. The pin step is superseded: Pin to Quick Watch pins only. Unpin is Clear
slot in the slot menu. The replacement flowchart is in [A5](#a5-caller-view-hold-satellite-last-heard).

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

Amendment 1 supersedes the pin-or-unpin rule in this section. Pin to Quick Watch pins only. Unpin is Clear slot
in the slot menu. See [A3](#a3-sparse-slots-home-machinery-key-ids-layout).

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

- On a colour panel 150 px wide or wider, a live call shows the caller large in the centre, a small cycling
  detail line under it, the slot name, a live signal bar, and the five-position strip. The cycle lasts about
  two seconds while the call runs, shows only fields the current mode provides, skips empty fields, and does
  not cycle when only one field remains. A new call starts the cycle at the first field. When there is no
  callsign, a name or ID takes the large slot. Quick Watch shows the AGC before-to-after pair whenever the
  mode has AGC and both readings exist, even if Settings receive audio levels is off. FM shows the stored
  channel CTCSS or DCS. The 128×64 panel keeps the one-line activity block.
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
| ![R. Pin from Channel view](015/screens/md9600-r-pin-from-channel-view.png) | **R. Pin from Channel view.** The Pin to Quick Watch key function, assigned to a hold, drops this channel in the lowest free slot. Unpin is Clear slot in the slot menu (Amendment 1). |

### Color handheld

Drawn at 160×128. Color lets history fade through shades of green and leaves room for Last heard under the slots.

| | |
|---|---|
| ![Five filled, with Last heard](015/screens/color-five-filled-with-last-heard.png) | **Five filled, with Last heard.** Bright green is live, mid green recent, dark green older. Slot 2 shows gray interference. On a keypad radio, `1` to `5` put the marker on that slot. |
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

## Amendment 1: PTT, persist, wake and the view states

| | |
|---|---|
| Status | Accepted: owner answers 1 to 4, and the marker freeze and PTT mark with no objection. A2 to A6 are the author's resolution of the review, open to objection. |
| Changes | Context 3 and 6, D1, D2, D3, D4, D5, D6, D7, D8, the diagrams, the sketch captions named below, and Consequences. The rest of this record stays. |

An independent review of the accepted record (PR #562) found that Context 3 is false, that PTT and power-off have no
working path in the text, and that D1, D6, D8 and the sketches contradict each other. Dave locked the owner answers
on 2026-12-18. This amendment records those answers and the review findings as decisions. Firmware for 0.16 follows
this amendment.

### Owner answers

| No. | Question | Decision |
|---|---|---|
| 1 | Amend ADR 015 | Yes. The number stays 015. |
| 2 | A call the radio does not play | Wake the screen only for the five Quick Watch slots. The played-only rule on every other board and in Channel view stays. |
| 3 | Noise on a no-tone FM slot | Audio and scan stops stay as today for 0.16. D7 is bars and history only. |
| 4 | Pin to Quick Watch key | Pin only. Unpin is from the slot menu. The key is not a toggle. |

Also in this amendment, with no objection from Dave: the marker freezes while a slot menu, picker or Last heard page
is open; the caller view marks the PTT slot when it differs from the heard slot.

### A1. Context 3 and PTT

Context 3 is corrected. Today PTT stops a running scan. When the scan is searching and holds no signal, `ptt_down`
cancels `SCAN_QUICK`, restores the channel Quick Watch started from, and transmits there. When a signal is held,
the radio stays on the tuned slot. The `>` marker is drawn only. The tuned slot, the marker and the origin can be
three different channels.

D5 is replaced as follows.

- In Quick Watch view, PTT does not end the scan and does not leave the view. It keeps `SCAN_QUICK`, tunes the
  marked slot, and keys. It does not restore the origin.
- If a call plays on another slot, PTT still goes to the marked slot.
- After PTT, the sequence "listen on that slot, one pass of the others, then stay five seconds" is new work. Today
  `scan_stop` has already set `SCAN_OFF`, so the post-TX mini-scan does not run after a keyed PTT.
- `ptt_down` needs a Quick Watch branch. A VFO slot needs the same care: `quickwatch_vfo_restore` must not run on
  that key.
- A host test covers PTT in the view: scan still `SCAN_QUICK`, tuned to the marked slot, origin not restored.

The marker does not move while a slot menu, picker or Last heard page is open.

### A2. Power-off and the last view

While Quick Watch runs, `persist()` stores the origin channel and both VFOs, as it does for dual watch. It never
stores the tuned slot or a pinned VFO frequency.

The last view is the named bit `SETTINGS_VIEW_QUICK_WATCH` in a new settings field `view_flags`, appended to
`settings_t`. An older record reads 0, which is Channel view. The CPS and the debug link readers of the settings
record accept the longer payload.

At boot, `ui_quickwatch_boot` still loads the pins. If `SETTINGS_VIEW_QUICK_WATCH` is set and at least one slot is
filled, boot then starts the Quick Watch scan. Channel view is the fallback, on the origin that `persist()` stored.

Host tests: power off with the scan on a channel slot, and power off in a VFO slot; reload; assert the origin
channel and VFOs, and that boot starts the scan when the bit is set.

The "Not verified" item on power-off is closed by this rule. The host tests still have to be written.

### A3. Sparse slots, Home machinery, key ids, layout

- Sparse slots stay numbered. Clearing slot 2 leaves slots 1, 3, 4 and 5. `compact()`, `unpack`, `quickwatch_next`,
  `quickwatch_step` and the dense index fields must keep the slot numbers.
- A channel slot is a pointer (number, zone, position). A VFO slot stores the frequency and the mode.
- Move up and Move down exchange two slots' contents. The numbers stay with the positions. The marker and Hold stay
  on the same slot number.
- Set channel into a channel already in another slot is refused, with the same "Already in slot N" as a second pin.
- The pips on Home and the live-screen/Home swap in `ui_quickwatch_tick` go away. D6's strip is drawn in Quick Watch
  view. It does not replace boxes on Home.
- Home-only key handling is also active in Quick Watch view: Hold Up/Down, Home key functions, the long-OK quick
  menu, and the knob. In the slot list, digit keys 1 to 5 still put the marker on that slot, as D3 says.
- `ui_go_home()` and the Satellite key return to the current view's base screen. Banners, the emergency screen,
  incoming-call screens and TX-denied overlays work over that base.
- The View and Pin to Quick Watch function ids are appended after `KEYFN_QUICK_WATCH`, never inserted. Stored key
  assignments keep their ids.
- On 128×64, five one-line rows need a new layout. The live screen's `qw_layout` forces `row_h` of at least 11, so
  five rows are 55 px and do not fit in the 47 px under the strip. A `uiSim --layout` check at 128×64 and 160×128 is
  part of the work.

Pin to Quick Watch pins the current channel to the lowest free slot and shows a toast. It does not unpin. Unpin is
Clear slot in the slot menu. The zone editor pin row stays; it pins, and it unpins from that editor row.

On a channel already in a slot, Pin to Quick Watch shows "Already in slot N" and does not pin again. With all five
slots full it shows "Slots full" and does not pin.

Sketch R's caption "Using it again on a pinned channel removes it" is superseded.

### A4. Activity, wake, and noise

D7 still decides bars, bar history and Last heard. For 0.16 it does not change what the scan holds or what the
speaker plays. Noise on a no-tone FM slot still opens the squelch, still stops the scan, still plays, and still
waits the Scan delay. The screen may show that signal as not activity.

Context 6 has a third gap: on FM, an open squelch on noise keeps the screen lit today (`radio_view_wakes`).

D8 is replaced as follows.

- A played call still wakes the display and restarts its timer when the call ends, in every view, on every board.
- A decoded call that is not played wakes the display only when that call is on one of the five Quick Watch slots,
  and only in Quick Watch view. Channel view and every board without that view keep the played-only rule.
- In Quick Watch view only, a signal that D7 does not count as activity does not wake the display. On FM in that
  view this uses the one-second rule. Channel view and every board keep today's wake rule, including FM noise that
  opens the squelch and plays.
- `radio_view_wakes` is a pure function of `radio_view_t` and has no time input. The FM one-second rule needs a new
  field on `radio_view_t`. Every board copies that struct. The UI and the debug link view read it.
- The other `radio_view_wakes` lines stay: own TX, TX denied, a satellite pass, and a broadcast.
- Quick Watch wakes the display when a call ends and the view enters Stay, and again when Stay ends on the slot
  list. "Stay" is the Scan delay wait after a call, the same wait as OtherSlot.

### A5. Caller view, Hold, Satellite, Last heard

- The caller strip marks the heard slot and, when they differ, the PTT slot (underline or `>`). In Hold the two
  can differ, and the screen shows both.
- Sketch H and the color three-filled sketch show a live call in the slot list. D6 still holds: a heard call shows
  the caller view.
- Hold keeps the marker on its slot when a call arrives on another slot. Up/Down in the caller view still leaves
  the call and tunes the next filled slot. The marker moves with that operator action. Hold then applies to the
  new marked slot.
- The Quick Watch key from Satellite goes to Quick Watch. Any other leave from Satellite returns to the view the
  operator came from. Opening the pick list does not leave the view. Choosing Satellite from Quick Watch leaves
  the view and stops the scan. Returning from Satellite to Quick Watch starts the scan again when a slot is filled.
- Talk here on a Last heard entry stays in Quick Watch view and tunes that channel. Leaving the view is still the
  Quick Watch key or the pick list.

The first flowchart gains the Satellite to Quick Watch edge on the Quick Watch key.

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
  SAT -- Quick Watch key --> QW
  CH -- Quick Watch key --> QW
  QW -- Quick Watch key --> CH
  CH -- Pin to Quick Watch key --> PIN[Pin this channel]
  PIN --> CH
```

### A6. State table

Hold freezes Auto follow. It does not freeze the operator's Up/Down.

| State | What the screen shows | What PTT does | Exit |
|---|---|---|---|
| Empty | Add channel row. No scan. | Does not key. | OK opens the picker. Leave the view. |
| Scanning | Slot list. AUTO or HOLD. Marker is the cursor. | Keep `SCAN_QUICK`, tune the marked slot, key. | OK opens the slot menu. Down past the last row opens Last heard when that page is built. Leave the view. |
| Caller, Auto | Caller view. Strip marks the heard slot and, if different, the PTT slot. Marker follows the last call heard, after the three-second hand-move guard. | Keep `SCAN_QUICK`, tune the marked slot, key. | Call ends: Stay. Up/Down: OtherSlot. |
| Caller, Hold | Caller view. HOLD. Marker stays when another slot talks. Strip still marks heard and PTT. | Keep `SCAN_QUICK`, tune the marked slot, key. | Release hold. Call ends: Stay. Up/Down: OtherSlot, marker moves. |
| OtherSlot | Tuned slot after Up/Down from a call. Marker is on that slot. | Keep `SCAN_QUICK`, tune the marked slot, key. | Quiet for the Scan delay: Scanning. Call heard: Caller. |
| Stay | After a call. Display wakes. Slot of the last call, or the tuned slot after Up/Down. | Keep `SCAN_QUICK`, tune the marked slot, key. | Quiet for the Scan delay: Scanning, slot list, display wakes. Call heard: Caller. |
| Talking | Transmit on the marked slot. Scan stays `SCAN_QUICK`. | Already keyed. | Release. The post-TX mini-scan is new work. |
| Missing | Slot row shows Missing. Scan skips it. | Does not key. | Clear slot or Set channel. |
| SlotMenu | Slot menu. Marker frozen. | Keep `SCAN_QUICK`, tune the frozen marker's slot, key. | Back: Scanning. Set channel or Add channel: Picker. |
| Picker | Zone list, then channel list, or the VFO row. Marker frozen. | Does not key. | OK or Back returns. |
| Last heard page | Last heard. Marker frozen. | Does not key. | Back or Up from the top: slot list. Talk here stays in the view. |

Clearing the slot that Hold names releases Hold. Entering the view with every filled slot Missing shows those rows
and does not scan. A call that arrives while the slot menu is open does not move the marker.

### A7. Flash

Measure first, on the MD-9600, with `QUICK_WATCH` off and on, in the first firmware push. If the image does not
fit, the Last heard page on the MD-9600 is the first cut. Any drop beyond that page is the owner's decision.
`VOICE_PROMPTS` is already off in the MD-9600 default image. DM-36 free flash is measured with the same build.

### A8. Consequences this amendment adds

- **Boards.** Views stay on the MD-9600, DM-32UV and DM-36. Other boards keep the played-only wake rule. The FM
  one-second wake field is shared, because `radio_view_t` is shared.
- **The radio core.** The `ptt_down` Quick Watch branch, origin persist, sparse slot indexes, the FM view field,
  and the QW-only not-played wake.
- **Work.** Host tests for PTT, power-off on a channel slot and on a VFO slot, slot gaps, and the wake rules. The
  rest of the work list in Consequences stays.

### A9. Left as the accepted record had them

This amendment does not decide PTT retune latency, a short press, or DMR repeater sync. It does not give the noise
floor cap or its update step. It does not say which Home caller lines the caller view omits on 128×64. It does not
decide the Last heard page on 160×128: with three two-line rows that page may show only one line. It does not
add a Satellite "unavailable" state. Those stay open for a later change.

## Amendment 3: the chosen channel of Quick Watch

| | |
|---|---|
| Status | Accepted: Dave, 2026-12-23, as decision 10 of the [navigation design for 0.17](../navigation-0.17.md#58-talk-here-in-quick-watch-the-chosen-channel). Dave approved the whole design on the same day. Building starts with its stage 1, when the first two stages of Last heard are in `releases/0.17`. |
| Applies | When all of stage 1 of that design is on, in 0.17. If its code comes as two pull requests, that is with the second one, and the first changes nothing here. Until then, and for 0.16, everything above stays as it is. |
| Changes | D4, D5 (A1), A5 and A6, only as listed here. |

Amendment 2 is kept for the plan of Last heard (PR #604), which writes it in its Stage 1.

*Talk here* on a row of Last heard makes the channel of that row the **chosen channel**. PTT uses it in place of the
marked slot, also when it is in none of the five slots. Section 5.8 of the design has the whole rule.

| Place | It says | Added |
|---|---|---|
| A1, which replaces D5 | PTT tunes the marked slot and keys. A host test covers that | A chosen channel comes before the marked slot, with a host test of its own |
| D4 and A6, *Clear slot* | On the marked slot, or on the slot that Hold names, it releases Hold | On any slot it releases Hold, and it ends a chosen channel |
| A5, the caller strip | It marks the PTT slot when that differs from the heard one | No slot is marked for PTT when the chosen channel is in none. The PTT line names the channel |
| A5, *Talk here* | It stays in the view and tunes that channel | It also makes that channel the one PTT uses, and puts Quick Watch on Hold. The marker moves to its slot if it has one. It ends when the marker is moved by hand, with *Release hold*, *Clear slot* or another *Talk here*, when no slot is filled any more, and when Quick Watch ends |
| A6, Empty | No scan, and PTT does not key | Clearing the last slot ends a chosen channel. PTT stays refused, with `No slot: add a channel` |
| A6, each state with "tune the marked slot, key" | PTT uses the marked slot | The same exception: a chosen channel comes first |
| A6, Talking | The radio transmits on the marked slot | With a chosen channel, it transmits on that one. The scan stays `SCAN_QUICK` |
| A6, Missing | PTT does not key | With a chosen channel, PTT uses that one |
| A6, Last heard page | *Talk here* stays in the view | It sets the chosen channel, as in A5 |

If the chosen channel is edited, deleted or cannot be tuned, PTT is refused with the reason. It never uses the marked
slot instead.
