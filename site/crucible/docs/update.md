<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
<!-- Copyright (c) 2026 David Behnke -->
---
title: Install and update
group: Start
order: 10
requires: none
summary: Install Crucible on a radio with the manufacturer's firmware, or update a radio to a new version.
---
The Crucible site has two doors on its front page:

- **Install** puts Crucible on a radio that has the manufacturer's firmware.
- **Update** puts a new Crucible version on a radio that has RadioFoundry or Crucible.

You can also install RadioFoundry first and then update to Crucible.
<!-- spec: docs/crucible/adr/001-installer-two-paths.md -->

## Before you start

You must have these items:

- A computer with Windows, macOS or Linux. A phone or a tablet cannot do the install or the update.
- Google Chrome or Microsoft Edge. Safari and Firefox cannot connect to the radio.
- The programming cable of the radio.
- A radio with a charged battery, or with a power supply.

The site shows its terms one time on each computer. Read them and accept them before you start.

## Install Crucible

The installer goes one step at a time. Each step shows **Step** and its number. The steps are different for each
radio.

1. Open the [Crucible site](../index.html) and click **Install**.
2. In **Radio**, select your radio.
3. In **Version**, select a version. Read the caution for your radio, if the step shows one.
4. In **Things you need**, get each item. One item is the firmware file of the manufacturer.
5. In **If a problem occurs**, read the problems and their repairs. Learn the steps for update mode.
6. In **Save your channels**, save your channels with the CPS of the manufacturer.
7. Do the steps on the radio that the installer shows.
8. In **Install**, wait for the message that the install is complete. Do not disconnect the cable.
9. In **Check**, make sure that the radio starts with Crucible.

Most CPS programs operate only on Windows. Without a channel file, you cannot restore your channels.

### The voice codec

The Crucible images do not contain the AMBE voice codec. The installer gets the codec from the firmware file of the
manufacturer, on your computer. On {{boards/db25d}} and {{boards/dm32}}, the installer usually reads the codec from
the radio and asks for the file only if it cannot. The file does not leave your computer.

Without the codec, FM operates but DMR voice does not. Do the install again with the firmware file.

### If the install stops

Click **Troubleshooting** under the error. Put the radio in update mode, then do the install again. The installer
does not change the update mode of the radio, so an install that stopped can start again. The steps for update mode
are on the [Radios](radios.md) page.

### Return to the manufacturer's firmware

- {{boards/dm1701}}, {{boards/mduv380}} and {{boards/md9600}}: put the radio in update mode. Then write the
  firmware file with the update tool of the manufacturer.
- {{boards/db25d}} and {{boards/dm32}}: keep the backup that the installer makes. **Troubleshooting** writes it back
  to the radio.

Then write your channel file with the CPS.

## Update Crucible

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

### What the update keeps

The update keeps your channels, settings, calibration and the voice codec. The Crucible images do not contain a voice
codec. The site does not change the codec that is in the radio.

### An older version

You can select a version that is older than the version on the radio. The site then shows a caution. Make a backup
first. Then select **I have a backup and I accept the risk**. An older version can read your settings in a different
way.

### If the update stops

The site shows a message that starts with **STOP**. Read the message and do the step it gives.

| Message | What to do |
|---|---|
| The radio does not have RadioFoundry or Crucible | Click **Install** on the front page, not **Update**. |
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
