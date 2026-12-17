<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
<!-- Copyright (c) 2026 David Behnke -->

# 0.16.0 upstream sync record (u229 / u231)

This page records the RadioFoundry upstream sync integrated into Crucible 0.16.0 for Regula cards **u229** (*Integrate
the next RadioFoundry sync and retest field receive*) and **u231** (*Bring in RadioFoundry #1747 for MD-UV390 Plus 10 W
P25 receive*).

| Source | Commit |
| --- | --- |
| Crucible base (`origin/releases/0.16`) | [`c31f8d1b9`](https://github.com/wc8mi/crucible/commit/c31f8d1b996e9587a7f8bc386bd3e0e24c592650) |
| Previous upstream merge-base | [`ba9c6bf74`](https://github.com/RadioFoundry/RadioFoundry/commit/ba9c6bf74866d1dc58a9444c96e2ab4741cbebec) |
| Pinned RadioFoundry `upstream/main` | [`cdd096bf8`](https://github.com/RadioFoundry/RadioFoundry/commit/cdd096bf8ba685499cf5c94b02252f609cb06c2d) (34 commits) |

## Included upstream changes

All 34 commits on `ba9c6bf74..cdd096bf8` are merged cleanly with a single non-fast-forward merge commit.

### RF, air interface, and receive fixes

| Upstream commit / PR | Summary | Crucible integration notes |
| --- | --- | --- |
| [`67bad9f58`](https://github.com/RadioFoundry/RadioFoundry/commit/67bad9f58) (#1747) | MD-UV390 Plus 10 W: P25 and NXDN received through the FM copy (**u231**) | Integrated into `drivers/modem/hrc_common/hrc6000_air.c` and `boards/uv380_family/radio_uvf.c` (`HRC6000_FM_COPY_SOFT_RX`, `hrc6000_air_fm_copy_rx_cap` = 5500 Hz baseband tap for P25/NXDN/YSF/M17/D-STAR). Preserved Crucible's 10 W / MD-9600 TX deviation scaling (`tx_dev_scale_q8`), bounded FM-copy drain loop, and UV380 family wiring. |
| [`2f1d9a321`](https://github.com/RadioFoundry/RadioFoundry/commit/2f1d9a321) (#1907) | HR_C6000 air: no soft modem while TX is queued | Stops soft-modem RX processing during queued TX on HR_C6000 so TX timing stays clean. |
| [`eab2c0213`](https://github.com/RadioFoundry/RadioFoundry/commit/eab2c0213) (#1911) | HR_C7000 air: chip's `tx_pre_on` while transmitting | Keeps the HR_C7000 transmitter pre-on gate consistent across air-interface transmit. |
| [`ea41712e1`](https://github.com/RadioFoundry/RadioFoundry/commit/ea41712e1) (#1059) | Soft modem: CTCSS and DCS removal for YSF | Integrated adaptive CTCSS/DCS/equalizer updates into `core/air/air_softmodem.c` and `tests/host/airSoftmodemTest.c` while keeping Crucible's M17 and D-STAR soft-modem paths. |
| [`7cdaf075c`](https://github.com/RadioFoundry/RadioFoundry/commit/7cdaf075c) (#1958) | DM-32UV: FD6818 AFC off in FM receive | Applied in `drivers/rf/fd6818/fd6818.c` for set-up A FM receive. |
| [`0a3e13537`](https://github.com/RadioFoundry/RadioFoundry/commit/0a3e13537) (#1879) | FD6818: receive ranges to the measured lock edges | Integrated `CONFIG_SYNTH_LOCK` (`BOARD_SYNTH_LOCK`, `rx_unlocked` view key) and measured lock edges on DM-32UV / DM-36 / DM-1801 Pro. |
| [`1994193ad`](https://github.com/RadioFoundry/RadioFoundry/commit/1994193ad) (#1852) | FD6818: receive range, gain and squelch per band | Integrated `fd6818_variant_t.rx_band` gain/noise tables while preserving Crucible's `BOARD_FD6818_FM_SQL_RSSI` FM squelch hook on DM-32UV. |
| [`2241d78d4`](https://github.com/RadioFoundry/RadioFoundry/commit/2241d78d4) (#607) | DM-36: bring-up | Integrated DM-36 board/memory/band bring-up updates and seed test records while preserving Crucible's `dm36` build config. |
| [`dafda2248`](https://github.com/RadioFoundry/RadioFoundry/commit/dafda2248) (#1432) | Battery saver: a channel with an RX tone opens again | Prevents battery-save sleep from masking a sub-audio tone open. |
| [`b8fbab803`](https://github.com/RadioFoundry/RadioFoundry/commit/b8fbab803) (#1609) | Scan: leaving a stop ends its DMR reply window | Preserved Crucible's zone-priority look behavior while taking the upstream reply-window clear. |

### DMR, SCT3258, P25, YSF, and core updates

| Upstream commit / PR | Summary | Crucible integration notes |
| --- | --- | --- |
| [`cdd096bf8`](https://github.com/RadioFoundry/RadioFoundry/commit/cdd096bf8) (#1960) | P25: a blocked system blocks only itself | Prevents one blocked trunking system from blocking unrelated systems. |
| [`31d6bc768`](https://github.com/RadioFoundry/RadioFoundry/commit/31d6bc768) (#1930) | SCT DMR: rejoin a call after a slot change | Integrated in `drivers/modem/sct/sct_dmr.c` and `tests/hil/test_dmr_outbound_voice.py`. |
| [`fb744e4be`](https://github.com/RadioFoundry/RadioFoundry/commit/fb744e4be) (#1909) | SCT: end a stream fault when the stream closes | Clears stream fault state cleanly on stream close. |
| [`e70d97b84`](https://github.com/RadioFoundry/RadioFoundry/commit/e70d97b84) (#1875) | SCT: restart a stalled PCM stream sooner | Reduces recovery latency after an SCT PCM stall. |
| [`202b11c6b`](https://github.com/RadioFoundry/RadioFoundry/commit/202b11c6b) (#1745) | SCT DMR: keep received frames in step after a PI header | Keeps frame alignment intact through encrypted PI headers. |
| [`25de2cbb5`](https://github.com/RadioFoundry/RadioFoundry/commit/25de2cbb5) (#1750) | DMR AES and privacy RX: keep each frame's channel errors | Preserves per-frame error counts through privacy/AES decryption. |
| [`2eab66fd0`](https://github.com/RadioFoundry/RadioFoundry/commit/2eab66fd0) (#1785) | HRC DMR: late entry after a change or past A | Improves late-entry acquisition after burst/slot changes on HR_C6000 / HR_C7000. |
| [`b765ee032`](https://github.com/RadioFoundry/RadioFoundry/commit/b765ee032) (#1831) | DMR: a one-shot call keeps the TG heard | Keeps the heard talkgroup on one-shot call reply; added `DL_OP_DMR_FOCUS` at Crucible op 121. |
| [`858fac92b`](https://github.com/RadioFoundry/RadioFoundry/commit/858fac92b) (#1798) | Roaming: a discovery visit's survey level with a long beacon | Fixes survey RSSI capture on long beacons. |
| [`96232b728`](https://github.com/RadioFoundry/RadioFoundry/commit/96232b728) (#1358) | YSF: DN and VW voice, DG-IDs, Rooms, positions | Took shared `core/imbe/imbeVoice.{c,h}` rename, `core/fec/imbe_frame.{c,h}`, D578UV/SCT YSF TX path, and shared air-voice fixes while preserving Crucible's ADR 005 YSF DN/VW/VD1 + deviation, WIRES-X room UI (`ui_rooms.c`), and u240/u201/u122 behavior. |
| [`d8007e8c3`](https://github.com/RadioFoundry/RadioFoundry/commit/d8007e8c3) (#974) | Signaling tones: FM start tone on the speaker on HR_C7000 radios | Integrated `CAP_BEEP_NOT_IN_FM_TX` and `fm_start_before_key`. |
| [`23ab8aaf2`](https://github.com/RadioFoundry/RadioFoundry/commit/23ab8aaf2) (#1789) | UI: one scratch zone and channel record | Reduces static RAM usage in `core/ui/`. |
| [`dc2b52340`](https://github.com/RadioFoundry/RadioFoundry/commit/dc2b52340) (#1790) | CPS: refuse a request whose header is cut short | Hardens CPS header length validation. |
| [`dd35ee19e`](https://github.com/RadioFoundry/RadioFoundry/commit/dd35ee19e) (#1786) | NAND ID range: a claim for foreign data | Integrated `storage.range_foreign` and flasher claim support. |
| [`e23496fd8`](https://github.com/RadioFoundry/RadioFoundry/commit/e23496fd8) (#1800) | Codeplug: a hang time too long for its field is the longest time | Clamps oversized hang times cleanly. |
| [`96c6ba2be`](https://github.com/RadioFoundry/RadioFoundry/commit/96c6ba2be) (#1772) | Codeplug Editor: preserve airband AM channels on CHIRP CSV import/export | Merged alongside Crucible's CHIRP append/replace and row-numbered notes. |
| [`c392c9f7e`](https://github.com/RadioFoundry/RadioFoundry/commit/c392c9f7e) (#1830) | MD-9600: VHF low levels on a low row | Integrated ramp floor clamping while preserving Crucible's 5-level `-L/L/M/H/H+` `power_bytes` mapping. |

### Build system, tooling, and documentation

| Upstream commit / PR | Summary | Crucible integration notes |
| --- | --- | --- |
| [`59fa5a156`](https://github.com/RadioFoundry/RadioFoundry/commit/59fa5a156) (#1882) | Build: fold switches from #935 | Retired `VFO_FM`, `VFO_DMR`, `VOLUME_BAR`, `CH_SCAN_SKIP`, `TX_PERMIT`, `SCAN_NUISANCE`, `DMR_ENCRYPTION`, `DMR_VOICE_PROMPTS`, and consolidated `BENCH_DIAG`; updated `config/crucible.mk`, `site/crucible/docs/`, and HIL tests accordingly. Kept Crucible-specific switches (`TX_MIC_LIMITER`, `TX_AGC2`, `TX_DEESS`, `RX_AGC`, `M17`, `DSTAR`, `VOICE_PROMPTS`, `MDC1200`, `YSF_VW`, `YSF_POSITION`, etc.). |
| [`3059a85df`](https://github.com/RadioFoundry/RadioFoundry/commit/3059a85df) (#1878) | Build: move every firmware build to GCC 15 | Updated CI action and build flags; verified zero warnings on local ARM GCC 13.3 and C-SKY Docker toolchains. |
| [`dd4233230`](https://github.com/RadioFoundry/RadioFoundry/commit/dd4233230) (#1581), [`b67aaf6d9`](https://github.com/RadioFoundry/RadioFoundry/commit/b67aaf6d9) (#1395) | C-SKY macOS build flags and multi-arch Docker image | Taken as-is. |
| [`56d289b5f`](https://github.com/RadioFoundry/RadioFoundry/commit/56d289b5f) (#1913), [`8f7eabccc`](https://github.com/RadioFoundry/RadioFoundry/commit/8f7eabccc) (#1803), [`f1f677586`](https://github.com/RadioFoundry/RadioFoundry/commit/f1f677586) (#1812) | Status text phrases, sdrmon numpy skip, TLE site test date pin | Taken cleanly. |

## Preserved downstream Crucible changes

The following Crucible downstream work on `releases/0.16` was explicitly verified and retained through the merge:

- **u235 / u239 / u237 / u238 / u241 / u240 / u206**: WIRES-X room workflow and UI (`ui_rooms.c`), YSF voice mode / deviation / position controls, digital AGC + `TX_AGC2` + `TX_DEESS`, `RX_AGC`, `MIC_TEST`, `VOICE_PROMPTS`, `MDC1200`, `M17`, `DSTAR`, `SATELLITE_TLE`, `CLOCK`, `HOME_KEYS`, `SIGNAL_METER`, `RSSI_GRAPH`, `BATTERY_GRAPH`, `TX_POWER_MENU`, `PA_TUNE`, and `PA_LEVEL_GUIDE`.
- **HR_C6000 10 W / MD-9600 TX deviation scaling (`tx_dev_scale_q8`)** and **bounded FM-copy drain loop** in `drivers/modem/hrc_common/hrc6000_air.c`.
- **P25 `mfid > 0x01` LC guard** in `core/p25/p25_unit.c`.
- **DM-32UV FM squelch** (`BOARD_FD6818_FM_SQL_RSSI`) alongside upstream's per-band FD6818 gain/noise curves.
- **MD-9600 5-level power table** (`-L/L/M/H/H+`, `power_bytes = {1, 5, 6, 8, 10}`).
- **Crucible debug link protocol numbering**: view sections 0–52 (`DL_VIEW_VERSION = 8`), `DL_CMD_PATUNE = 0x29`, `DL_CMD_LINK_HOLD = 0x2A`, Crucible radio ops starting at 120 (`DL_OP_VOICE_SAY = 120`, `DL_OP_DMR_FOCUS = 121`).

## Deferred and pre-existing base items

- No commits in `ba9c6bf74..cdd096bf8` were deferred.
- Two pre-existing `origin/releases/0.16` (`c31f8d1b9`) issues are tracked in separate PRs and intentionally not worked around here:
  1. `d578uv` static RAM headroom from `ui_rooms.c` BSS (`ui_rooms.c` left untouched): upstream `#1789` (shared UI scratch record) saved **~1,080 B** of RAM vs `releases/0.16` (~1,016 B overflow), bringing `d578uv` back inside RAM at **97,984 / 98,032 B (99.95%, 48 B free)** after bumping `RADIO_TASK_STACK` by +4 words (`700` → `704`, `configTOTAL_HEAP_SIZE` +16 B) to cover the +8 B upstream radio-task chain growth (`stack-check` passes, least free: `usb` 8 B). Net delta vs `releases/0.16`: **~1,064 B saved**.
  2. `BATTERY_GRAPH` description row in `docs/feature-matrix.md` for the web site build check.

## Verified firmware builds and stack checks

All 8 Crucible boards (14 images: Normal on all 8, Hotspot on all 6 hotspot-capable boards) built with **zero warnings** and passed `make stack-check` with every shipped digital mode enabled (`FM`, `DMR`, `P25`, `NXDN`, `YSF`, `YSF_VW`, `M17` = `y`; `DSTAR` = `n`):

| Board | Variant | Flash | RAM | Stack check (least free) |
| --- | --- | --- | --- | --- |
| `mduv380` | Normal | 728,228 / 720 KB (98.77%) | 108,848 / 131,068 (83.05%) | PASS (`fifo` 48 B) |
| `mduv380` | Hotspot | 541,520 / 720 KB (73.45%) | 90,456 / 131,068 (69.01%) | PASS (`fifo` 40 B) |
| `dm1701` | Normal | 726,980 / 720 KB (98.60%) | 108,168 / 131,068 (82.53%) | PASS (`fifo` 48 B) |
| `dm1701` | Hotspot | 540,292 / 720 KB (73.28%) | 89,776 / 131,068 (68.50%) | PASS (`fifo` 40 B) |
| `md9600` | Normal | 736,588 / 720 KB (99.91%) | 103,192 / 131,068 (78.73%) | PASS (`fifo` 48 B) |
| `md9600` | Hotspot | 554,772 / 720 KB (75.25%) | 85,312 / 131,068 (65.09%) | PASS (`fifo` 48 B) |
| `d578uva` | Normal | 696,444 / 1,000 KB (68.01%) | 127,944 / 130,800 (97.82%) | PASS (`input` 8 B) |
| `d578uv` | Normal | 540,572 / 1,000 KB (52.79%) | 97,984 / 98,032 (99.95%) | PASS (`usb` 8 B) |
| `db25d` | Normal | 770,924 / 876 KB (85.94%) | 175,184 / 216,576 (80.89%) | PASS (`ui` 192 B) |
| `db25d` | Hotspot | 541,032 / 876 KB (60.31%) | 148,200 / 216,576 (68.43%) | PASS (`prvIdleTask` 192 B) |
| `dm32` | Normal | 810,596 / 880 KB (89.95%) | 183,400 / 211,456 (86.73%) | PASS (`prvIdleTask` 192 B) |
| `dm32` | Hotspot | 593,088 / 880 KB (65.82%) | 163,280 / 211,456 (77.22%) | PASS (`prvIdleTask` 192 B) |
| `dm36` | Normal | 800,152 / 880 KB (88.80%) | 185,896 / 211,456 (87.91%) | PASS (`prvIdleTask` 192 B) |
| `dm36` | Hotspot | 585,152 / 880 KB (64.94%) | 165,832 / 211,456 (78.42%) | PASS (`prvIdleTask` 192 B) |

## Hardware bench receive test plan (for Dave)

No hardware or connected radios were accessed during integration. Before closing **u229** and **u231**, run the
following on-radio checks against a known `releases/0.16` baseline image and the synced candidate image.

### 1. MD-UV390 Plus 10 W P25 and NXDN receive (u231, #1747)

- **Radios**: MD-UV390 Plus 10 W (`mduv380` with 10 W hardware option / PA config) vs reference MD-UV380/390 5 W and DM-1701.
- **Check 1 — Sustained P25 conventional receive**:
  - Run `pytest tests/hil/test_p25.py -v -rs` (with `--allow-rf` only when the bench SDR transmitter is enabled) and a sustained 60+ second local P25 voice call on VHF and UHF.
  - Record `p25.rx_calls`, `p25.voice`, `p25.voice_bad`, `p25.lc_fail`, `airp.halves`, `airp.overruns`, `airp.copy_restarts`, and `airp.rx_work_us / airp.rx_span_us` from the `p25` and `air` debug link views.
  - Pass criteria: clean audio, no sustained dropouts or FM-copy stalls (`airp.copy_restarts == 0`, `airp.overruns == 0`), frame-error rate comparable to MD-UV380 5 W and DM-1701.
- **Check 2 — NXDN 4800 and 9600 receive**:
  - Repeat a 30+ second receive test on NXDN 4800 and NXDN 9600 (`nxdn` + `air` views) and verify clean audio and zero FM-copy restarts.
- **Check 3 — Transmit smoke**:
  - Key brief P25 and NXDN transmissions into a dummy load / SDR bench to verify `#1907` (no soft-modem RX while TX is queued) and Crucible's `tx_dev_scale_q8` deviation scaling remain clean.

### 2. Field receive retest and busy-handoff / side-key checks (u229)

- **Radios**: One HR_C6000 handheld (MD-UV390 Plus 10 W or DM-1701), one HR_C7000 handheld (DM-32UV or DM-36), and one mobile (MD-9600 or AT-D578UV).
- **Check 1 — Busy-channel handoff (u225)**:
  - Monitor an active FM, DMR, P25, and YSF channel; switch channels, enter/exit scan, and toggle dual watch while a carrier or call is active. Confirm audio closes cleanly on tune (no noise burst), the new channel acquires immediately, and the DMR reply window clears when leaving a scan stop (`#1609`).
- **Check 2 — Side keys during active receive (u226)**:
  - Press and hold SK1 / SK2 (Monitor, Monitor hold, Scan, Power, Talk target) during active FM/DMR/P25 receive. Confirm expected action with no stuck squelch, lost audio route, or missed release.
- **Check 3 — Battery saver with RX sub-audio tone (`#1432`)**:
  - Enable battery saver on an FM channel with a CTCSS/DCS RX tone; send repeated short carriers after idle sleep and confirm the squelch opens reliably every time.

### 3. HR_C7000 baseline vs candidate comparison (DM-32UV, DM-36, DB25-D PRO)

- **Radios**: DM-32UV, DM-36, DB25-D PRO.
- **Check 1 — P25 receive baseline vs candidate**:
  - Run `tests/hil/test_p25.py` on both the pre-sync `releases/0.16` build and this sync candidate; compare `p25.voice`, `p25.voice_bad`, `p25.voice_bits`, and `airp.copy_restarts`.
- **Check 2 — FD6818 FM receive, AFC off (`#1958`), per-band gain/squelch (`#1852`), and synth lock (`#1879`)**:
  - On DM-32UV and DM-36, verify FM squelch levels 1, 5, and 9 on VHF (2 m + NOAA) and UHF (70 cm) with weak and strong signals; confirm no false opens on idle channels and clean audio without AFC drift.
  - Tune near extended-receive band edges (with RX past bands enabled) and verify `rx_unlocked` in the `core` view flags unlock cleanly without locking up the radio.
- **Check 3 — HR_C7000 FM start tone (`#974`) and air TX (`#1911`)**:
  - Verify FM start tone plays cleanly on speaker before keying and P25/NXDN/YSF TX keys and releases cleanly.
