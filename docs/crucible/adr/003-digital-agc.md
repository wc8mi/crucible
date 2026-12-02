<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 David Behnke -->

# 003. Digital AGC: two switches, defaults per radio

| | |
|---|---|
| Status | Accepted (2026-11-27, KF8S); revision 1 (2026-11-29, KF8S) |
| Date | 2026-11-26 |
| Decides | How the digital receive and transmit audio levels are set on each radio |
| Supersedes | [002](002-tx-level-on-air.md) |

## Context

Each digital mode has its own audio level settings (Settings > Talk & listen):

- **RX AGC** for DMR, P25, NXDN and YSF: Off, or a target from -36 to -12 dBFS.
- **TX level** for DMR and YSF: Off, or a target from -30 to -12 dBFS before the encoder. NXDN uses the DMR value.
- **P25 TX**: a fixed -20 dBFS target. The Mic AGC toggle turns it on or off.

A good level differs by radio: one radio needs a louder TX target than the others, and another a louder RX
target. ADR 002 kept one on-air setting and added a trim per board, but the trims were never merged. Most users want
good levels without setting eight values. Tinkerers still want every value.

## Decision

1. **Two switches.** **Digital AGC RX** and **Digital AGC TX**, each On or Off, in Settings > Talk & listen above the
   per-mode rows.
