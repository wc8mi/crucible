<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
<!-- Copyright (c) 2026 David Behnke -->

# 017. Power calibration on the radio: a menu for the three slots, a backup file, and the page's part

| | |
|---|---|
| Status | Accepted (Owner, item 134, 2026-12-20). Open questions remain |
| Date | 2026-12-20 |
| Decides | Where a user calibrates transmit power (on the radio, in a menu), the menu's steps and keys, how calibration is backed up and restored, which radios get the menu and when, and what the Codeplug page keeps. Items 133 and 134 |
| Target | The 0.15 line, `releases/0.15`, after the 0.15.10 fix (PR #573). Owner, item 134 (2026-12-20) |

Decisions marked "Owner" are the owner's. The owner accepted the rest of this record. The choices still to make are
in the [open questions](#open-questions).

## Context

### What exists

Crucible has two calibration services. Both store drive values apart from the factory calibration, which nothing
writes.

| Service | Where | What it stores | Used by |
|---|---|---|---|
| Power tuning tables (`CONFIG_PA_TUNE`, PATUNE ops 0-4) | `main` and every release line | The board's calibration rows per frequency point | The Codeplug page's advanced table |
| Exact-frequency level presets (`CONFIG_PA_LEVEL_GUIDE`, PATUNE ops 8-12) | `releases/0.15` and `releases/0.16`; not on `main` yet | Up to three slots: a frequency and one drive per power level (`settings_t.pa_profile`, settings page 3) | The Codeplug page's guided wizard (`pa_level_wizard.js`) |

Every line also carries an older guided form in the DM-32UV board (`boards/dm32/pa_tune_dm32.c`, PATUNE ops 5-7): three
fixed windows (144-148, 430-<440 and 440-450 MHz), stored in the tuning sector. The level presets replace it on the
release lines. This record builds on the level presets.

The wizard works like this today ([debuglink.md](../../spec/debuglink.md) 3.31 on `releases/0.16`):

1. The page sends LEVEL_TRIAL: one level, one drive, one manual PTT test, armed for 30 s (`RADIO_PA_ARM_MS`).
2. The user presses PTT on the radio. The radio sends an FM carrier at that drive.
3. The page polls LEVEL_INFO every 250 ms and renews a one-second keepalive lease.
4. After the release, the user types the wattmeter reading in watts. The page computes the next drive.
5. LEVEL_STORE or SLOT_STORE saves the slot.

### What went wrong on the DM-32UV

The owner ran the wizard on a DM-32UV (FM, -L at 446.000 MHz, slot 1). After **Prepare for manual PTT** he pressed
PTT. The countdown stopped at about 27 s, the page showed a link error, locked up and never saw the press. PRs #571
and #573 (0.15.10) traced it to the cable:

**The shared-PTT gate.** The DM-32UV has no USB. Its programming cable is a USB-serial cable in the two-pin K1 jack,
on UART0. The PTT pin (GPIO 0x2B) is the same wire that carries the host's serial data to the radio
([hardware-dm32.md](../../spec/hardware-dm32.md) 6.2, measured). Two facts follow:

| Fact | Effect on the radio | Effect on the page flow |
|---|---|---|
| Every 0 bit the host sends pulls the PTT pin low | `drivers/input/sharedptt` counts the pin as PTT only 50 ms after the last good byte, and only after it is low for 20 ms with no framing error | A poll can look like a press. The gate stops that, at the cost of a short delay on a real press |
| A held PTT grounds the host-to-radio line | Nothing the host sends arrives while PTT is held. A press reads as one break, then silence | The page is blind for the whole test: no poll, no keepalive, no cancel reaches the radio |

The page flow needs a live link exactly while PTT is held, and on this cable that is the one time there is none.
0.15.10 works around it: a keyed manual test is exempt from the lease, and the page reads a poll that gets no answer
as "PTT may be held". That leaves these limits:

- The page sees the press only after its first poll times out, 1 to 2 s late.
- The page can't stop a test once PTT is down. Only the release, the 30 s deadline or the transmit time-out end it.
- The page can't tell a held PTT from a lost cable until 2 s after the deadline.
- The radio's own RF on the cable can read as a press. With the cable near the antenna, a 1750 Hz burst at the
  lowest power held the radio keyed for a minute (6.2). Calibration keys the higher levels too, with the cable in.
- The user types a watts reading on a computer while holding a radio on a dummy load.

### The owner's direction (items 133 and 134)

**Owner:** calibrate on the radio, not on the Codeplug page. The menu: pick calibration slot 1, 2 or 3; then the
frequency; then the level to set (-L, L, M, H, H+). The user moves the level up and down while watching the meter,
and presses PTT to test. The user never types a power number. Then save. The owner also needs a backup and restore of
the calibration values. He doubts that calibration over a K-plug cable works, so this record must say which radios
the menu covers and what happens on the others.

## Decision

### D1. A menu on the radio

- **Settings > Advanced > Power calibration**, next to Freq trim, the other calibration on the radio.
- The menu uses the level-preset service as it is: the three slots of `settings_t.pa_profile`, the drive bounds and
  ordering checks of LEVEL_TRIAL and LEVEL_STORE, and SLOT_STORE's one commit per slot. It adds no second store and
  no second set of checks (AGENTS.md, "One way to do a thing").
- No cable is needed. With no cable in the jack, the shared PTT line of the context plays no part.
- The radio shows drive as **steps from factory, then the stored value in brackets**: `+3 (68)` is three steps
  above factory, and 68 is the value the slot stores (Owner, item 134). It never shows or asks for watts. The user
  reads watts on the wattmeter, and moves the value on a sliding bar.
- It is core code (`core/ui`, `core/radio`), built for every board with the drive controls (`tx_drive_level`,
  `tx_drive`, `tx_drive_now`). Which radios turn it on, and when, is in [D6](#d6-radios).
- The menu takes the level count, names and aliases from the board (`board.power_count`, `board_power_name`,
  `radio_pa_drive_alias`). -L, L, M, H and H+ are the DM-32UV's five. Other radios have up to eight, and a level that
  shares another's adjustment is not listed on its own.
- A new switch, `CONFIG_PA_LEVEL_MENU`, needs `CONFIG_PA_LEVEL_GUIDE`. Off, the build stays clean and the menu row is
  gone.

### D2. The steps

```mermaid
flowchart TD
  A[Settings > Advanced > Power calibration] --> B[Before you start: dummy load and wattmeter]
  B -- OK --> C[Slot list: 1, 2, 3]
  C -- an empty slot --> D[Frequency: this channel's, or type digits]
  D -- OK --> E[Level list: -L L M H H+, Save slot]
  C -- a filled slot --> E
  E -- OK on a level --> F["Adjust: Up/Down, +3 (68) on the bar"]
  F -- hold PTT --> G[Testing: FM carrier, Up/Down still adjust]
  G -- release PTT, 30 s, or TOT --> H[Adjust, with the tested mark]
  H -- OK --> E
  E -- Save slot --> I[Save slot N? lists each level]
  I -- OK --> J[Saved: Undo last save in the list]
```

Backup and restore are not in this flow. They run on a computer ([D3](#d3-backup-and-restore)).

| Step | Screen | Keys |
|---|---|---|
| Before you start | Connect a dummy load and a wattmeter. The radio sends a carrier only while PTT is held, 30 s at most | OK continue, Back exit |
| Slot list | Slot 1, 2, 3 with each frequency or Empty; a note that backup and restore are done on a computer | Up/Down or the knob move, OK open, Back exit |
| Frequency (empty slot) | The current channel's or VFO's transmit frequency, in the large font | Digits type another, OK next, Back to the list |
| Level list | Each level says Factory, Saved or Changed; the last row saves the slot (with the count of changes); Undo last save and Clear slot when the slot has a save | OK adjust, Back done (asks to discard changes not saved) |
| Adjust | The level; the signed step from factory and the stored value in brackets, `+3 (68)`, in the large font; a sliding bar from the lowest to the highest drive the radio allows, with a tick at factory | Up/Down or the knob: 1 step; Left/Right: 10 steps; hold PTT: test; OK done |
| Testing | TRANSMITTING, the level and `+3 (68)`, the same bar, the time used of 30 s | Up/Down adjust while keyed; release PTT ends |
| Save | The slot's frequency, each level as factory or `+3 (68)`, which channels it changes | OK save, Back cancel |

Rules:

- **Frequency.** A slot is one exact frequency, as the service stores it. Channels whose transmit frequency is exactly
  that frequency use the slot (`settings_pa_drive`). A frequency already in another slot is refused with "Already in
  slot N". A frequency the radio can't transmit on is refused with the reason the transmit checks give. A filled slot's
  frequency changes only through Clear slot, then a new frequency.
- **Tuning.** While the menu is open, the radio sits on the slot's frequency in FM, simplex, with no tone. Scan, dual
  watch and Quick Watch stop. Leaving the menu goes back to the channel or VFO from before. Nothing is written to the
  channel.
- **Bounds.** A level moves only between the bounds LEVEL_INFO reports today (`radio_pa_drive_bounds`). They come
  from the drives in force at that frequency ([the reference](#d2-the-steps) below), not from the values being
  adjusted:

  | Level | Lowest | Highest |
  |---|---|---|
  | Lowest | 1 drive count | One under the next level's reference. Its own reference when the two are equal |
  | Middle | The reference of the level under it | One under the next level's reference. Its own reference when the two are equal |
  | Top | The reference of the level under it | Its own reference |

  `releases/0.15` has no drive floor. `tx_drive_floor` is on `releases/0.16` only
  ([open question 10](#open-questions)).
- **Bounds on the DM-32UV.** -L and L share one calibration row, and so do H and H+ (`dm32_power_row`). With no own
  values, the bounds give these ranges:

  | Level | Range |
  |---|---|
  | -L | Down only |
  | L | Up only, to under M |
  | M | Down to L, up to under H |
  | H | Down only, to M |
  | H+ | None: fixed |

  Whether the menu and the page keep these ranges is [open question 9](#open-questions). The adjust mockup draws L
  with room on both sides of factory, which these bounds do not give.
- **Order.** The bounds don't stop a raised L from passing a lowered M. LEVEL_STORE and SLOT_STORE refuse levels out
  of order at the save. What the menu does while adjusting is [open question 11](#open-questions).
- **At a bound** the step stops and the line under the bar says why.
- **A step** is the board's tuning unit. On the DM-32UV that is one row byte, 16 DAC counts
  ([hardware-dm32.md](../../spec/hardware-dm32.md) 11.5).
- **The value.** **Owner:** the screen shows the signed step and the stored value, `+3 (68)`. The radio stores drive
  counts, and `68` is that drive in board units (68 on the DM-32UV is about 1088 DAC counts). Factory drives are
  interpolated between calibration points, so they are usually not multiples of 16, and neither number need be whole.
  How the menu rounds and what Up/Down stores is [open question 12](#open-questions).
- **The reference.** The step is counted from the drive in force without the slot (`tx_drive_level`). That is the
  factory value, unless the advanced tuning table has own values: then it is the table's value. Whether the menu calls
  this "factory" is [open question 13](#open-questions).
- **Live adjust.** Up/Down during a test changes the drive at once through `tx_drive_now`, with the same bounds. This
  is how the user watches the meter follow the key. A board without `tx_drive_now` takes the new drive at the next
  key-up.
- **End of a test.** The release, 30 s from the key-up (`RADIO_PA_ARM_MS`), the transmit time-out, Back, or a power
  key. The radio then waits for the release before it keys again. There is no lease: the radio's own screen owns the
  test, and the screen is always there.
- **PTT outside the adjust screen** does nothing in the menu: no carrier on the slot list, the level list or the save
  screen.
- **Changes wait for Save.** Adjusted levels stay in RAM until Save slot. Leaving the level list with changes asks
  "Discard the changes to slot N?".
- **Text** is translated (`TR()` keys under `PACAL_*`), and the gallery renders every screen in every display class.

### D3. Backup and restore

**Owner (item 134):** the backup is saved in the codeplug or as a separate JSON file that a computer saves and
restores. The restore is done from a computer.

The radio holds no backup copy of its own, and its menu has no back up or restore row. The computer path is the
Codeplug page or the host tool:

| Part | Codeplug page | Host tool (`tools/rfoundry_debug.py`) |
|---|---|---|
| Back up | **Save calibration to file**: reads the three slots (SLOT_LIST) and the factory values (LEVEL_INFO) and saves a JSON file | `patune slots --save FILE` |
| Restore | **Load calibration from file**: shows the file's slots against the radio's, then writes each slot (SLOT_STORE) | `patune slots --load FILE` |

The file, `crucible-calibration/1`:

| Field | What |
|---|---|
| `board` | The board id (`dm32`) |
| `radio` | The radio's identity where the debug link reports one |
| `firmware`, `saved` | The firmware version and the time the file was made |
| `unit_step` | The board's step in drive counts (16 on the DM-32UV) |
| `slots` | Three entries: frequency in Hz, and per level the stored drive in DAC counts, as SLOT_LIST gives it, and the reference drive at that frequency ([D2](#d2-the-steps)) |

**The radio must be tuned to each slot.** SLOT_STORE, which restores and clears a slot, is refused unless the radio's
current channel is tone-free simplex FM on exactly that slot's frequency ([debuglink.md](../../spec/debuglink.md)
3.31). LEVEL_INFO gives reference drives only for the current channel. So a restore of three slots needs three
retunes, a clear needs one, and a backup needs one per filled slot for the reference drives. SLOT_LIST reads the
stored drives from any channel. Who tunes is [open question 8](#open-questions).

Rules:

- **Phase 1 format. Owner (item 134):** a separate JSON file.
- **Codeplug or file.** Calibration goes in a separate file by default. The Codeplug page can also put the same
  `crucible-calibration/1` block into the codeplug file it saves, as its own section. The codeplug image the radio
  receives never includes it (`site/static/js/codeplug/image.js` keeps calibration out of the image). Loading a
  codeplug never writes calibration; only **Load calibration** does. Whether the page offers the codeplug section is
  [open question 7](#open-questions).
- **The restore needs no PTT**, so it works on every cable, the K1 cable included. The radio must be idle on receive
  and on the slot's frequency, as above.
- **Checks.** The page and the host tool refuse a file made for another board. A file from another radio of the
  same board shows a warning first, because its values were measured on that radio's amplifier. The radio checks
  every slot as SLOT_STORE does today (bounds, order, frequency); a slot it refuses is reported and nothing else in
  that slot changes.
- **The radio reports it.** After a restore, the radio shows "Calibration restored" with the three slots as written
  (mockup 10). OK closes it. SLOT_STORE also saves and clears single slots, so it can't raise this notice by itself:
  the host must say that a restore is done. How it says so is [open question 14](#open-questions).
- **Undo stays on the radio.** Each save, clear and restore keeps the slot's values from before in the settings store
  ([settings-store.md](../../spec/settings-store.md) 3). **Undo last save** in the slot's level list puts them back.
  Undo is not a backup: it holds one step back per slot, 60 bytes for the three. Where they are stored is
  [open question 15](#open-questions).
- **Factory reset keeps the calibration.** `settings_defaults` now clears the whole record, presets included (a
  `memset`), so a factory reset appears to drop them today (not checked on a radio). The reset must carry `pa_profile`
  and the undo copy across. Clear slot is the way to remove one.
- The full flash backup of the flasher already holds the slots, but restoring it is all or nothing. It stays as it is.

### D4. The K-plug question

"K-plug" covers two kinds of cable. Only one shares PTT with the data line.

| Kind | Radios in `[radios]` | Data line | PTT | Page flow during a test |
|---|---|---|---|---|
| Two-wire serial in the K1 jack or the mic jack | DM-32UV; DM-36 (the DM-32UV's board code, its own jack not measured); DB25-D PRO (RJ-45 mic line "PTT / radio RXD", the side K1 jack carries the same pair) | UART0, host to radio on the PTT wire | Shared (`drivers/input/sharedptt`) | The link goes silent while PTT is held. 0.15.10 works around it, with the limits in the context |
| USB through the accessory jack | DM-1701, MD-UV380 | USB on the MCU's OTG_FS | A separate contact (accessory PTT, PE12 on the DM-1701) | The link should stay up while keyed. Not checked on a radio |
| USB on its own socket | MD-9600 (mini-USB at the rear), AT-D578UV (`d578uv`, `d578uva`) | USB CDC | The mic jack, apart from USB | The link stays up. The owner used the wizard on an MD-9600 |

The owner's doubt holds for the first kind. On those radios the page can't watch, stop or time a test. The menu
removes the cable from the test, so the doubt doesn't apply to it on any radio.

### D5. What the Codeplug page keeps

| Part | Radio with the menu | Radio without the menu |
|---|---|---|
| Show the three slots and the factory values (SLOT_LIST, LEVEL_INFO) | Kept | Kept |
| Save calibration to file, load from file (D3) | Kept: the only backup and restore | Kept |
| Clear a slot | Kept | Kept |
| Advanced power tuning table (PATUNE rows) | Kept | Kept |
| Guided wizard with a PTT test | Removed. The page says "To calibrate this radio, use Settings > Advanced > Power calibration on the radio." | Kept until the radio gets the menu |

- The radio says it has the menu in PATUNE INFO: `patune.level_menu=1`. The page reads that, not a list of radios.
- Once every radio in `[radios]` has the menu (D6), the wizard and its test plumbing go: LEVEL_TRIAL, the lease and
  the epoch logic stay only while some radio needs them (open question 3).

### D6. Radios

The menu is core code and the same on every radio. A radio turns it on in `config/crucible.mk` after its own bench
check with a dummy load and a wattmeter.

| Phase | Radios | Why |
|---|---|---|
| 1 | DM-32UV | The owner's radio and the radio the page flow fails on. The mockups below are for it |
| 2 | DM-36, DB25-D PRO | The other shared-PTT radios: the page flow has the same limits |
| 3 | MD-9600, DM-1701, MD-UV380, AT-D578UV | The page flow works or should work; the menu makes calibration the same on every radio |

**Release lines (Owner, item 134: the menu targets the 0.15 line).**

| Phase | Lands on | Waits for |
|---|---|---|
| 1, DM-32UV | `releases/0.15`, in the first 0.15 release after 0.15.10. The same change goes forward to `releases/0.16` so 0.16 does not lose it | The 0.15.10 fix (PR #573) in `releases/0.15`, then the owner's bench check on the DM-32UV |
| 2, DM-36 and DB25-D PRO | The 0.15 line only when each radio's bench check passes while the line is still open; otherwise the 0.16 line | Each radio's bench check. The switch stays off on that radio until then |
| 3, MD-9600, DM-1701, MD-UV380, AT-D578UV | The 0.16 line or later | Phase 1 on the radio, and each radio's bench check. Their page flow works, so they do not need a 0.15 patch |

The 0.15 line holds everything the menu builds on: the three slots (`settings_t.pa_profile`), LEVEL_TRIAL,
LEVEL_STORE, SLOT_LIST and SLOT_STORE, `RADIO_PA_ARM_MS`, and `tx_drive_now` on every radio in `[radios]`. It does not
have `tx_drive_floor` ([open question 10](#open-questions)). The page work of D3 and D5 (file backup, the wizard
hidden with `patune.level_menu=1`) lands with phase 1.
The version name of that release is the owner's call: by [Versions](../../../CRUCIBLE.md#versions) a new feature
raises the minor, and the 0.15 line so far took patches only.

Until a radio's phase, it keeps the page's wizard (D5). A radio whose bench check fails keeps the switch off, the
reason goes in its bring-up record, and its wizard stays.

### D7. Safety

- Only manual PTT keys a test. Debug link and injected PTT do nothing in the menu, as in a page trial today.
- Every test is FM, simplex, no tone, on the slot's frequency, through the normal transmit checks (band, TX allowed,
  battery). DMR is out of the menu.
- The first screen asks for a dummy load and a wattmeter. The radio can't check for either.
- The bounds and order of D2 are checked, the bounds at each step, again at key-up, and again when a saved slot is used
  (`settings_pa_drive` users). A slot that fails is ignored and factory values apply.

## Screens

DM-32UV mockups: the safe area inside the bezel, 220 × 310 px, drawn with the radio's fonts for this class (9×18 for
lists and text, 8×16 small, 12×24 and 16×32 for values; `core/ui/ui_screens.c`), 24 px rows, and the status strip and
hint bar of the gallery's `240x320i10x5` sheet. The keys are the DM-32UV's: OK (green), Back (red), the four-way key,
the channel knob, the digits and PTT (`boards/dm32/board_keys.h`). The files are SVG, drawn at twice the size.

| | Screen | File |
|---|---|---|
| 1 | Before you start | [01-before-you-start.svg](017/screens/01-before-you-start.svg) |
| 2 | Slot picker | [02-pick-slot.svg](017/screens/02-pick-slot.svg) |
| 3 | Frequency of a new slot | [03-frequency.svg](017/screens/03-frequency.svg) |
| 4 | Level picker | [04-pick-level.svg](017/screens/04-pick-level.svg) |
| 5 | Adjust, with the meter prompt | [05-adjust.svg](017/screens/05-adjust.svg) |
| 6 | PTT held: testing | [06-ptt-test.svg](017/screens/06-ptt-test.svg) |
| 7 | After a test | [07-after-test.svg](017/screens/07-after-test.svg) |
| 8 | Save and confirm | [08-save-confirm.svg](017/screens/08-save-confirm.svg) |
| 9 | Saved, with Undo | [09-saved.svg](017/screens/09-saved.svg) |
| 10 | Restored from a computer | [10-restored-from-computer.svg](017/screens/10-restored-from-computer.svg) |

![Before you start](017/screens/01-before-you-start.svg)
![Slot picker](017/screens/02-pick-slot.svg)
![Frequency](017/screens/03-frequency.svg)
![Level picker](017/screens/04-pick-level.svg)
![Adjust](017/screens/05-adjust.svg)
![Testing](017/screens/06-ptt-test.svg)
![After a test](017/screens/07-after-test.svg)
![Save and confirm](017/screens/08-save-confirm.svg)
![Saved](017/screens/09-saved.svg)
![Restored from a computer](017/screens/10-restored-from-computer.svg)

The mockups are drawings. The gallery (`make -C tests/host ui-gallery`) renders the real screens once they exist,
for every display class.

## Work

### Firmware

| Part | Work |
|---|---|
| `core/ui` | The screens of D2 (a new `ui_pacal.c`), the Advanced row, the bar and the toasts, `TR()` keys in every catalog |
| `core/radio` | A menu test request beside LEVEL_TRIAL: same checks, no lease, owned by the UI; live drive change while keyed; hold the slot's frequency in FM simplex with no tone while the menu is open, and restore the channel on exit; the restored notice after SLOT_STORE from a host |
| `core/settings` | The undo copy (open question 15); factory reset carries the presets and the undo copy |
| `hal` | Optional `tx_drive_step` (the board's step in drive counts; 1 when absent) |
| `boards/dm32` | `tx_drive_step` of 16 |
| `core/debuglink` | `patune.level_menu=1` in INFO; view keys for HIL: `pacal.screen`, `pacal.slot`, `pacal.level`, `pacal.steps`, `pacal.test` |
| Branch | `releases/0.15` after PR #573; then forward the same commits to `releases/0.16` |
| Config | `CONFIG_PA_LEVEL_MENU` in `config/features.mk` and `core/config.h`, its feature-matrix row, on for the DM-32UV in `config/crucible.mk` |

### Site

- The Codeplug page: Save calibration to file and Load from file (D3); hide the wizard when `patune.level_menu=1`
  (D5).
- `tools/rfoundry_debug.py`: `patune slots --save FILE` and `--load FILE`.
- Both tune the radio, or ask the user to, for each slot (open question 8).
- `site/crucible/docs`: a Power calibration page in STE, the steps on the radio, and the backup file.
- Specs: `docs/spec/ui.md` (the screens), `docs/spec/debuglink.md` 3.31 (INFO key, view keys),
  `docs/spec/settings-store.md` (the fields, factory reset), `docs/user/16-battery-and-power.md`.

### Tests

| Test | Checks |
|---|---|
| `uiFlowTest` | A flow opens each screen and checks `screen=<name>`: before you start, slot list, frequency, level list, adjust, testing, save, the restored notice |
| `radioCorePaLevelTest` | A menu test keys only on physical PTT; ends at release, 30 s, TOT and Back; refuses DMR, a tone, a repeater split and a band the radio can't transmit on; bounds and order at each step and while keyed; no lease needed |
| Settings test | Undo after save, clear and restore; factory reset keeps presets and undo; an old record with no undo field reads as empty |
| Site and tool tests | File save and load against the fake radio, in the page and in `rfoundry_debug.py`; the stored drives in the file match `+N (V)` on the radio, with the rounding of open question 12; a file for another board refused; another radio of the same board warned; the wizard hidden with `patune.level_menu=1` |
| Build | Each board with `CONFIG_PA_LEVEL_MENU=n` and `CONFIG_PA_LEVEL_GUIDE=n` |
| HIL (opt-in, `feature("pa_level_menu")`) | Navigation through the screens by injected keys, and that injected PTT does not key. Never keys the radio itself |
| Bench (owner) | DM-32UV, dummy load and wattmeter: each level on one UHF and one VHF slot, live adjust, save, power-off, read back, save to file, factory reset, load from file |

## Alternatives considered

| Alternative | Why not |
|---|---|
| Keep the page wizard and fix the link | The K1 cable can't carry data while PTT is held. No page change gets the link back during the test |
| A timed test the radio keys by itself (the page's timed option) | Keys the radio without a hand on PTT. On the shared cable the page still can't stop it |
| Ask for watts on the radio and compute the drive | The owner: the user never types a power number. A typed reading also hides a misread meter |
| A backup copy on the radio (Back up and Restore rows in the menu) | The owner wants the restore on a computer. A copy on the radio is lost with the radio |
| A menu only on the shared-PTT radios | Two ways to do one job, by radio. The menu is core code and serves every radio |

## Consequences

- Calibration works with no computer and no cable, on every radio that turns the menu on.
- The DM-32UV's page wizard and its 0.15.10 workaround stop being the way to calibrate it.
- Flash: a few screens and their text on each radio with the switch on. The size is measured in the first PR and
  goes in the feature-matrix row.
- The settings store grows by the undo copy (60 bytes, open question 15).
- Factory reset no longer clears calibration. A user who wants factory power uses Clear slot.

## Open questions

1. **Release line. Decided (Owner, item 134, 2026-12-20):** the on-radio menu targets the 0.15 line, the line of the
   0.15.10 fix. Phase 1 lands there and goes forward to 0.16; phases 2 and 3 follow [D6](#d6-radios).
2. **Live adjust while keyed.** Recommended: yes, through `tx_drive_now`, as in D2. The alternative is adjust only
   between key-ups, which is simpler and slower.
3. **The page wizard.** Remove it from every radio once all have the menu, with LEVEL_TRIAL and its lease? Recommended:
   yes, in the release after phase 3.
4. **Step size.** One row byte (16 DAC counts) on the DM-32UV, about the resolution of the old guided profiles. Too
   coarse at -L? Recommended: start at 16 and check on the bench; Left/Right gives 10 steps.
5. **The older DM-32UV guided profiles** (PATUNE ops 5-7, three fixed windows): migrate a saved one into a
   slot at the first start, or drop them? Recommended: migrate once, then stop reading them.
6. **Phase 2 and 3 order.** Recommended as in D6.
7. **Calibration in the codeplug file.** Offer the `crucible-calibration/1` section in the codeplug file the page
   saves, besides the separate file? Recommended: separate file only in phase 1. A codeplug is often shared or loaded
   into another radio, and the file keeps calibration with the one radio it was measured on. **Owner (item 134):**
   phase 1 uses the separate file; the codeplug section is not decided.
8. **Who tunes the radio for backup, restore and clear?** (a) The page or host tool sets each frequency itself, or asks
   the user to, and then uses the service as it is. (b) The firmware gets new or relaxed operations that store a slot
   and read reference drives for any frequency, with the same bounds and order checks.
9. **DM-32UV level ranges** ([D2](#d2-the-steps)). (a) Keep today's bounds: H+ is fixed and three levels move one way.
   (b) Widen the bounds in the shared service, for the menu and the page alike, with new limits checked on the bench.
10. **Drive floor on 0.15.** (a) Phase 1 brings `tx_drive_floor` from `releases/0.16`. (b) Phase 1 keeps a minimum of
    1 count on 0.15, and the floor arrives when the change goes forward to 0.16.
11. **Order while adjusting.** (a) The menu also stops a level at its neighbors' adjusted values. (b) The menu keeps the
    service's bounds only, and a save out of order is refused with the two levels named.
12. **Rounding of `+3 (68)`.** (a) Up/Down moves 16 counts from the exact reference drive, and the screen rounds both
    numbers. (b) Up/Down moves to multiples of 16, so the stored number is whole and the first step from the reference
    is shorter than the others. Either way the file holds drive counts.
13. **"Factory" with an advanced tuning table.** (a) Count from the drive in force and label it for what it is (factory,
    or the table's value). (b) Count from the factory calibration, which needs a new board hook; the bounds still
    follow the drives in force.
14. **The restored notice.** (a) A flag on the last SLOT_STORE of a restore. (b) A new PATUNE operation the host sends
    when the restore is done.
15. **Where Undo is stored.** (a) Its own settings page, so the presets' page keeps its length. (b) Appended to the
    presets' page: firmware from before then reads a length mismatch and skips the presets after a downgrade. How older
    firmware treats an extra page is not checked.

## Not verified

- Nothing was run on a radio. No radio was flashed or keyed for this record.
- That DM-36 and DB25-D share PTT with the cable's data line comes from the board code (`sharedptt` in their builds)
  and `hardware-db25d.md`, not from a measurement on those two radios.
- That the DM-1701 and MD-UV380 USB link stays up while PTT is held is read from their pin tables, not tested.
- That a factory reset drops the presets today is read from `settings_defaults`; the reset path was not run.
- The step size, the live adjust on each board and the flash cost are to be measured.
- The mockups are drawings in the radio's layout, not renders of firmware.
- The DM-32UV level ranges are worked out from `dm32_power_row` and `radio_pa_drive_bounds`, not read from a radio.
