<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 David Behnke -->
---
date: 2026-11-28
title: Install Crucible on a radio with the manufacturer's firmware
---
The Install door is back. It installs Crucible on a radio that still has the manufacturer's firmware, on every Crucible
radio: the {{boards/dm1701}}, the {{boards/mduv380}}, the {{boards/md9600}}, the {{boards/dm32}} and the
{{boards/db25d}}.

The installer goes one step at a time. It lists the items you need and tells you what to do if a problem occurs. It
asks you to save your channels with the CPS and shows the keys that put your radio in update mode. The installer keeps
the update mode of the radio, so you can do a stopped install again.

The voice codec comes from the manufacturer's firmware file on your computer, or the installer reads it from the
radio. The file does not leave your computer.

You can still install RadioFoundry from [radiofoundry.org](https://radiofoundry.org/flash/index.html) first and then
update to Crucible here. Crucible's features are opinionated and some are not tested.