2. **On: the radio's defaults.** Each mode uses the radio's default target, in the feature matrix table
   [Digital AGC defaults](../../feature-matrix.md#digital-agc-defaults). The four radios use -30 for RX except one at
   -25, and -30 for TX (DMR, NXDN, YSF) except one at -26. Revision 1: -30 for TX on every radio.

   Values are dBFS targets at the encoder input (TX) or the speaker path (RX), as the settings meant before ADR 002.
   P25 TX is -20 on every radio. Revision 2: -26. Revision 4: the radio's, as DMR (-30).
3. **Off: the user's values.** Each mode uses its own row: RX AGC for DMR, P25, NXDN, YSF; TX level for DMR, P25
   (new), NXDN (new, no longer shared with DMR), YSF. Each list keeps **Off** (no leveling for that mode).
4. **Rows stay visible.** With a switch On, its rows are dimmed and show the value in use. OK on a dimmed row says
   "Digital AGC sets the level". The user's manual values are kept and come back when the switch goes Off.
5. **Both switches start On**, on a new radio, after a factory reset and after an update. Revision 1: every firmware
   change sets them On again, with Mic AGC.
6. **The defaults live with the board.** `board_t` holds `rx_agc_default_db` and `tx_level_default_db` (0 = the core
   default, -30). Shared code never tests a radio. P25's -20 is in shared code.
7. **Mic AGC no longer controls P25 leveling.** The P25 TX level does. Mic AGC stays for a vocoder with its own AGC.
   In P25, Mic gain dims as "AGC" when P25 leveling is on.
8. **ADR 002 is superseded.** The difference between radios is in the defaults, not in a trim. PR #2 is closed.

## Options considered

| Option | Why not |
|---|---|
| A trim per board, one on-air setting (ADR 002) | Two numbers to explain per mode. The defaults table gives the same result with one. |
| Hide the rows when a switch is On | The user cannot see the level in use. |
| One switch for RX and TX | RX and TX are tuned for different reasons; owners asked for each. |

## Consequences

- **Settings record.** Four bytes are appended (settings_t 424 to 428 bytes): a marker (0xA6; 0xAA since Revision 3), the two switches
  (bit set = manual), the P25 TX level and the NXDN TX level (each a choice + 1; 0 = unset: P25 reads -20, -26 since Revision 2, the radio's TX default since Revision 4, NXDN reads
  the DMR value). A record shorter than 428 bytes, or with another marker, reads as both switches On.
- **Upstream collision.** This block is Crucible's own. If RadioFoundry later appends its own field at byte 424, a
  Crucible radio reading such a record sees a wrong marker and uses the defaults. There is a 1 in 256 chance that a
  foreign byte equals 0xA6, so its other bytes are read as manual values. A user who installs RadioFoundry after
  Crucible should reset the settings. The reverse happened to the Mic input: Crucible put it in a byte upstream had
  reserved (399), and upstream later took that byte. It moved into the NXDN block
  ([ADR 004, Revision 1](004-nxdn-radio-default.md#revision-1-mic-input-moves-into-the-block)).
- **Existing radios.** After the update, both switches are On. Saved DMR and YSF values stay as manual values. NXDN
  starts from the DMR value and P25 from -20 (-26 since Revision 2, the radio's default since Revision 4).
- **Debug link.** View keys show both switches and the level in use per mode, so HIL tests can check them.

## Revision 1: one TX default, and On after every update

Date 2026-11-29. Asked by KF8S: "dmr dm32 tx is not staying at target of -34 .. so we need it's tx agc default target
to be -30 for NXDN, DMR, YSF when tx agc is turned on", and "whenever we upgrade firmware we are going to force mic agc
on. folks can turn it off, but every release we are going to turn it back on ... same with digital rx agc on and
digital tx agc on."

**TX default -30 on every radio.** The one radio at -26 came from ADR 002's measurement: on a Yaesu receiver it
needed an encoder target 4 dB above the setting to reach the -34 dBFS on-air reference (-26 = -30 + 4). That radio's
microphone carries a large DC offset (about 1,180 counts), and at the time the leveler counted the DC as speech level,
so it held the speech 4 dB low. Since the AMBE path removes the DC before the gain (`CONFIG_TX_DC_BLOCK`, PR #68), the
leveler sees only the speech, and the +4 makes that radio about 4 dB hotter than the others, above the -34 reference.
Its default is now -30, the same as the other radios. -34 is ADR 002's on-air reference, not a menu choice (TX choices
are -30 to -12); no code reads it. P25 stays -20, M17 -30. An on-air check of the new level is part of the next radio
round.

**On after every firmware change.** The first start after a firmware change sets Mic AGC, Digital AGC RX and Digital
AGC TX On. The user can turn each Off; the next firmware change sets them On again. No notice is shown.

- The record keeps the build that last started with it: the low 24 bits of the commit (`RFOUNDRY_GIT_ID`) in
  `fw_build` (offsets 449-451, the record's former tail padding, written 0 by every earlier release). The commit, not
  the release version: test builds and untagged builds have no release name, and a tester moving between them should
  get the same defaults as a user moving between releases. 24 bits make a false "same build" a 1 in 16 million chance.
- `settings_init` compares it with the running build. When they differ, it sets the three switches On, writes the build
  and saves the record once. The same build changes nothing. A build without git (ID 0) changes nothing.
- Fresh settings have no build stored, so the first start sets the three On too: on a new radio Mic AGC starts On.
- Behind `CONFIG_AUDIO_AGC_ON_UPDATE`: off in RadioFoundry's tree, on in `config/crucible.mk`. With it off, the field
  is kept as read and nothing else changes.

## Revision 2: P25 TX -26

Date 2026-12-01. Approved by KF8S with the IMBE level fix (PR #153). The full-rate codec's gain now matches the other
full-rate coders ([mbe.md](../../spec/mbe.md) 2.2). Before, other radios decoded our frames about 10 dB under the
encoder's input, so the -20 target reached them at about -30. With the fix, -20 would reach them at about -20, 10 dB
over the other modes. `DAGC_P25_TX_DB` is now -26, on every radio. An unset P25 TX level row (0) reads -26 too.

No settings migration. With Digital AGC TX On, P25 uses the constant, not the stored row, and every firmware change
sets Digital AGC TX On (Revision 1), so each radio transmits at -26 after the update. A stored row is written only when
the user sets it in the menu, so it is the user's choice and stays: it applies when the user turns Digital AGC TX Off.

## Revision 3: TX levels in 1 dB steps

Date 2026-12-01. Asked by KF8S, to give room to experiment. The TX level list is now Off and -40 to -10 dBFS in 1 dB
steps (`TX_LEVEL_CHOICES` 32; choice c is c - 41 dBFS), for every mode's row. The defaults stay: -30 for DMR, NXDN and
YSF (the board's), -26 for P25, -30 for M17.

The stored TX level bytes hold a choice, so a choice of the old list (c, -32 + 2c dBFS) would change meaning. The
block's marker is now 0xAA. A record marked 0xA6 has each TX level byte (`tx_level_dmr`, `tx_level_ysf`, the block's
`tx_level_p25` and `tx_level_nxdn`, and `tx_level_m17`) moved to the same dB at load (2c + 9), and is marked 0xAA in
RAM; the next save keeps it. A record without the block moves `tx_level_dmr` and `tx_level_ysf`. A byte past the old
list reads Off (or unset). Older firmware reading a 0xAA record sees another marker and loads the block's defaults.

The menu edits a TX level row with Up and Down; each step is stored and applied at once. First the step was only
stored on OK, and a PTT press during the edit sent the level stored before, not the one shown (u66, found on a radio
during a test). OK now closes the edit, and Back stores the level the edit opened with again.

## Revision 4: P25 TX follows the radio's default

Date 2026-12-01. Asked by KF8S after his field tests on 2026-12-01: P25 at -30, the same as the other modes. P25 now has no special case: with Digital AGC TX On it uses the radio's
`tx_level_default_db`, as DMR, NXDN and YSF do (0 = -30, `DAGC_DEFAULT_DB`); `DAGC_P25_TX_DB` is gone. Every radio's
default is -30. An unset P25 TX level row reads the same. M17 keeps its own -30 (`DAGC_M17_TX_DB`).

No settings migration, for the reason in Revision 2: with the switch On, P25 uses the default, and every update sets
the switch On.

## Plan

| Step | Work | Needs a radio |
|---|---|---|
| 1 | Settings, policy, menu, P25 and NXDN targets, tests, docs | No |
| 2 | A test release with all four radios | No |
| 3 | An on-air check of each radio's defaults | Yes |

## Review log

| Round | Reviewer | Result |
|---|---|---|
| 1 | Independent (code) | Revise: settings size assert, upstream collision, runtime dim precedent, P25 tied to Mic AGC, NXDN profile, setting id plumbing, default units, debug link and HIL, docs, build matrix |
| 2 | Independent (code) | Revise: marker set in RAM at defaults and load; remove the Mic AGC to P25 coupling |
| 3 | Independent (code) | Revise: host tests that assume today's behavior; append setting ids at the end |
| 4 | Independent (code) | Accept. Note: the stub settings must also start with both switches On |
