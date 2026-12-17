<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
<!-- Copyright (c) 2026 David Behnke -->

# 0.16.0 upstream sync record (u229 / u231 / u242)

This page records the RadioFoundry upstream sync integrated into Crucible 0.16.0 for Regula cards **u229** (*Integrate
the next RadioFoundry sync and retest field receive*), **u231** (*Bring in RadioFoundry #1747 for MD-UV390 Plus 10 W
P25 receive*), and **u242** (*DM32: buzz on FM receive with a PL tone*, RadioFoundry #1958).

| Source | Commit |
| --- | --- |
| Crucible base (first sync onto `releases/0.16`) | [`c31f8d1b9`](https://github.com/wc8mi/crucible/commit/c31f8d1b996e9587a7f8bc386bd3e0e24c592650) |
| Merged `origin/releases/0.16` (PRs #533 / #534 / #535) | [`4d259dc7e`](https://github.com/wc8mi/crucible/commit/4d259dc7eb5d233c045f496b2ca991d071073844) |
| Merged `origin/releases/0.16` again (PR #537 editor LCD reset) | [`f604eb5d7`](https://github.com/wc8mi/crucible/commit/f604eb5d7a7d1cbd3737d521ac5ff25802b19742) |
| Previous upstream merge-base | [`ba9c6bf74`](https://github.com/RadioFoundry/RadioFoundry/commit/ba9c6bf74866d1dc58a9444c96e2ab4741cbebec) |
| Pinned RadioFoundry `upstream/main` | [`cdd096bf8`](https://github.com/RadioFoundry/RadioFoundry/commit/cdd096bf8ba685499cf5c94b02252f609cb06c2d) (34 commits) |

## Included upstream changes

All 34 commits on `ba9c6bf74..cdd096bf8` are merged with a single non-fast-forward merge commit, then merged onto
`4d259dc7e` so Crucible PRs #533 (u236 guided power cal), #534 (`BATTERY_GRAPH` feature-matrix row), and #535
(`d578uv` WIRES-X RAM) stay in the tree, and later merged onto `f604eb5d7` (PR #537).

### RF, air interface, and receive fixes

| Upstream commit / PR | Summary | Crucible integration notes |
| --- | --- | --- |
| [`67bad9f58`](https://github.com/RadioFoundry/RadioFoundry/commit/67bad9f58) (#1747) | MD-UV390 Plus 10 W: P25 and NXDN received through the FM copy (**u231**) | Integrated into `drivers/modem/hrc_common/hrc6000_air.c` (`copy_only` / `hrc6000_air_fit_tap(..., copy_only)`) and `boards/uv380_family/radio_uvf.c` (`air_rx_copy = true` under `RFOUNDRY_POWER_10W`, FM copy tap `uvf_copy = STM32_HRC_BASEBAND(3100u, ...)`). Preserved Crucible UV380-family wiring and the board's existing FM-copy ring drain. |
| [`2f1d9a321`](https://github.com/RadioFoundry/RadioFoundry/commit/2f1d9a321) (#1907) | HR_C6000 air: no soft modem while TX is queued | Stops soft-modem RX processing during queued TX on HR_C6000 so TX timing stays clean. |
| [`eab2c0213`](https://github.com/RadioFoundry/RadioFoundry/commit/eab2c0213) (#1911) | HR_C7000 air: chip's `tx_pre_on` while transmitting | Keeps the HR_C7000 transmitter pre-on gate consistent across air-interface transmit. |
| [`ea41712e1`](https://github.com/RadioFoundry/RadioFoundry/commit/ea41712e1) (#1059) | Soft modem: CTCSS and DCS removal for YSF | Integrated adaptive CTCSS/DCS/equalizer updates into `core/air/air_softmodem.c` and `tests/host/airSoftmodemTest.c` while keeping Crucible's M17 and D-STAR soft-modem paths. |
| [`7cdaf075c`](https://github.com/RadioFoundry/RadioFoundry/commit/7cdaf075c) (#1958) | DM-32UV: FD6818 AFC off in FM receive (**u242**) | Applied in `drivers/rf/fd6818/fd6818.c` for set-up A FM receive (`AFC_OFF` on reg `0x73`). Still present after the merge onto `4d259dc7e` (`git merge-base --is-ancestor 7cdaf075c HEAD`). Fixes the PL-tone buzz Regula **u242** tracks. |
| [`0a3e13537`](https://github.com/RadioFoundry/RadioFoundry/commit/0a3e13537) (#1879) | FD6818: receive ranges to the measured lock edges | Integrated `CONFIG_SYNTH_LOCK` (`BOARD_SYNTH_LOCK`, `rx_unlocked` view key) and measured lock edges on DM-32UV / DM-36 / DM-1801 Pro. |
| [`1994193ad`](https://github.com/RadioFoundry/RadioFoundry/commit/1994193ad) (#1852) | FD6818: receive range, gain and squelch per band | Integrated `fd6818_variant_t.rx_band` gain/noise tables while preserving Crucible's `BOARD_FD6818_FM_SQL_RSSI` FM squelch hook on DM-32UV. |
| [`2241d78d4`](https://github.com/RadioFoundry/RadioFoundry/commit/2241d78d4) (#607) | DM-36: bring-up | Took upstream board/memory/band bring-up updates and seed test records while preserving Crucible's `dm36` build config (see Deferred below for host/HIL pieces kept from Crucible). |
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
| [`96232b728`](https://github.com/RadioFoundry/RadioFoundry/commit/96232b728) (#1358) | YSF: DN and VW voice, DG-IDs, Rooms, positions | Took shared `core/imbe/imbeVoice.{c,h}` rename, `core/fec/imbe_frame.{c,h}`, D578UV/SCT YSF TX path, and shared air-voice fixes while **keeping** Crucible's ADR 005 YSF DN/VW/VD1 + deviation, WIRES-X room UI (`ui_rooms.c`), and u240/u201/u122 behavior (see Deferred). |
| [`d8007e8c3`](https://github.com/RadioFoundry/RadioFoundry/commit/d8007e8c3) (#974) | Signaling tones: FM start tone on the speaker on HR_C7000 radios | Integrated `CAP_BEEP_NOT_IN_FM_TX` and `fm_start_before_key`. |
| [`23ab8aaf2`](https://github.com/RadioFoundry/RadioFoundry/commit/23ab8aaf2) (#1789) | UI: one scratch zone and channel record | Reduces static RAM usage via shared `ui_tmp_zone` / `ui_tmp_ch` (`core/ui/ui_app.c`, `ui_nav.h`). |
| [`dc2b52340`](https://github.com/RadioFoundry/RadioFoundry/commit/dc2b52340) (#1790) | CPS: refuse a request whose header is cut short | Hardens CPS header length validation. |
| [`dd35ee19e`](https://github.com/RadioFoundry/RadioFoundry/commit/dd35ee19e) (#1786) | NAND ID range: a claim for foreign data | Integrated `storage.range_foreign` and flasher claim support. |
| [`e23496fd8`](https://github.com/RadioFoundry/RadioFoundry/commit/e23496fd8) (#1800) | Codeplug: a hang time too long for its field is the longest time | Clamps oversized hang times cleanly. |
| [`96c6ba2be`](https://github.com/RadioFoundry/RadioFoundry/commit/96c6ba2be) (#1772) | Codeplug Editor: preserve airband AM channels on CHIRP CSV import/export | Merged alongside Crucible's CHIRP append/replace and row-numbered notes. |
| [`c392c9f7e`](https://github.com/RadioFoundry/RadioFoundry/commit/c392c9f7e) (#1830) | MD-9600: VHF low levels on a low row | Integrated ramp floor clamping while preserving Crucible's 5-level `-L/L/M/H/H+` `power_bytes` mapping. |

### Build system, tooling, and documentation

| Upstream commit / PR | Summary | Crucible integration notes |
| --- | --- | --- |
| [`59fa5a156`](https://github.com/RadioFoundry/RadioFoundry/commit/59fa5a156) (#1882) | Build: fold switches from #935 | Retired `VFO_FM`, `VFO_DMR`, `VOLUME_BAR`, `CH_SCAN_SKIP`, `TX_PERMIT`, `SCAN_NUISANCE`, `DMR_ENCRYPTION`, `DMR_VOICE_PROMPTS`, and consolidated `BENCH_DIAG`; updated `config/crucible.mk`, `site/crucible/docs/`, and HIL tests accordingly. Kept Crucible-specific switches (`TX_MIC_LIMITER`, `TX_AGC2`, `TX_DEESS`, `RX_AGC`, `M17`, `DSTAR`, `VOICE_PROMPTS`, `MDC1200`, `YSF_VW`, `YSF_POSITION`, etc.). |
| [`3059a85df`](https://github.com/RadioFoundry/RadioFoundry/commit/3059a85df) (#1878) | Build: move every firmware build to GCC 15 | Updated CI action and build flags; verified under pinned **Arm GNU Toolchain 15.2.Rel1** and C-SKY GCC 15.2 Docker image. |
| [`dd4233230`](https://github.com/RadioFoundry/RadioFoundry/commit/dd4233230) (#1581), [`b67aaf6d9`](https://github.com/RadioFoundry/RadioFoundry/commit/b67aaf6d9) (#1395) | C-SKY macOS build flags and multi-arch Docker image | Taken as-is. |
| [`56d289b5f`](https://github.com/RadioFoundry/RadioFoundry/commit/56d289b5f) (#1913), [`8f7eabccc`](https://github.com/RadioFoundry/RadioFoundry/commit/8f7eabccc) (#1803), [`f1f677586`](https://github.com/RadioFoundry/RadioFoundry/commit/f1f677586) (#1812) | Status text phrases, sdrmon numpy skip, TLE site test date pin | Taken cleanly. |

## Preserved downstream Crucible changes

The following Crucible downstream work on `releases/0.16` was explicitly verified and retained through the merge:

- **u235 / u239 / u237 / u238 / u241 / u240 / u206**: WIRES-X room workflow and UI (`ui_rooms.c`), YSF voice mode / deviation / position controls, digital AGC + `TX_AGC2` + `TX_DEESS`, `RX_AGC`, `MIC_TEST`, `VOICE_PROMPTS`, `MDC1200`, `M17`, `DSTAR`, `SATELLITE_TLE`, `CLOCK`, `HOME_KEYS`, `SIGNAL_METER`, `RSSI_GRAPH`, `BATTERY_GRAPH`, `TX_POWER_MENU`, `PA_TUNE`, and `PA_LEVEL_GUIDE`.
- **MD-UV390 Plus 10 W FM-copy receive path** (`air_rx_copy` / `uvf_copy` 3100 Hz tap) and UV380-family wiring in `boards/uv380_family/radio_uvf.c`.
- **P25 `mfid > 0x01` LC guard** in `core/p25/p25_unit.c`.
- **DM-32UV FM squelch** (`BOARD_FD6818_FM_SQL_RSSI`) alongside upstream's per-band FD6818 gain/noise curves.
- **MD-9600 5-level power table** (`-L/L/M/H/H+`, `power_bytes = {1, 5, 6, 8, 10}`).
- **Crucible debug link protocol numbering**: view sections 0–52 (`DL_VIEW_VERSION = 8`), `DL_CMD_PATUNE = 0x29`, `DL_CMD_LINK_HOLD = 0x2A`, Crucible radio ops starting at 120 (`DL_OP_VOICE_SAY = 120`, `DL_OP_DMR_FOCUS = 121`).

## Deferred upstream pieces

These upstream pieces from `ba9c6bf74..cdd096bf8` were **not** taken wholesale; Crucible kept its own versions:

- **`#1358` YSF (Crucible-kept)**: `core/ysf/ysf_call.c`, `ysf_pos.{c,h}`, `ysf_wx.{c,h}`, `ysf_rx.c`, `ysf_vw.{c,h}`, `ysf_engine.{c,h}`, `ysf_frame.c`, `ysf_id.{c,h}`, `ysf_codeplug.{c,h}`, `ysf.h`, `core/radio/radio_ysf.{c,h}`, WIRES-X UI (`core/ui/ui_rooms.c`), YSF HIL/host tests, and `tools` YSF helpers / `ysftool` paths that differ from upstream. Shared air-voice / `imbeVoice` / D578 TX pieces from `#1358` were taken.
- **`#607` DM-36 bring-up (partial)**: Crucible kept its own `boards/dm36/` host tests (`receiveControlTest.c`, `preflashTest.c`), `volume.h`, `hil/test_dm36_mic_route.py`, and Crucible `board.toml` / `config.mk` / `freertos_board.h` choices where they diverge; upstream board/memory/band bring-up and stub id `7` (matching upstream) were taken.

## Other fixes landed with this sync review

- **`dm32` / `dm36` fm-minimal**: restored `#if CONFIG_DMR && CONFIG_AIR` around `.baseband` so `CONFIG_DMR=n` builds do not reference `dm32_copy` / `hrc_baseband`.
- **STM32F4 maximal flash**: `NET_WEBCTL` added to `MAXIMAL_SKIP` for every board except `md9600` (matches the release default; maximal was overflowing by ~3–4 KB after the sync).
- **Hotspot split duplex (ADR 013)**: upstream `#1358` set `CONFIG_HOTSPOT_SPLIT ?= n` on `dm1701` and `mduv380`, which also forced the Hotspot image off split duplex. Those `?= n` lines now apply only when `VARIANT` is not `hotspot`, so Normal stays lean while Hotspot restores `HOTSPOT_SPLIT=y` (as in published v0.15.9). DB25-D Hotspot keeps split duplex off (`BOARD_NOT_WRITTEN` / no continuous BS outbound).
- **Flash stubs**: rebuilt and re-embedded under Arm GNU Toolchain **15.2.Rel1** (`stub/f4stub.py --embed` for stm32f4, gd32f30x, at32f43x).
- **`tools/kf8s_build.py`**: STM32F4 `COPYING.NEWLIB` pin updated from Arm 13.3's Newlib commit to the **4.5.0.20241231** tarball Arm 15.2.Rel1 ships.
- **`boards/dm36/board.toml` `[flash.stub] id`**: kept at **7** (matches upstream `#607`; Crucible's previous `8` was only a tag for the stub's `CONFIG`).
- **`boards/d578uv/freertos_board.h`**: heap comment updated for `MODEM_TASK_STACK` 496→526 with YSF (+120 B stack, ~104 B less spare heap).

## Verified firmware builds and stack checks

Verification uses pinned **Arm GNU Toolchain 15.2.Rel1** (`arm-none-eabi-gcc 15.2.1 20251203`) and the C-SKY GCC 15.2 Docker image (`csky-elf-gcc 15.2.0`). Every shipped digital mode stays enabled in Normal builds (`FM`, `DMR`, `P25`, `NXDN`, `YSF`, `YSF_VW`, `M17` = `y`; `DSTAR` = `n`). Variants checked after the review fixes: **default**, **hotspot** (where the board has one), **fm-minimal**, **maximal**, and **stubs** (all three embedded stubs match). Host C suite, site JS (1636 pass / 0 fail), docs links, generic docs, protocol IDs, i18n, and REUSE lint all passed. No radio was accessed.

| Board / variant | FLASH | RAM | Stack check |
| --- | --- | --- | --- |
| mduv380 default | 726848 B / 720 KB (98.59%) | 107728 B / 131068 B (82.19%); CCM 65280 B / 64 KB | every task fits (least free: fifo 56 B) |
| mduv380 hotspot (`HOTSPOT_SPLIT=y`) | 558648 B / 720 KB (75.77%) | 93704 B / 131068 B (71.49%); CCM 65280 B / 64 KB | every task fits (least free: fifo 56 B) |
| mduv380 fm-minimal | 332964 B / 720 KB (45.16%) | 54000 B / 131068 B (41.20%); CCM 65280 B / 64 KB | every task fits (least free: radio 24 B) |
| mduv380 maximal | 726852 B / 720 KB (98.59%) | 107728 B / 131068 B (82.19%); CCM 65280 B / 64 KB | every task fits (least free: fifo 56 B) |
| mduv380 POWER=10w Normal | 726892 B / 720 KB (98.59%) | 107728 B / 131068 B (82.19%); CCM 65280 B / 64 KB | every task fits (least free: fifo 56 B) |
| mduv380 POWER=10w Hotspot (`HOTSPOT_SPLIT=y`) | 558692 B / 720 KB (75.78%) | 93704 B / 131068 B (71.49%); CCM 65280 B / 64 KB | every task fits (least free: fifo 56 B) |
| dm1701 default | 725528 B / 720 KB (98.41%) | 107056 B / 131068 B (81.68%); CCM 65280 B / 64 KB | every task fits (least free: fifo 56 B) |
| dm1701 hotspot (`HOTSPOT_SPLIT=y`) | 557292 B / 720 KB (75.59%) | 93024 B / 131068 B (70.97%); CCM 65280 B / 64 KB | every task fits (least free: fifo 56 B) |
| dm1701 fm-minimal | 333160 B / 720 KB (45.19%) | 53320 B / 131068 B (40.68%); CCM 65280 B / 64 KB | every task fits (least free: radio 24 B) |
| dm1701 maximal | 725532 B / 720 KB (98.41%) | 107056 B / 131068 B (81.68%); CCM 65280 B / 64 KB | every task fits (least free: fifo 56 B) |
| md9600 default | 734228 B / 720 KB (99.59%) | 102024 B / 131068 B (77.84%); CCM 65280 B / 64 KB | every task fits (least free: fifo 56 B) |
| md9600 hotspot | 552668 B / 720 KB (74.96%) | 84152 B / 131068 B (64.20%); CCM 65280 B / 64 KB | every task fits (least free: fifo 56 B) |
| md9600 fm-minimal | 315828 B / 720 KB (42.84%) | 45736 B / 131068 B (34.89%); CCM 65280 B / 64 KB | every task fits (least free: radio 16 B) |
| md9600 maximal | 698900 B / 720 KB (94.79%) | 99832 B / 131068 B (76.17%); CCM 65280 B / 64 KB | every task fits (least free: fifo 56 B) |
| d578uv default | 538968 B / 1000 KB (52.63%) | 96936 B / 98032 B (98.88%) | every task fits; least free is **radio 0 B** (stack 2816, deepest 2480 after 208 B port + 128 B margin) |
| d578uv fm-minimal | 230136 B / 1000 KB (22.47%) | 64256 B / 98032 B (65.55%) | every task fits (least free: input 20 B) |
| d578uv maximal | 632052 B / 1000 KB (61.72%) | 96992 B / 98032 B (98.94%) | every task fits (least free: radio 0 B) |
| d578uva default | 694132 B / 1000 KB (67.79%) | 126800 B / 130800 B (96.94%) | every task fits (least free: input 12 B) |
| d578uva fm-minimal | 296476 B / 1000 KB (28.95%) | 75256 B / 130800 B (57.54%) | every task fits (least free: input 12 B) |
| d578uva maximal | 787472 B / 1000 KB (76.90%) | 126488 B / 130800 B (96.70%) | every task fits (least free: input 12 B) |
| db25d default | 771516 B / 876 KB (86.01%) | 174040 B / 216576 B (80.36%) | every task fits (least free: ui 192 B) |
| db25d hotspot (`HOTSPOT_SPLIT=n`, unchanged) | 541852 B / 876 KB (60.41%) | 147032 B / 216576 B (67.89%) | every task fits (least free: prvIdleTask 192 B) |
| db25d fm-minimal | 429832 B / 1020 KB (41.15%) | 109184 B / 288 KB (37.02%) | every task fits (least free: prvIdleTask 212 B) |
| db25d maximal | 799028 B / 876 KB (89.08%) | 174040 B / 216576 B (80.36%) | every task fits (least free: ui 192 B) |
| dm32 default | 811304 B / 880 KB (90.03%) | 182408 B / 211456 B (86.26%) | every task fits (least free: prvIdleTask 192 B) |
| dm32 hotspot | 593540 B / 880 KB (65.87%) | 162288 B / 211456 B (76.75%) | every task fits (least free: prvIdleTask 192 B) |
| dm32 fm-minimal | 468012 B / 880 KB (51.94%) | 123224 B / 211456 B (58.27%) | every task fits (least free: prvIdleTask 212 B) |
| dm32 maximal | 830088 B / 880 KB (92.12%) | 179528 B / 211456 B (84.90%) | every task fits (least free: prvIdleTask 192 B) |
| dm36 default | 800676 B / 880 KB (88.85%) | 184744 B / 211456 B (87.37%) | every task fits (least free: prvIdleTask 192 B) |
| dm36 hotspot | 586012 B / 880 KB (65.03%) | 164688 B / 211456 B (77.88%) | every task fits (least free: prvIdleTask 192 B) |
| dm36 fm-minimal | 457564 B / 880 KB (50.78%) | 125248 B / 211456 B (59.23%) | every task fits (least free: prvIdleTask 212 B) |
| dm36 maximal | 819132 B / 880 KB (90.90%) | 181880 B / 211456 B (86.01%) | every task fits (least free: prvIdleTask 192 B) |

## Hardware bench receive test plan (for Dave)

No hardware or connected radios were accessed during integration. Before closing **u229** and **u231**, run the
following on-radio checks against a controlled **v0.14.0** baseline image (not a pre-sync 0.16 build) and the synced
candidate image.

### 1. MD-UV390 Plus 10 W P25 and NXDN receive (u231, #1747)

- **Radios**: MD-UV390 Plus 10 W (`make BOARD=mduv380 POWER=10w`, and the Hotspot image with `VARIANT=hotspot POWER=10w`) vs reference MD-UV380/390 5 W and DM-1701.
- **Check 1 — Sustained P25 conventional receive**:
  - Run `pytest tests/hil/test_p25.py -v -rs` (with `--allow-rf` only when the bench SDR transmitter is enabled) and a sustained 60+ second local P25 voice call on VHF and UHF.
  - Record `p25.rx_calls`, `p25.voice`, `p25.voice_bad`, `p25.lc_fail`, `airp.halves`, `airp.overruns`, `airp.copy_restarts`, and `airp.rx_work_us / airp.rx_span_us` from the `p25` and `air` debug link views.
  - Pass criteria: clean audio, no sustained dropouts or FM-copy stalls (`airp.copy_restarts == 0`, `airp.overruns == 0`), frame-error rate comparable to MD-UV380 5 W and DM-1701.
- **Check 2 — NXDN 4800 and 9600 receive**:
  - Repeat a 30+ second receive test on NXDN 4800 and NXDN 9600 (`nxdn` + `air` views) and verify clean audio and zero FM-copy restarts.
- **Check 3 — Transmit smoke**:
  - Key brief P25 and NXDN transmissions into a dummy load / SDR bench to verify `#1907` (no soft-modem RX while TX is queued) and the MD-UV390 Plus 10 W / MD-9600 TX path remain clean.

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
- **Baseline**: controlled **v0.14.0** release image (do not substitute a pre-sync 0.16 build).
- **Check 1 — P25 receive baseline vs candidate**:
  - Run `tests/hil/test_p25.py` on both the v0.14.0 baseline and this sync candidate; compare `p25.voice`, `p25.voice_bad`, `p25.voice_bits`, and `airp.copy_restarts`.
- **Check 2 — FD6818 FM receive, AFC off / u242 (`#1958`), per-band gain/squelch (`#1852`), and synth lock (`#1879`)**:
  - On DM-32UV and DM-36, verify FM squelch levels 1, 5, and 9 on VHF (2 m + NOAA) and UHF (70 cm) with weak and strong signals; confirm no false opens on idle channels and clean audio without AFC drift.
  - **u242 / `#1958` PL buzz**: on a DM-32UV (FD6818 set-up A), open an FM channel with RX CTCSS **110.9 Hz**, retune onto a carrier that carries that tone, and listen for about **2 s**. Pass when there is no buzz or warble after retune (AFC must stay off in FM receive).
  - Tune near extended-receive band edges (with RX past bands enabled) and verify `rx_unlocked` in the `core` view flags unlock cleanly without locking up the radio.
- **Check 3 — HR_C7000 FM start tone (`#974`) and air TX (`#1911`)**:
  - Verify FM start tone plays cleanly on speaker before keying and P25/NXDN/YSF TX keys and releases cleanly.
