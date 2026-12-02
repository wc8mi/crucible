<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
<!-- Copyright (c) 2026 David Behnke -->

# Credits

Crucible takes the best of the open radio firmware around it and says where each part came from. It is
GPL-3.0-or-later as a whole ([LICENSE](LICENSE)). Every file keeps the SPDX and copyright lines of the people who
wrote it, and this page names each project Crucible builds on or takes code from.

## Projects in this tree

| Project | Authors | License | What Crucible uses |
|---|---|---|---|
| [RadioFoundry](https://github.com/radiofoundry/radiofoundry) | The RadioFoundry Authors ([AUTHORS](AUTHORS), [CONTRIBUTORS](CONTRIBUTORS)) | MIT ([LICENSE-MIT](LICENSE-MIT)) | The whole base: core, drivers, platforms, boards, site, tools. Merged from `upstream/main` |
| [RadioFoundry pull requests #999 and #1059](https://github.com/radiofoundry/radiofoundry/pull/999) (open upstream) | Adrian Grzeca (lycanananas), as The RadioFoundry Authors | MIT ([LICENSE-MIT](LICENSE-MIT)) | YSF ahead of `upstream/main`: #999 (YSF DN as a channel mode, Wires-X, rooms, the shared NXDN/YSF voice engine `core/air/air_voice.c` and `core/radio/radio_air_voice.c`, the shared CRC-CCITT `core/fec/crc16.{c,h}`, `core/ysf/ysf_id.{c,h}`, `core/ysf/ysf_wx.{c,h}`, `core/ui/ui_rooms.c`) and #1059 (soft modem CTCSS and DCS removal for YSF). Their files keep the MIT header |
| [DM32-nxdn-p25](https://github.com/donttellmeimcute/DM32-nxdn-p25) | lyra XE1POC | GPL-3.0-or-later ([LICENSE](LICENSE)) | `core/fec/imbe88.{c,h}` (MIT, The RadioFoundry Authors: P25's voice code words moved out of `p25_unit.c`); the YSF VW voice channel interleave in `core/ysf/ysf_vw.c`, which the fork gives as the permutation of MMDVMHost (GPL-2.0-or-later) and DSD-FME (GPL-2.0-or-later); the NXDN repeater access design of its `digital-repeater-interop` patch: a lead-in of the reference pattern before the preamble (200 ms, its value) and the unit ID falling back to the radio's own (`air_session_tx_lead_in` and `nxdn_radio_unit_id` written here, [ADR 007](docs/crucible/adr/007-nxdn-conventional.md)); the design of its NXDN and P25 digital monitor and of its `nxdn-dual-monitor` patch, which keeps each dual watch channel's latch (`radio_nxdn_monitor`, `radio_p25_monitor` and the `radio_sm.c` changes written here); the fix of its `issue85-scan-watchdog` patch, each radio task deadline set from the clock after the work (`radio_deadline_next` written here); the NXDN VFO scan's skip of the listen bands in its `nxdn-scan-call-replay` patch, extended here to every digital mode (`scan_vfo_next` written here); the HDLC bug its `issue121-aprs-dual-watch` patch found, a maximum-length frame lost to the closing flag's first bits (fixed differently here: `HDLC_DEC_BUF`); the CR LF ahead of TMS text that its `dmr-tms-text-prefix` patch sends, as a MOTOTRBO radio does (`tmsText` written here); the dual watch look that hears a digital carrier by its strength, from its `issue76-dual-digital-busy` patch (`dual_look_heard` written here); the CSV import bug its `issue69-preserve-fusion-mode` patch found, a new channel with an unusable Mode saved as FM (fixed here in `importTable`); the P25 call number wrap its `issue29-p25-rx-wrap` patch fixed, where the 256th call could not start a stopped stream (`rx_start`, the same fix); the extra codeplug read of the start channel on every scan step without priority, which its `dmr-fast-empty-scan` patch drops (`scan_next_pos`, the same change); anonymous DMR (sync, an idle repeater) taken as a dual watch call, which its `dual-dmr-idle-activity` patch found, and its flow test (`ui_dual_tick` written here, keeping the "DMR call" label); the IMBE frame sync bit (bit 87), alternating through each LDU1/LDU2 pair, from its `p25-imbe-sync` patch (commits 9e6ede2 and a17b3c0, the bench comparison's mask), adapted to `p25_call_tx_voice`; the P25 and NXDN contact names on Home of its `issue155-156` and `issue174` patches (commits ac5636c, 6753b64, dca8bd2 and 785576e): the called group's or unit's name on the talk line, the call line, Large text Home and dual watch, the "Joe / Law 1" dual watch caller and the caller kept under a Large text dual watch channel, and their flow tests (`air_names`, `sb_air_dst`, `large_air_dst`, `sb_dual_dst` and the `caller_text` and `dual_large` changes written here; its trunked and NXDN all-call parts left out); the RAN-only call of its `vox-talkaround-nxdn-ran-only` patch (commit 95080ac): a conventional NXDN channel with neither a TX contact nor an RX group list sends a group call to the Null Group ID and its selective squelch plays such calls (`talk_target`, `ran_only` in `nxdn_engine.c` and `radio_nxdn.c`, and "RAN only" on Home written here; its VOX and talkaround parts not taken) |
| [codec2-fixed-point](https://github.com/dbehnke/codec2-fixed-point) | David Behnke, from Codec 2 and Codec2-mod (below) | LGPL-2.1-only (its `LICENSE`) | The Codec 2 3200 encoder and decoder for M17, integer only: the submodule `third_party/codec2-fixed-point` (v0.1.1), built from source into the firmware when `CONFIG_M17` is on |
| [Codec 2](https://github.com/drowe67/codec2) | David Rowe and contributors | LGPL-2.1-only | The codec codec2-fixed-point is made from; each of its files keeps David Rowe's copyright lines |
| [Codec2-mod](https://github.com/M17-Project/Codec2-mod) | Wojciech Kaczmarski SP5WWP and the M17 Project | LGPL-2.1-only | The 3200-only refactor of Codec 2 that codec2-fixed-point starts from |
| [libm17](https://github.com/M17-Project/libm17) | Wojciech Kaczmarski SP5WWP and the M17 Project | GPL-2.0-or-later | No code: the M17 test vectors in `tests/vectors/m17-frames.txt` were made with its encoder (v1.4.3) on a host and are committed as data. Neither linked nor shipped |
| [lightplayer](https://github.com/PhotomancerArt/lightplayer) | PhotomancerArt and contributors | AGPL-3.0 | No code: the cause of the byte loss in Chrome on macOS (`PARMRK`, the tty's doubled `0xFF`, `IOSerialBSDClient`'s wrapping count), from its defect write-ups `docs/defects/2026-09-26-web-serial-on-macos-drops-bytes-of-packed-frames.ai.md` and `2026-10-02-studio-reading-a-boards-files-stalls-on-a-mac.ai.md`. The small reads in `site/static/js/flasher/f4stub.js` and the tty model in `site/tests/mactty.test.mjs` are written here from that description ([stub-stm32f4.md](docs/spec/stub-stm32f4.md) section 5) |
| [m17-cxx-demod](https://github.com/mobilinkd/m17-cxx-demod) | Rob Riggs, Mobilinkd LLC, and contributors | GPL-3.0 | No code: its `m17-mod` and `m17-demod` are the independent implementation the M17 cross-check runs against (`tools/bench/m17tool.py crosscheck`, docs/spec/m17.md 7.5). `tools/docker/m17-cxx-demod` clones and builds them in an image, outside the tree. Neither linked nor shipped |

The local DM-36 testing target imports the board support, shared driver hooks, host tests, hardware references and
codec placement metadata from [RadioFoundry PR #607](https://github.com/RadioFoundry/RadioFoundry/pull/607),
revision `4a85cf8a2f0d1bfa1884163a17853e8d80708083` (The RadioFoundry Authors, MIT). No codec or stock image is included.

Third-party libraries and fonts (FreeRTOS, TinyUSB, the STM32 HAL and CMSIS, the fonts) keep their own licenses, in
[LICENSES/](LICENSES/), in each submodule and in `platform/<platform>/THIRD_PARTY`.

## Adding a source

When code from another project comes in, the same commit:

1. keeps the SPDX and copyright lines of every file or part taken ([AGENTS.md](AGENTS.md) rule 3);
2. adds a row above: the project and its link, its authors as they credit themselves, its license and what was taken
   (files, or a feature and its commit);
3. adds the license text to [LICENSES/](LICENSES/) if it is new.

Only GPL-3.0-compatible code comes in ([AGENTS.md](AGENTS.md) rule 1).
