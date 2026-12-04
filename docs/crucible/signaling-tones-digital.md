<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
<!-- Copyright (c) 2026 David Behnke -->
# Signaling tones in every digital mode

Design note for u110 (milestone 0.8.0). The owner asked that users can edit the talk permit and the call end tones
in the Codeplug Editor ("use those as default for now.. just make it editable", 2026-12-03). Most of this exists as
Signaling tones ([radio-features.md](../spec/radio-features.md) 4.3, codeplug keys 0x0007-0x0009,
[codeplug-settings.md](../spec/codeplug-settings.md) 3.3). This note closes three gaps.

Regula: u110. It builds on u108 (the new talk permit and call end tones, and the mic gate in every digital mode).

## 1. What exists

| Part | Now |
|---|---|
| Events | Start (talk permit), End (our transmission ends), Idle (a reception ends) |
| Outputs | One per event for DMR (`sig_dmr`), one for FM (`sig_fm`): Default, Off, Speaker, On air, Speaker + air. Idle has no air copy |
| Chain | 10 steps of {Hz, ms} per event. A chain with no step is the event's standard sound |
| Radio | Settings > Signaling tones; the `sig-chain` screen edits the steps |
| Editor | Radio tab, Signaling tones: a card per event, "Not set" or the outputs, the steps, a pitch roll and Play |

## 2. The gaps

1. `sig_out()` gives `sig_dmr` on DMR and `sig_fm` on every other mode. P25, NXDN, YSF and M17 do not read it: the
   air engines' tick (`air_tick`) and the permit before keying (`air_permit_on`) play `BEEP_TX_PERMIT`,
   `BEEP_TX_PERMIT_SHORT` and `BEEP_CALL_END` directly.
2. Customize (the editor) and the `sig-chain` screen (the radio) start from an empty chain. A user who wants to
   change one note of the standard sound must type the whole sound first.
3. The editor's Play is on a set chain only. "Not set" has no preview of what the radio plays.

## 3. Decisions

### 3.1 One "Digital" output

`sig_dmr` becomes the output of every digital mode: DMR, P25, NXDN, YSF and M17. The record does not change (no new
field, no new key). The editor and the radio call it "Digital"; the C name stays `sig_dmr`, to keep upstream merges
cheap.

`sig_out()` returns `sig_dmr` when the channel's mode is digital, `sig_fm` on FM (and on the listen-only modes, AM and
broadcast FM, which transmit nothing).

### 3.2 Digital tones are local only

The owner, 2026-12-03: "the tones are only local only.. never on the air". No signaling tone goes on air in a digital
mode, DMR included.

| Output | Digital (DMR, P25, NXDN, YSF, M17) | FM |
|---|---|---|
| Default | the radio's own sound, as now (the talk permit and call end switches) | as now |
| Off | no sound | as now |
| Speaker | the event's chain on the speaker | as now |
| On air, Speaker + air | not offered. A stored 3 or 4 reads as Speaker | as now |

- The radio's Digital rows and the editor's Digital output offer Default, Off and Speaker only.
- A record that holds On air (3) or Speaker + air (4) for Digital, from older firmware or another tool, reads as
  Speaker in the firmware (`sig_out()`) and in the editor (`kv.js getRecord`). The bytes stay as stored until the
  user changes the record. Idle never had an air copy: such a record still reads as absent, as before.
- FM does not change. Its end tone on air is the roger beep, a separate feature.
- The DMR on air code goes: the encoder's tone requests (`ambeVoiceTxTone`, `ambeVoiceTxToneCancel`, the tone
  frames in `ambeVoice.c`), its caller (`sig_air_dmr`) and its guards (`SIG_AIR_GUARD_MS`, `SIG_AIR_END_GUARD_MS`).
  It saves 864 bytes on the DM-1701 image. The call stack's tail hold (`dmr_voice_source_t.busy`) stays: it is a
  generic hook with its own test, and no source sets it now.

The speaker copy goes through u108's mic gate (`tx_mic_gate_for`), as the fixed beeps do: a start tone never goes on
air with the voice. A board with `CAP_BEEP_NOT_ON_AIR` plays the start tone before keying, in the talk permit's hold,
as it does the fixed permit now.

