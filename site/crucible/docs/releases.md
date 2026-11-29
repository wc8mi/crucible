<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
<!-- Copyright (c) 2026 David Behnke -->
---
title: Releases and versions
group: Start
order: 20
requires: none
summary: Where the releases are, what a version number tells you and what changed.
---
Each Crucible release is on the [releases page]({{project.repo}}/releases). The Crucible site offers the same
releases. The newest release is {{latest}}.

## Version numbers

A version has three numbers, for example `v1.4.2`. The first number is the major version. The second number is the
minor version. The third number is the patch.

| Change | What it tells you |
|---|---|
| Patch | Fixes only. |
| Minor | New features. Before version 1, a minor version can also change settings or channel files. |
| Major | A change that can break your settings or channel files. |

The release notes tell you if a version changes your settings.

## Test releases

A test release has fewer tests than a full release. The Crucible site shows test releases when you select **Show
test releases**. When a radio has no full release, the site shows all test releases for that radio.

YSF is not complete. Thus each release is a test release until a release is stable.

## What is in a release

Each release has one ZIP file and a `.zip.sha256` file. The ZIP file contains these items:

- An image and a manifest for each radio.
- `SHA256SUMS`, the checksum of each file.
- `build.json`, the source of the build.
- The license files and the credits.

The ZIP file does not contain a voice codec. To examine the files after a download, use this command in the folder
of the ZIP file:

```
shasum -a 256 -c SHA256SUMS
```

## The version on the radio

The radio shows its version in two places:

- The last line of the start screen.
- **Settings > Advanced > About**, on the **Release** line.

A build between two releases shows its commit in place of a version.

## Features that changed

This list shows the features that a Crucible radio got or lost since the last releases. It comes from the
manifests of the releases.

{{switch-changes}}

The [changelog](../../../docs/kf8sfork/CHANGELOG.md) tells you all the changes of each release.
