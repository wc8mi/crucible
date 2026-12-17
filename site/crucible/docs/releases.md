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

## Full releases and test releases

The Crucible site selects the newest full release for your radio. A test release has fewer tests than a full
release. When there is a test release, the site shows it when you select **Show test releases**. When a radio has no
full release, the site shows all test releases for that radio.

A shareable update link can name a version: `update.html?version=v0.16.1` (see [Update](update.md#a-version-link)).
That visit shows test releases and selects the named version when your radio has an image for it.

`v0.3.0` is the first full release. The site does not offer the test releases from before `v0.3.0`. There is no
`v0.2.0`.
YSF is not complete, but the parts of YSF that operate are in each full release.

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
