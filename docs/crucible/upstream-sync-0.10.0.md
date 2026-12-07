<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
<!-- Copyright (c) 2026 David Behnke -->

# 0.10.0 upstream sync review

This is the review list for the upstream sync. Critical items have a concrete correctness, safety, or compatibility reason to investigate first. Maybe items need evidence or a release decision. Skip items have no standalone port planned. PR status and reference ranges reflect the review snapshot.

| Source | What was reviewed |
| --- | --- |
| Crucible | The last RadioFoundry commit already in the release ancestry was `72242ab0c`. The downstream check used [`add28b63a`](https://github.com/wc8mi/crucible/commit/add28b63aa2d3145852fe9d4ed1210558e01814c). |
| RadioFoundry | Six commits since the last check at [`352a320e4…a4b7d594f`](https://github.com/RadioFoundry/RadioFoundry/compare/352a320e4...a4b7d594f), plus seven earlier commits after the last synced point at [`72242ab0c…352a320e4`](https://github.com/RadioFoundry/RadioFoundry/compare/72242ab0c...352a320e4). |
| DM32-nxdn-p25 | 37 commits since the last check at [`a04699171…6a459d9fe`](https://github.com/donttellmeimcute/DM32-nxdn-p25/compare/a04699171...6a459d9fe). |

## Critical

| Change | Why review it first |
| --- | --- |
| Fail closed on missing or invalid CSV TX frequency | Reproduced on the Crucible baseline. With RX at 145.500 MHz, a missing or invalid TX produced a TX-enabled channel at 446.00625 MHz. A missing TX header produced no warning. A valid explicit TX imported correctly. [RadioFoundry #1506, open](https://github.com/RadioFoundry/RadioFoundry/pull/1506) |
| Reject noise on the shared serial and PTT line | Spurious PTT is a transmit risk. Check the DM-32 and DB25-D paths and the shared DM-36 code. [RadioFoundry #1525, open](https://github.com/RadioFoundry/RadioFoundry/pull/1525) |
| Busy channel lockout | Evaluate TX permission while the receive squelch still reflects the busy channel. Exercise the open-squelch PTT path in the downstream test. [RadioFoundry #1372, merged](https://github.com/RadioFoundry/RadioFoundry/pull/1372) |
| DMR clear speech dropouts | Both relevant paths currently use the burst PI field as a privacy indication. Check the proposed fix and verify clear and private RX. Track the separate out-of-order burst trace independently. Some parts of that fork patch still need field evidence. [RadioFoundry #1524, open](https://github.com/RadioFoundry/RadioFoundry/pull/1524), [fork #163, open](https://github.com/donttellmeimcute/DM32-nxdn-p25/pull/163) |
| Restore RF receive setup after split-frequency PTT | Crucible has the same shortcut in the return-to-RX path. Isolate the RF restoration hunk and check RX frequency and audio after PTT release. [Fork `e0315a15c`](https://github.com/donttellmeimcute/DM32-nxdn-p25/commit/e0315a15c) |
| Battery saver with RX tone squelch | The upstream report has a bench reproduction. Verify the tone-squelch and saver interaction on the shared path. [RadioFoundry #1432, open](https://github.com/RadioFoundry/RadioFoundry/pull/1432) |
| Fixed debug-link view numbering | Upstream assigns `dmrip` to 40, which Crucible uses for `power`. Preserve every released Crucible view number, including `dmrip=48` and `roam_extra=49` from u153. Check feature-off responses and host readers. [RadioFoundry #1491, merged](https://github.com/RadioFoundry/RadioFoundry/pull/1491), [Crucible debug-link spec at the baseline](../spec/debuglink.md) |

## Maybe

| Change | What would settle it |
| --- | --- |
| DMR TX reset under serial load | Compare downstream reset signatures with the upstream failure and the proposed diagnostics. [RadioFoundry #1439, open](https://github.com/RadioFoundry/RadioFoundry/pull/1439), [#1528, open](https://github.com/RadioFoundry/RadioFoundry/pull/1528) |
| RF-B modem drive and VHF squelch | Measure each RF variant. The Crucible `B2F8` variant can overdrive at a lower setting than the proposed `B2FF` level. [Fork `1314b25da`](https://github.com/donttellmeimcute/DM32-nxdn-p25/commit/1314b25da), [RadioFoundry #909, open](https://github.com/RadioFoundry/RadioFoundry/pull/909) |
| Physical FM mic mute during DTMF | Check transmitted tone quality, mic leakage, and restoration after each digit. [Fork `b5a52b9c7`](https://github.com/donttellmeimcute/DM32-nxdn-p25/commit/b5a52b9c7) |
| Stock codeplug reads beyond 84 channels | Verify the inferred layout using real data, with attention to contacts, zones, and bounds. [RadioFoundry #1511, open](https://github.com/RadioFoundry/RadioFoundry/pull/1511) |
| Browser DFU backup and MD-UV380 5 W/10 W handling | Verify the current flasher's behavior and representative hardware before adopting either change. [RadioFoundry #1479, open](https://github.com/RadioFoundry/RadioFoundry/pull/1479), [#1541, open](https://github.com/RadioFoundry/RadioFoundry/pull/1541) |
| P25 NAC and TX fields in CSV, and codeplug identity with built-in channels | Check CSV round-tripping and compare identity reads against the downstream loader. [Fork `1314b25da`](https://github.com/donttellmeimcute/DM32-nxdn-p25/commit/1314b25da), [`30d365c00`](https://github.com/donttellmeimcute/DM32-nxdn-p25/commit/30d365c00) |
| Satellite Doppler and GPS/APRS fixes | Prioritize the observer's Earth-rotation contribution to Doppler, then reproduce stale GPS and APRS long-uptime behavior. [RadioFoundry #1371, merged](https://github.com/RadioFoundry/RadioFoundry/pull/1371), [#1505, open](https://github.com/RadioFoundry/RadioFoundry/pull/1505), [#1504, open](https://github.com/RadioFoundry/RadioFoundry/pull/1504) |
| Talkaround/Reverse and power UI | Decide whether the combined key and three-choice power menu fit Crucible. Check that the power warning accurately describes the setting. [RadioFoundry #1234, merged](https://github.com/RadioFoundry/RadioFoundry/pull/1234), [#1443, merged](https://github.com/RadioFoundry/RadioFoundry/pull/1443), [#1388, merged](https://github.com/RadioFoundry/RadioFoundry/pull/1388) |
| HR_C6000 mic gain guard and Italian maximal build | Check the uninitialized modem path and revisit the language exclusion only if the Crucible build exceeds its flash budget. [RadioFoundry #1399, merged](https://github.com/RadioFoundry/RadioFoundry/pull/1399), [#1458, merged](https://github.com/RadioFoundry/RadioFoundry/pull/1458) |
| Frequency scan and FM Morse | Field-test band traversal, original VFO split restoration, and Morse audio decoding. [Fork `7dbaf9043`](https://github.com/donttellmeimcute/DM32-nxdn-p25/commit/7dbaf9043), [`46a4e9c33`](https://github.com/donttellmeimcute/DM32-nxdn-p25/commit/46a4e9c33) |
| YSF station identity and optional position | Review framing and keep position opt-in. Handle hotspot deviation under the existing Crucible policy. [Fork `bbe82114b`](https://github.com/donttellmeimcute/DM32-nxdn-p25/commit/bbe82114b) |
| Faster LCD updates | Measure display latency and verify the affected boards before relying on timing changes. [Fork #212, open](https://github.com/donttellmeimcute/DM32-nxdn-p25/pull/212) |
| C-SKY arm64 Docker and transport/softmodem internals | Try the native Docker build against the failure seen during u153. Check USB FIFO defaults and the DMR TX queue overlay during merge. [RadioFoundry #1395, open](https://github.com/RadioFoundry/RadioFoundry/pull/1395), [#1400, merged](https://github.com/RadioFoundry/RadioFoundry/pull/1400), [#1442, merged](https://github.com/RadioFoundry/RadioFoundry/pull/1442) |
| RX counters, compact Last Heard, and digital EQ | Review if there is a downstream diagnostic, display, or audio need. [Fork `23fbc9923`](https://github.com/donttellmeimcute/DM32-nxdn-p25/commit/23fbc9923), [`f342ebc7d`](https://github.com/donttellmeimcute/DM32-nxdn-p25/commit/f342ebc7d), [`db3d9abc5`](https://github.com/donttellmeimcute/DM32-nxdn-p25/commit/db3d9abc5) |

## 0.10.0 dispositions

### u164 · DMR transmit resets under serial load

Hold the CPU headroom changes until a Crucible build reproduces the kind-5 hang or consistently loses watchdog margin during mic PTT with the same serial PPP workload. RadioFoundry #1439 remains open at `559079f32`. Its reproduction used a 116-byte UDP payload every 20 ms. [Upstream reproduction](https://github.com/RadioFoundry/RadioFoundry/pull/1439) · [Reviewed analysis](https://github.com/wc8mi/crucible/pull/378#issuecomment-7473402506)

Hold reset attribution until RadioFoundry #1528 lands or a recurring unexplained software restart warrants it. It remains open at `ef23d63cd`. The DM-36 watchdog that sampled `mic_stats` is tracked in Crucible #375, which merged into 0.9.1 and still needs a repeater run. Its report does not document the matching serial workload. [Reset attribution](https://github.com/RadioFoundry/RadioFoundry/pull/1528) · [DM-36 mic metering fix](https://github.com/wc8mi/crucible/pull/375)

On the 0.10.0 tree at `4e7d83680`, the watchdog (126 checks), crash decoding and capture, UART idle (8 checks), IRQ stack and stall, and RF burst timing host suites passed. The owner-authorized timing and reset capture on a radio remains open.

### u165 · RF-B DMR receive gain and VHF FM squelch

Hold the DMR receive gain change for a Crucible comparison on the DM-32UV RF-B receiver identified by its boot probe. RadioFoundry #909 remains open at `501acb1b2`. The release table uses `B2FD` for that receiver and `B2F8` on the DM-36, where the higher setting was measured to overdrive the modem. Compare `B2FD`, `B2FE`, and `B2FF` across weak and strong signals before deciding on the DM-32UV-only change. [RadioFoundry gain proposal](https://github.com/RadioFoundry/RadioFoundry/pull/909) · [Reviewed analysis](https://github.com/wc8mi/crucible/pull/378#issuecomment-7473511575)

Hold the fork's FM curve for a separate measured VHF reception or gating problem. In the offline comparison, the final VHF curve kept the raw level-9 opening cutoff at 14 and moved the holding cutoff from 17 to 25. The level-5 opening cutoff moved from 26 to 43. A downstream trial also needs tone hold, scan, busy-channel lockout, and battery-saver checks, with UHF and AM on their current paths. [Fork VHF delta](https://github.com/donttellmeimcute/DM32-nxdn-p25/blob/1314b25dab1161c5ed7db1020845aa69dc67f85d/integration/current/dec05-radio-fixes.patch#L205-L228)

On `4e7d83680`, the FD6818, radio core (9,143 checks), and radio features (1,653 checks) host suites passed. The arithmetic probe compared the proposed map with the release scale. Signal, deviation, and false-open measurements still require an owner-authorized radio trial.

### u174 · YSF station identity and position

Keep Crucible's callsign selection, RID, equipment status, and frame layout for native YSF, WIRES-X, and the hotspot. The YSF builders, codeplug path, and hotspot payload paths at `f2bfc3e3e` match the analyzed tree. The fork changes Rem4 in several modes and assigns its location option to the existing Crucible APRS mute bit. Loading that saved bit in the fork made a stored position eligible for YSF transmit in a synthetic migration test. [Reviewed analysis](https://github.com/wc8mi/crucible/pull/378#issuecomment-7474803966) · [Fork overlay](https://github.com/donttellmeimcute/DM32-nxdn-p25/commit/bbe82114b1433deb6556cf19b04bab636f6af444)

Defer native YSF position sharing. A future port needs separate default-off consent, a consistent snapshot of permission and a usable fix for each accepted call, and gateway interoperability checks on an owner-approved bench. The release already expires stale GPS and host fixes periodically. The location setting would still need to disclose that receiving gateways can forward coordinates. [Periodic expiry fix](https://github.com/wc8mi/crucible/commit/9698aac99) · [Gateway forwarding](https://github.com/g4klx/YSFClients/blob/b709e418f21000ebbad0b9599ff0158a7b216137/YSFGateway/GPS.cpp#L248-L286)

On `f2bfc3e3e`, the YSF host suite passed 467 checks, the codeplug suite passed 34 vectors, and the MMDVM and both hotspot configurations passed offline.

### u175 · LCD transfer timing

Keep the stock `0x303` controller word, per-byte wait, and final wait before releasing the keypad pins. The release display and keypad paths at `f2bfc3e3e` match the analyzed tree. The fork's timing report used one DM-32UV and extrapolated from a large band transfer. Whole key-to-visible redraw and other panel revisions await measurement. The fork PR remains open at `dbb33c769`. [Reviewed analysis](https://github.com/wc8mi/crucible/pull/378#issuecomment-7474949640) · [Fork timing report](https://github.com/donttellmeimcute/DM32-nxdn-p25/pull/212)

Qualify one synchronous indexed writer with the overlapping #1439 work. The writer must consume the palette and framebuffer before returning and preserve the final bus wait. Test stock waits first on both full-width and safe-area transfers. Evaluate the zero software gap, controller word, and row-band scheduling separately. The owner bench needs panel integrity, final strobe and pin handoff, key and PTT latency, radio and audio timing, and watchdog margin before changing a default. [Shared writer proposal](https://github.com/RadioFoundry/RadioFoundry/pull/1439)

On `f2bfc3e3e`, the ST7789 and graphics host tests passed along with 4,872 UI flows. The same release tree passed the default and maximal DM-32UV and DM-36 builds and their stack checks. [Release matrix evidence](https://github.com/wc8mi/crucible/pull/399)

### u176 · C-SKY image, CDC buffers, and DMR storage

Keep the first-party C-SKY image at `20261011b`. RadioFoundry #1395 remains open and blocked at `01ed4aaa6`. The experimental native Linux arm64 image built the four default configurations for DB25-D PRO, DM-1801 Pro, DM-32UV, and DM-36, plus the three shipping C-SKY hotspot configurations, from archived candidate `0e9039c60`. All seven passed their stack checks. RT10 failed to compile because its menu references an unavailable Mic test screen. The same failure reproduced with native macOS GCC on release base `f2bfc3e3e`. Previous attempts at the pinned amd64 image under emulation hit compiler crashes. First-party publication and matching fixed-stamp artifacts on native amd64 and arm64 remain the qualification gates. Include every C-SKY board and the shipping variants once the baseline build is clean. [Reviewed analysis](https://github.com/wc8mi/crucible/pull/378#issuecomment-7475123975) · [Publication proposal](https://github.com/RadioFoundry/RadioFoundry/pull/1395)

Allow independent CDC buffer overrides and retain 512 bytes in each direction by default. The header accepts 64–32,768 bytes for RX and 1–32,768 bytes for TX. The compile fixture covered 12 accepted and eight rejected configurations. The DM-1701 normal image linked with a 256-byte RX buffer, the hotspot linked with a 1,024-byte TX buffer, and the USB-off image linked. Changing a shipped size still requires owner USB throughput and reconnect checks. [USB change and tests](https://github.com/wc8mi/crucible/pull/400)

Defer the expanded DMR TX ring overlay. The 380-byte softmodem state fits in the current 384-byte region. The upstream 418-byte allowance includes the queue indices and cached header. A selected larger modem must demonstrate bounds, queue ownership through STM32 failure rollback and stale calls, and a fresh DMR header after handoff on both platforms. The release base passed the CPS Fast, software modem, both modem platform, and MMDVM host suites. [Upstream storage change](https://github.com/RadioFoundry/RadioFoundry/pull/1442)

### u177 · RX telemetry, Last Heard, and speaker EQ

Keep the existing diagnostic views. All 14 normal and hotspot configurations checked on `ac3f02b6e` enable diagnostics, including both MD-UV380 power classes. The shared DM-32UV and DM-36 diagnostics report the raw RF readings and modem counters. In a synthetic test, the fork parser dropped Crucible's counter line because it expected a separate unlocked count. Gate any additive named telemetry on a reproduced support case with diagnostics disabled. Tier III stays off in these profiles. A future Tier III tap needs sample validity and age. The modem CRC status and the delivered header's software CRC check can describe different stages after combining. [Reviewed analysis](https://github.com/wc8mi/crucible/pull/378#issuecomment-7475333479) · [Fork collector](https://github.com/donttellmeimcute/DM32-nxdn-p25/commit/23fbc9923dd3bb6009bf4c7c92122aba2b4b78fb)

Skip the compact Last Heard overlay. Crucible's idle Home can show one prior call, and Recent retains the stored labels and reply IDs. The fork's first-token rule shortened the local label `Room7 Dispatch` to `Room7` and displayed only the numeric ID for `Rowan Smith`. A layout change needs a reproducible Crucible screen case and tests for portable calls, local names, and reply behavior. [Fork overlay](https://github.com/donttellmeimcute/DM32-nxdn-p25/commit/f342ebc7df464cff15419be6cc598f672f779e68)

Defer the digital speaker EQ. The fork's Flat path passed a bit-exact comparison, but setting both controls to +12 dB boosted 1 kHz by 6.10 dB and clipped 120 of 1,600 samples in a synthetic 300 Hz tone before receive level control. Its filter history also persisted into silence. A future speaker-only candidate needs headroom, a reset at stream and route transitions, Flat defaults, and a measured playout budget across supported decode paths. [Fork EQ](https://github.com/donttellmeimcute/DM32-nxdn-p25/commit/db3d9abc5cee724a8f94f1faf123b366cf59cb9d)

The `ac3f02b6e` tree passed the Tier III PDU and view tests, receive gain and settings host tests, and 4,872 UI flows. The parser, label, and EQ results used offline fixtures from the reviewed upstream overlays.

## Skip

| Change | Disposition |
| --- | --- |
| DM-32UV 500 mW and fast same-ID simplex parrot | Already shipped in Crucible. Check for regressions during the sync. [Crucible #348](https://github.com/wc8mi/crucible/pull/348), [RadioFoundry #1452](https://github.com/RadioFoundry/RadioFoundry/pull/1452), [#1275](https://github.com/RadioFoundry/RadioFoundry/pull/1275), [fork `9256c4530`](https://github.com/donttellmeimcute/DM32-nxdn-p25/commit/9256c4530) |
| DM-36 offline CPS board catalog | Redundant with downstream board identification. [Fork `5d86423d4`](https://github.com/donttellmeimcute/DM32-nxdn-p25/commit/5d86423d4) |
| Trunking and passive discovery | Skip standalone Tier III TX, NXDN Type-C, P25 trunking backup, and AUTO grants, mappings, and editor changes. [Fork `46a1338e4`](https://github.com/donttellmeimcute/DM32-nxdn-p25/commit/46a1338e4), [`a0bae490e`](https://github.com/donttellmeimcute/DM32-nxdn-p25/commit/a0bae490e), [`e76073eb0`](https://github.com/donttellmeimcute/DM32-nxdn-p25/commit/e76073eb0), [`07e7b334d`](https://github.com/donttellmeimcute/DM32-nxdn-p25/commit/07e7b334d), [`64855aacd`](https://github.com/donttellmeimcute/DM32-nxdn-p25/commit/64855aacd), [`6a459d9fe`](https://github.com/donttellmeimcute/DM32-nxdn-p25/commit/6a459d9fe) |
| Fork D-STAR TX EQ, CPS keys and PIN, and theme cloning | Leave these out of the sync scope. [Fork `da4d7d082`](https://github.com/donttellmeimcute/DM32-nxdn-p25/commit/da4d7d082), [`d0ba4777d`](https://github.com/donttellmeimcute/DM32-nxdn-p25/commit/d0ba4777d), [`31479366e`](https://github.com/donttellmeimcute/DM32-nxdn-p25/commit/31479366e) |
| Rig control demo and upstream board port status | Let these come through the RadioFoundry merge where applicable. [RadioFoundry #1083](https://github.com/RadioFoundry/RadioFoundry/pull/1083), [#1462](https://github.com/RadioFoundry/RadioFoundry/pull/1462) |
| Fork YSF hotspot deviation changes | Keep Crucible's hotspot deviation policy. [Fork `cb302f905`](https://github.com/donttellmeimcute/DM32-nxdn-p25/commit/cb302f905), [`f95ac5d0b`](https://github.com/donttellmeimcute/DM32-nxdn-p25/commit/f95ac5d0b), [`aad38e351`](https://github.com/donttellmeimcute/DM32-nxdn-p25/commit/aad38e351) |
| MD-UV380 wider TX | Leave this proposal out pending measurements. [RadioFoundry #1539, open](https://github.com/RadioFoundry/RadioFoundry/pull/1539) |

## Review checkpoints

- [ ] Confirm the RadioFoundry merge point and recheck open upstream PRs before choosing patches.
- [ ] Review the critical rows and split any accepted ports into testable PRs. Preserve upstream license headers and add credit for imported code.
- [ ] Check debug-link numbering, feature-off behavior, and host tools against released Crucible builds.
- [ ] Decide the Maybe items and record any changes to the Skip list.
- [ ] Forward-merge landed 0.9.1 fixes into 0.10.0. Run host tests and the firmware matrix for the resulting sync, then record owner bench checks for RF-path changes.
- [ ] Forward-merge the reviewed sync into 0.11.0, then into 0.12.0.
