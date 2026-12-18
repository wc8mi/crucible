<!-- SPDX-License-Identifier: MIT AND GPL-3.0-or-later -->
<!-- Copyright (c) 2026 The RadioFoundry Authors -->
<!-- Copyright (c) 2026 RadioFoundry Theme Pack contributors -->
<!-- Copyright (c) 2026 David Behnke -->

# Theme packs

A theme pack adds up to 10 color themes to the four built-in ones. A pack is data only: names and colors. The site's
Theme editor makes, loads and saves packs. `CONFIG_THEME_PACKS` needs `CONFIG_UI_COLOR` and `CONFIG_CPS_FAST`; which
radios have it is in the [feature matrix](../feature-matrix.md).

The source and binary formats are those of RadioFoundry pull request #1221, so a pack made there loads here.

## 1. Colors

18 colors, always in this order (`ui_colors_t`, [ui.md](ui.md)):

`bg`, `fg`, `dim`, `line`, `tx`, `rx`, `warn`, `idle`, `pill_fg`, `pill_dark_fg`, `focus`, `hint_bg`, `priv`,
`idle_fg`, `focus_fg`, `chnum`, `strip_bg`, `strip_warn`.

## 2. Source format (JSON)

```json
{
  "format": "rfoundry-theme-pack",
  "version": 1,
  "themes": [ { "name": "My theme", "colors": { "bg": "#000000", "...": "#FFFFFF" } } ]
}
```

A theme has `name` and `colors` only, and `colors` has exactly the 18 keys as `#RRGGBB`. A name is 1 to 23 UTF-8
bytes without control characters. The editor refuses two names that differ only in case. Files the editor saves keep
the `_spdx` and `_copyright` keys of the format's authors.

## 3. Binary format

Little-endian. A header of 20 bytes, then one entry of 60 bytes for each theme.

| Offset | Size | Header |
|---|---|---|
| 0 | 4 | `RFTP` |
| 4 | 2 | version, 1 |
| 6 | 2 | header size, 20 |
| 8 | 4 | payload length, count x 60 |
| 12 | 2 | count, 1 to 10 |
| 14 | 2 | 0 |
| 16 | 4 | CRC-32 of the payload |

| Offset | Size | Entry |
|---|---|---|
| 0 | 1 | name length, 1 to 23 |
| 1 | 23 | UTF-8 name, the rest 0 |
| 24 | 36 | 18 colors, RGB565, in the order of section 1 |

The radio accepts a pack only when every field is as above, the names are valid UTF-8 and the CRC-32 matches
(`core/ui/theme_pack.c`).

## 4. Storage

One 4 KB sector, `hal_flash_map_t.theme_addr` and `theme_size`, both 0 without the switch. `storage_theme_size` gives
the size only when the sector is inside the chip and clear of every other area. The pack starts the sector and 0xFF
fills the rest. A board's address is on its hardware page. A board never puts the sector on its calibration or power
tuning records, and `tools/boards.py check` refuses areas that overlap.

## 5. Transfer

The [fast codeplug protocol](cps-fast.md) serves the sector as area 2: one block at offset 0, direct mode only, so no
address comes from the host. A debug link build lists `THEME_PACK` in `features=`.

- SUMS and READ read the area back.
- A blank block removes the pack.
- Any other block must be a good pack. The radio checks the whole block before it erases the sector, and refuses a
  bad one (reason 11). The stored pack stays.
- A pack is replaced as a whole. A power cut during the write leaves no good pack, and the radio shows its built-in
  themes.

## 6. On the radio

`Settings > Display > Theme` lists the built-in themes, then the themes of the pack by name. The radio reads the pack
at start-up and again after each write.

- IDs 4 to 13 are the pack's entries 0 to 9. The setting stores the entry, not the name, so a replaced pack can put
  other colors under the same ID.
- The choice stays stored while the pack is missing or damaged, and the radio shows the Dark theme. A good pack with
  that entry brings the choice back.
- With the highlight color at Default, a pack theme uses its own 18 colors. Another highlight color replaces
  `focus`, `focus_fg`, `chnum` and the strip colors, as it does for the built-in themes. On a pack with a light
  background, `chnum` takes `fg`, as on the Light theme.
- The Home screen's detail colors, the mode chip, the caller color and the menu's icon tints use `fg` with a pack
  theme.
- The boot screen's brand mark and the GPS constellation colors are not theme colors.
- A 16-color display draws at most 16 colors on one screen. A screen that needs more uses the nearest color.

The settings record keeps the pack entry in bits 4 to 7 of `scan_last_caller` ([settings-store.md](settings-store.md)).

## 7. The editor

The site's Theme editor (`tools/themes/`) keeps its work in the browser. Import, export and the preview work without a
radio. A save to the radio asks for confirmation first. Leaving the page with unsaved edits asks the browser to warn.
The preview lets the user pick a color-screen radio from `data/radios.json` and draws that radio's gallery class
(`hardware.gallery`) at its real layout. A radio with `THEME_PACKS` in `unsupported`, `not_written` or `default_off` is
still listed for layout preview, labeled as preview only (it cannot load or save packs). Monochrome radios are not
offered. `make -C tests/host theme-preview` renders, for each color display class and each screen, a mask of the two
theme colors behind each pixel, into `site/static/img/theme-preview/<gallery>/`. Run it after a UI change that touches
those screens.
