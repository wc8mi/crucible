<!-- SPDX-License-Identifier: MIT AND GPL-3.0-or-later -->
<!-- Copyright (c) 2026 RadioFoundry Theme Pack contributors -->
<!-- Copyright (c) 2026 David Behnke -->

# Theme packs

A theme pack gives your radio up to 10 color themes of your own, in addition to the built-in themes. A radio that can
use theme packs says so in the [feature matrix](../feature-matrix.md).

## Make and install themes

1. Open the Theme editor on the site, under Tools, in Chrome or Edge.
2. Select **Add theme**, then change the colors. Under **Here is what it looks like on**, pick a color-screen radio to
   preview at that radio's layout. You can also open a theme file from your computer, including a pack made for
   RadioFoundry.
3. Connect the radio with its USB cable, then select **Save to radio over USB**. Confirm when the page asks, then wait
   until it says the themes are saved.
4. On the radio, open **Settings > Display > Theme** and choose your theme.

Saving replaces every theme of the pack on the radio. To change the themes that are already there, select **Load from
radio** first. To remove them, select **Remove themes from radio**. Leaving the editor with edits you have not saved
or exported asks the browser to warn you.

## Files

**Export JSON** saves your themes as a text file, and **Export .rftheme** saves the same themes in the radio's own
format. **Open a theme file** reads both, including theme packs made for RadioFoundry. Import, export and the preview
work without a radio connected.

## If something goes wrong

The radio replaces the stored pack at the end of a save. If the radio loses power at that moment, the radio has no
theme pack and shows the Dark theme. Save the themes again. Your choice of theme is kept, so it returns with the pack.

If you cannot read the screen with a theme, open **Settings > Display > Theme** and choose a built-in theme, or load
another pack from the site.
