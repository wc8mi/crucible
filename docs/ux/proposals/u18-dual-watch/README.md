<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
<!-- Copyright (c) 2026 David Behnke -->

# Proposal: the active dual watch pane in every mode (u18)

For review only. Delete this folder before the work merges into `release/0.4.0`.

When a pane receives or transmits, it takes the screen, and the other pane shrinks to a dimmed strip. Today only a
played DMR or P25 call with a caller ID does this. Each sheet below shows the current screen on top and the
proposal under it, rendered by the UI simulator from this branch.

| Case | Large line | Second line | Small line |
|---|---|---|---|
| DMR, P25 | callsign | name | ID, TG (as now) |
| NXDN | ID | TG or private | mode |
| YSF | callsign | DG-ID | mode |
| M17 | callsign | | mode and channel |
| FM | "FM signal" | the frequency (channel only; the VFO shows it in the header) | mode and tone |
| Transmitting | "TALKING" (red) | target | mode and slot |
| Both receive | the pane whose audio plays expands; the other keeps its RX pill | | |

## 240x320

![240x320](240x320.png)

## 160x128

![160x128](160x128.png)

## 128x64

![128x64](128x64.png)

## Open points

- 240x320 leaves the lower half of the active pane empty. u13 (the whole ID record) fills it with the name and
  location.
- On 128x64, the expanded pane uses the small font only. The two equal panes used a larger name font.
- The TX timer ("TALKING on A 0:01") isn't in the expanded pane yet.
- The prototype's NXDN, YSF and M17 lines are plain English and need `TR()` keys before the merge.
