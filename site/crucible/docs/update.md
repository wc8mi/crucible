<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
<!-- Copyright (c) 2026 David Behnke -->
---
title: Update the radio
group: Start
order: 10
requires: none
summary: Put a new Crucible version on a radio that has RadioFoundry or Crucible.
---
The Crucible site updates a radio that has RadioFoundry or Crucible. It does not install Crucible on a radio that
has the manufacturer's firmware. For a first install, install RadioFoundry first. Then use the Crucible site to
update to Crucible.
<!-- spec: docs/crucible/adr/001-installer-two-paths.md -->

## Before you start

You must have these items:

- A computer with Windows, macOS or Linux. A phone or a tablet cannot do the update.
- Google Chrome or Microsoft Edge. Safari and Firefox cannot connect to the radio.
- The programming cable of the radio.
- A radio with a charged battery, or with a power supply.

The site shows its terms one time on each computer. Read them and accept them before the first update.

## Do the update

1. Open the [Crucible site](../index.html) and click **Update**.
2. Set the radio to on. Do not hold a key.
3. Connect the programming cable to the radio and to the computer.
4. Click **Connect** and select the radio in the list.
5. Read the version that is on the radio now.
6. Select a version in **Select a version**. The newest version is first.
7. Read the release notes under the version.
8. Click **Update to** and the version name.
9. Do not disconnect the cable. Wait for the message that the update is complete.
10. Click **Check the radio**. The site reads the firmware and the voice codec.
11. Click **Make a backup of the radio**, or click **Finish without a backup**.

If the radio cannot do the update through the cable, the site shows **Put the radio in update mode**. It shows the
steps for your radio. The steps are also on the [Radios](radios.md) page.

## What the update keeps

The update keeps your channels, settings, calibration and the voice codec. The Crucible images do not contain a voice
codec. The site does not change the codec that is in the radio.

## An older version

You can select a version that is older than the version on the radio. The site then shows a caution. Make a backup
first. Then select **I have a backup and I accept the risk**. An older version can read your settings in a different
way.

## If the update stops

The site shows a message that starts with **STOP**. Read the message and do the step it gives.

| Message | What to do |
|---|---|
| The radio does not have RadioFoundry or Crucible | Install RadioFoundry first. Then do the update again. |
| No version is available for your radio | Wait for a new release, or ask in the Crucible community. |
| The update stopped | Put the radio in update mode. Then do the update again. |
| This is not the radio you selected | Disconnect the cable. Connect the correct radio. |
| The radio has no voice codec | FM operates. Report the problem with **Report**. |

Each screen of the site has **Is there a problem?** and a **Report** button. The button saves a file on your
computer. The site sends nothing. Give the file in a Crucible issue. Refer to [Support](support.md).

## Return to RadioFoundry

Crucible keeps some settings that RadioFoundry does not have. Examples are Digital AGC, the NXDN radio default and
**Mic input**. Do a factory reset after you install RadioFoundry again.

1. Install RadioFoundry with the [RadioFoundry install page](https://radiofoundry.org/flash/index.html).
2. On the radio, open **Settings > Advanced > Factory reset**.
3. Select **Yes, reset**.

The reset keeps your channels, the calibration and the AES counter. It sets the other settings to their default
values.
<!-- spec: docs/crucible/adr/003-digital-agc.md -->
<!-- spec: docs/crucible/adr/004-nxdn-radio-default.md -->