### 3.3 One table of standard sounds

The standard sounds are in one C header, `core/radio/sig_defaults.h`. `beep.c` builds `p_permit` and `p_call_end` from
it, and `sig_chain()` returns them for an empty chain. Today `sigtone.c` has a second copy by hand (`s_permit`,
`s_end`); it goes.

| Event | Standard sound (u108; the owner's pick from a commercial radio's alert tone page) |
|---|---|
| Start | silence 40 ms, then 1570, 1050, 1570, 1320 Hz, 40 ms each (200 ms) |
| End, Idle | 640 Hz 100 ms, then 950 Hz 50 ms (150 ms) |

The editor gets the same table from a generated file, `site/static/js/codeplug/sigdefaults.js`. The generator,
`tools/sig_defaults.py`, reads the header. `tools/sig_defaults.py --check` runs in `tools/ci.sh` and fails when the
file is not what the header gives. No one edits the JS by hand.

The site build does not need the C tree: the generated file is committed, as the feature matrix is.

### 3.4 Customize and the radio screen start from the standard sound

- Editor: Customize sets the record to the event's standard chain. Before, it set an empty chain. The outputs follow
  what the radio does by default, so Customize alone changes nothing the user hears, and an edit to a step is heard
  at once:

  | Event | Digital | FM |
  |---|---|---|
  | Start | Speaker (the talk permit plays there) | Default |
  | End | Default (digital has no end tone by default) | Default |
  | Idle | Speaker (the call end beep plays there) | Default |

  Before, Customize set every output to Default, and Default plays the fixed beep, not the chain: a user who changed
  a step heard no change.
- Radio: on an empty chain, the `sig-chain` screen shows the standard steps, and the body reads "Standard sound". The
  first step edited writes the whole standard chain with that one step changed (one record write: the step's
  usual `UI_SET_SIG_STEP` with the `UI_SIG_STEP_FILL` flag; two jobs in a row would meet a busy job queue). A chain that has steps edits as now.
- Reset (editor) and "Not set" keep their meaning: the radio's own sound.

### 3.5 Preview of "Not set"

"Not set" gets a Play button. It plays the event's standard chain (the generated table) with the same sine and 2 ms
fades as a set chain. The text beside it says "The radio's own sound".

## 4. Nothing changes for a user who edits nothing

- An absent key is still the radio's own sound: the same fixed beeps and switches.
- An empty chain still plays the standard sound, which is the same pattern as the fixed beep.
- FM is not changed.

## 5. Tests

| Where | What |
|---|---|
| Host, `radioCoreTest` | DMR, P25, NXDN, YSF, M17: a custom Start and Idle on Speaker plays the chain; Off silences; Default plays the fixed beep; a stored On air plays on the speaker and sends no tone frame. The mic gate is closed while the start tone sounds |
| Host, `sigToneTest` | `sig_chain()` of an empty chain equals the header's table and the beep pattern |
| Host, `uiFlowTest` | The `sig-chain` screen on an empty chain shows the standard steps; editing step 2 stores the standard chain with step 2 changed |
| Site | Customize sets the standard chain; "Not set" Play uses it; `sigdefaults.js` matches the header (`--check`) |
| HIL | None new: no tone goes on air |

## 6. Docs and UI

- radio-features.md 4.3, codeplug-settings.md 3.3, the user guide's sound page, the STE page, the changelog.
- Labels: "DMR start tone" and the other DMR rows become "Digital start tone" (new keys: one key, one English).
  The gallery is regenerated for the changed screens.
- The editor's "DMR output" becomes "Digital output", with a note that names the modes and says speaker only.
- An impeccable critique with screenshots of the editor cards and the radio screens goes in the PR.

## 7. Order of work

1. This note; the generator and the editor part on `release/0.8.0`.
2. Merge `release/0.8.0` once u108 is in it (merge, no rebase).
3. The header, `beep.c` and `sigtone.c` on the shared table; the air modes; the radio screen.
4. Docs, translations, gallery, critique, the full `tools/ci.sh` with the C-SKY matrix; a PR into `release/0.8.0`.
5. Radio check (the owner): edit the start tone in the editor, write it, hear it on DMR, M17 and P25, on the speaker only.
