<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
<!-- Copyright (c) 2026 David Behnke -->

# 016. Computer-tethered radio: the computer is the user interface, the on-device web pages go

| | |
|---|---|
| Status | Proposed |
| Date | 2026-12-19 |
| Decides | Where the remote user interface lives, what the radio must offer a computer, what the radio stops serving, and in which order |
| Item | 132 (computer-tethered radio, phase 1) |

## Context

The radio serves web pages itself. `CONFIG_NET_HTTP` is an HTTP server on the USB network link
(`core/net/http.c`). `CONFIG_NET_WEBCTL` adds the front panel page and the `/ws` WebSocket
(`core/net/webctl.c`, `core/net/webctl_assets/`, [tcp-services.md](../../spec/tcp-services.md) 5 and 5.1). In
Crucible it is on for one radio only (`config/crucible.mk`), because it costs about 15 KB of flash and the other
radios cannot spare it.

That is the wrong place for a user interface:

1. **Flash.** The radio is the scarcest resource in the system. The pages, the WebSocket framing, the screen encoder
   and the HTTP server take flash that DMR, YSF, M17 and the other modes need.
2. **A radio cannot be a secure public server.** A remote user needs sign-in, encryption and rate limits. A small
   TCP stack on a radio gives none of them. Today the radio relies on a host-only rule (keys and PTT only from the
   computer it is plugged into) and on `Origin` and `Host` checks.
3. **A computer has what the radio lacks.** It has a real display, a keyboard, a sound card, storage, a network and
   an update path.

The owner (Dave) decided on 2026-12-19: remove the on-device web pages to free flash space. The computer side is the
new home for the user interface. Remote users reach the computer app, never the radio.

The design basis is [usb-audio.md](../../spec/usb-audio.md): CAT over the USB serial port, a UAC1 sound card, half
duplex, a PTT watchdog. Two sections bind this record:

- Section 2 (audio paths per radio). What a radio can feed to the host and take from it differs per radio family:
  where the receive audio is tapped, where the transmit audio enters the modem, and which radios have a USB
  connector at all. A radio on a UART programming cable instead of USB is outside phase 1.
- Section 6 (behavior and safety). Local PTT wins over host PTT. Host PTT is refused when the radio refuses any
  transmission. Every host PTT source has a watchdog: CAT `TX;` unkeys after 5 s with no traffic, line PTT only
  while the audio interface streams, and the radio's own TOT applies on top.

## Decision

1. **The computer is the user interface.** The radio is a tethered device with a defined control surface. The user
   interface for remote and desktop use is a computer app. The app is a later phase.
2. **The radio offers three paths to the computer.**

   | Path | What | Basis |
   |---|---|---|
   | CAT control | Frequency, channel, zone, mode, squelch, PTT and status over the USB serial port | usb-audio.md 4.1, 6.4 |
   | Audio | Half-duplex audio over USB as a UAC1 sound card. While the radio is tethered, the computer's audio replaces the microphone and the speaker | usb-audio.md 5.2, 5.3 |
   | Screen and buttons | The screen contents and the keys, the knob and PTT, reachable from the computer | Phase 2 |

3. **Everything the radio can do is reachable from the computer app.** This needs a function API: one named
   operation for each thing the radio does, with the same refusals the radio's own UI gives. A feature that exists
   only on the radio's keys is a gap in the API. The screen and button path is the fallback that makes the API
   total from the first day, while the named functions grow.
4. **Phase 1 is CAT control plus the audio stream.** Nothing else ships in phase 1. The computer app is not in it.
5. **Remote users reach the computer app, not the radio.** The computer app is where remote access, sign-in and
   encryption live. The radio never listens on a network for a remote user.
6. **The on-device web pages are removed after parity.** Removal happens only when the computer path does everything
   the pages do (see [What is removed, and when](#what-is-removed-and-when)) and a bench radio shows it. The pages
   stay in the tree until then.
7. **The safety rules of usb-audio.md 6 are not relaxed.** Local PTT wins, host PTT obeys every refusal the radio
   has, and each host PTT source has its watchdog. The computer is not trusted to unkey the radio.

This record does not name the radio used to prove phase 1. The owner has not chosen it.

## What the web pages do today

The list comes from reading `core/net/http.c`, `core/net/webctl.c`, `core/net/radio_ctl.c` and
`core/net/webctl_assets/index.html` on `releases/0.16`. Every row is something the computer path must cover, or the
owner must decide to drop, before the pages go.

| # | Function | Where it is today | Moves to |
|---|---|---|---|
| 1 | Status: state (idle, rx, tx, tx_denied), version, uptime, channel, zone and position, frequency, mode, signal, battery, codeplug edit count | `/status`, and the status frame on `/ws` | CAT status (phase 1) |
| 2 | Status read by any web page on the host (`/status` allows any origin) | `http.c` (`cors_any`) | The computer app; see open question 4 |
| 3 | Zone and channel select and step | `/ws` requests `select?zone=`, `step?channel=`, `step?zone=` (`radio_ctl.c`) | CAT (phase 1) |
| 4 | Keys down and up, any key of the keymap, one at a time | `/ws` `d<bit>` and `u<bit>`, released after 10 s | Screen and button path (phase 2) |
| 5 | Knob turns | `/ws` `e<n>` | Screen and button path (phase 2) |
| 6 | PTT from the page (4 s, repeated every 2 s, 3 minute limit) | `/ws` `d<ptt bit>` | CAT `TX` and audio PTT (phase 1) |
| 7 | Receive audio to the page (8 kHz PCM16, 20 ms frames, needs `CONFIG_NET_USRP`) | `/ws` `a1` and `a0` | UAC1 audio (phase 1) |
| 8 | Live screen as changed rows, with the palette | `/ws` `s1` and `s0`; `/api/screen.bmp` as a still | Screen and button path (phase 2) |
| 9 | The radio's front panel drawing, with clickable keys and the hand mic | `webctl_assets/` (`/radio.svg`, `/mic.svg`, `/keys.json`) | The computer app (phase 3) |
| 10 | Keyboard shortcuts to keys | the page's script | The computer app (phase 3) |
| 11 | Board GPS fixes to the host | `/ws` `gps`, one frame per GPS second | CAT or the function API (phase 2); see open question 5 |
| 12 | Change notice for control apps (`status?changes`) | `/ws` | The function API (phase 2) |
| 13 | Debug link view sections as JSON | `/api/view` | The debug link, which stays |
| 14 | APRS-IS client settings and state | `/api/aprsis` (`CONFIG_NET_APRSIS`) | The function API (phase 2); see open question 5 |
| 15 | Switch the USB personality from network back to serial, so a tool can use the serial port | `/api/usb?mode=serial` (`CONFIG_USB_SERIAL_REQUEST`) | Open: the flasher uses it today; see open question 3 |
| 16 | Plain status table and screen image at `/` when the front panel page is not built | `http_assets/index.html` | Not needed once the app exists |

Adjacent services that share the network link but are **not** web pages: KISS over TCP, rigctld, TFTP codeplug and
ID database transfer, mDNS, SNMP, the APRS-IS client and USRP. This record does not remove them. Open question 5
asks which of them the computer app makes redundant.

## Alternatives considered

| Alternative | Why not |
|---|---|
| Keep the web pages and add CAT and audio | Keeps the flash cost, and a public-facing server stays on a radio with no security stack |
| Make the web pages smaller | The page is already about 6.9 KB minified and compressed. The cost is the server, the WebSocket framing and the screen encoder, which a smaller page does not remove |
| Move the web server to the computer and keep the `/ws` protocol on the radio | Keeps the radio's TCP stack, WebSocket code and screen encoder. Only the files move, so most of the flash stays |
| Network only (USRP and rigctld, no sound card) | The sound card is what every desktop program already understands. usb-audio.md 4.4 records the choice of CAT plus UAC1 |

## Consequences

**For the radio:**

- Flash comes back where `CONFIG_NET_WEBCTL` and `CONFIG_NET_HTTP` are on. In Crucible that is one radio today
  (about 15 KB), and the same code is what other radios could not afford. The saving is larger on a radio whose
  maximal build overflowed with it on.
- Phase 1 spends flash on CAT and UAC1. usb-audio.md 2.1 estimates 12 to 18 KB for everything, 9 to 11 KB of it for
  the sound card. A radio whose image is nearly full needs room made first, so phase 1 lands behind
  `CONFIG_USB_AUDIO` and is judged by the flash it leaves, radio by radio.
- The radio has fewer parts to secure. No browser reaches it, so the `Origin`, `Host` and `Sec-Fetch-Site` rules go
  with the server.

**For users:**

- A user who opened the radio's page in a browser needs the computer app. Until phase 3 there is no replacement for
  the front panel page, so the page stays until then.
- A remote user gets one place to sign in: the computer app. Its security is the computer's, not the radio's.

**For the project:**

- The function API becomes a contract. Each new radio feature gets its API operation, or the feature is not
  reachable from the computer.
- Tools that speak `/ws` today (`tools/rfoundry_ws.py`, `tools/rfoundry_gps.py`, `tools/ws_rig_control.html`, the
  `tests/hil/test_webctl_ctl.py` test, and any third-party control app) must move to the computer path before the
  removal.
- `docs/spec/tcp-services.md` 5 and 5.1, the user guide pages that describe the web page and the site's emulator
  that mirrors it change when the pages go, not before.

## What is removed, and when

Nothing is removed by this record. This record only decides the direction.

| Step | What | When |
|---|---|---|
| 1 | Nothing. The pages stay | Phases 1 to 3 |
| 2 | `CONFIG_NET_WEBCTL` goes off on the radio that has it, then its code and `webctl_assets/` are deleted | After the computer path reaches parity on a bench radio: every row of the table above covered, or dropped by the owner in writing |
| 3 | `CONFIG_NET_HTTP` and the rest of `http.c` go, except what open question 3 keeps | Same gate, after step 2 has shipped one release |

"Parity on a bench radio" means a person drives the radio from the computer app, with no web page, through every
function in the table, and records it in the bring-up record (`tools/bringup.py`). Host tests do not replace it.

## Phase plan

| Phase | Content | Done when |
|---|---|---|
| 1 | CAT control (usb-audio.md 4.1, 6.4) and the half-duplex audio stream (UAC1, 5.2 and 5.3), with the PTT priority and watchdogs of section 6. A reference client for tests. No computer app | A bench radio is keyed, tuned and heard from a computer with a standard sound card program and CAT, and every watchdog unkeys it in a test |
| 2 | The screen and button path, and the function API for what CAT does not cover (rows 4, 5, 8, 11, 12, 14 above) | Every function on the radio's keys has an API call or a button path |
| 3 | The computer app: the front panel, the screen, audio, the keyboard shortcuts, and the remote access path | A user drives the radio from the app alone |
| 4 | Remove the web pages (the section above) | Parity on a bench radio, and the owner's go |

Phase 1 reuses what is built: the host link's CAT recognizer plan and PTT arming rules (usb-audio.md 6.3 and 6.4),
rigctld's request path (`radio_ctl.c`, which already turns requests into the radio core's own requests), and the
`/ws` command set as the first draft of the function API. Phase 1 adds no switch beyond the one phase 3 of
usb-audio.md already names.

## Open questions

1. **Standalone use without a computer.** The pages work from a phone on the radio's network link with no computer
   app. After this change, a radio with no computer has no remote interface. Is that acceptable, or does a small
   computer (a single-board computer on the link) count as the computer?
2. **Remote access security on the computer side.** The computer app is now the public door. Which sign-in, which
   encryption, which limits on PTT and on who may transmit, and who is responsible for a station that a remote user
   keys? The radio's rule "keys and PTT only from the host" moves to the app and must not be weakened.
3. **The flasher's `/api/usb?mode=serial` path.** The flasher opens it to get a radio out of network mode before an
   update (`CONFIG_USB_SERIAL_REQUEST`; `CRUCIBLE.md` says `CONFIG_NET_HTTP` stays on for this). If the HTTP server
   goes, the flasher needs another way to leave network mode, or the radio boots into serial. This blocks step 3 of
   the removal.
4. **Third-party use of `/status`.** `/status` is readable by any web page on the host, and control apps such as
   takRF use `/ws` with `status?changes`. Do these users move to CAT and the function API, and is a compatibility
   period needed?
5. **The other network services.** KISS over TCP, rigctld, TFTP, mDNS, SNMP, the APRS-IS client, GPS fixes and USRP
   are not web pages. Which stay on the radio, and which does the computer path replace? The APRS-IS settings
   (`/api/aprsis`) and the GPS stream (`gps`) are web-side today and need a new home.
6. **Radios with no USB connector.** usb-audio.md 2 lists a family on a UART programming cable. Phase 1 does not
   reach it. Do those radios keep their web pages (they have none today: the pages need the USB network link), or
   do they stay as they are?
7. **One audio path for DMR and FM.** usb-audio.md 5.5 and 5.6 treat FM and DMR audio differently. Is phase 1
   analog FM only, with DMR as a later step (usb-audio.md phase 4)?
8. **The bench radio** for phase 1 is open with the owner. Phase 1 acceptance depends on it, so it is a gate on
   starting the work, not on this record.

## Not verified

- Flash numbers are from `config/crucible.mk` (about 15 KB for the page) and usb-audio.md 2.1 (12 to 18 KB for
  phase 1). No build was made for this record, and no radio was touched.
- The table of what the pages do comes from reading the code on `releases/0.16`. A function that only shows up at
  run time on a radio is not in it. The review of this record should look for any such function.
- Whether phase 1 fits the flash of each radio is not known. It is measured when phase 1 is built.
