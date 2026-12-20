<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
<!-- Copyright (c) 2026 David Behnke -->

# 016. Computer-tethered radio: the computer is the user interface, the on-device web pages go

| | |
|---|---|
| Status | Proposed |
| Date | 2026-12-19 |
| Decides | Where the remote user interface lives, what the radio must offer a computer, and that the on-device web pages are removed once the computer path replaces them. Item 132 (computer-tethered radio, phase 1) |

Decisions marked "Owner" are the owner's. Everything else, the phase split and the removal scope included, is
proposed and left to the owner in the [open questions](#open-questions).

## Context

The radio serves web pages itself. `CONFIG_NET_HTTP` is an HTTP server on the radio's IP link.
`CONFIG_NET_WEBCTL` adds the front panel page and the `/ws` WebSocket (`core/net/webctl.c`,
`core/net/webctl_assets/`, [tcp-services.md](../../spec/tcp-services.md) 5 and 5.1). In Crucible the front panel
page is on for one radio only (`config/crucible.mk`), because it costs about 15 KB of flash and the other radios
cannot spare it. `CONFIG_NET_HTTP` stays on for every radio.

The IP link is the USB network personality on a radio with a USB data port. On a radio with no USB data port
(the HR_C7000 platform) it is PPP on the serial host port (`CONFIG_NET_PPP`, on by default there). The HTTP server
and every service that rides the link therefore also run on those UART radios.

This is the wrong place for a user interface:

1. **Flash.** The pages, the WebSocket framing, the screen encoder and the HTTP server take flash that DMR, YSF, M17
   and the other modes need.
2. **A radio cannot be a secure public server.** A remote user needs sign-in, encryption and rate limits. A small
   TCP stack on a radio gives none of them. Today the radio relies on a host-only rule (keys and PTT only from the
   computer it is plugged into) and on `Origin` and `Host` checks.
3. **A computer has what the radio lacks.** It has a real display, a keyboard, a sound card, storage, a network and
   an update path.

The owner (Dave) decided on 2026-12-19:

- Remove the on-device web pages to free flash space.
- The computer side is the new home for the user interface.
- Everything the radio can do is reachable from the computer app, through a function API.
- Phase 1 is CAT control, the audio stream, the screen and button path and the function API. The owner confirmed
  this scope on 2026-12-19: the screen, the button presses and the function API are in phase 1.
- The computer app itself is a later phase.
- Remote users reach the computer app, not the radio.
- Phase 1 is not possible on the DM-32UV, at least not on the DM-32: it has no USB data port. The DM-32UV drops out
  of phase 1. This replaces the same day's earlier choice of the DM-32UV as the first bench radio.
- The MD-9600 is the first bench radio (owner, 2026-12-19).

The design basis is [usb-audio.md](../../spec/usb-audio.md): CAT over the USB serial port, a UAC1 sound card, half
duplex, a PTT watchdog. Two sections bind this record:

- Section 2 (audio paths per radio). What a radio can feed to the host and take from it differs per radio family.
  The family on a UART programming cable is listed there as "HR_C7000 without USB", with FM audio paths "plausible,
  unverified".
- Section 6 (behavior and safety). Local PTT wins over host PTT, emergency always wins, and host PTT is refused when
  the radio refuses any transmission. Each host PTT source has a watchdog: CAT `TX;` unkeys after 5 s with no
  traffic, and the radio's own TOT applies on top. Line PTT (RTS and DTR) is honored only while the host has the
  audio interface streaming, or the port open with DTR in a CAT session. It is armed only when the "serial PTT"
  setting is on and no MMDVM or CPS session is active.

**Why the DM-32UV dropped out.** The DM-32UV has no USB data port: `platform/hrc7000/config.mk` sets
`CONFIG_USB ?= n` and `BOARD_UNSUPPORTED += USB`, and the host link runs on the programming cable's UART at 115200
baud. A UAC1 sound card, which usb-audio.md bases phase 1 on, needs `CONFIG_USB`. Uncompressed 8 kHz PCM needs about
17.6 KB/s each way. The UART carries about 11.5 KB/s each way, which is why `boards/dm32/config.mk` marks `NET_USRP`
as not written. The same holds for every radio on this platform. CAT over the UART is possible. The owner has decided
only the DM-32UV drop. What the other radios on this platform get, in phase 1 or later, is open question 1.

**Why the MD-9600.** Facts from `docs/spec/hardware-md9600.md` (sections 15 and 19.9) and
usb-audio.md 7:

| Fact | State |
|---|---|
| USB is OTG_FS on PA11 and PA12, mini-USB on the rear, straight to the MCU with no UART bridge | Stated in the hardware page |
| VBUS sensing must be off, because PA9 is the microphone and GPS supply switch | Marked unverified in the hardware page |
| FM receive audio is on PC3 (the discriminator, ADC IN13) | Marked unverified in the pin tables. Later sections record bench levels for the `NET_USRP` path |
| FM transmit is PWM on PC8 into the microphone input | Marked unverified in the early pin tables and checked in the section 19 pin table. Later sections record bench deviation for the `NET_USRP` path |
| CAT and the sound card need 9 to 11 KB of flash and 3 KB of RAM (usb-audio.md 7, phase 3). The screen and button path and the function API cost more, not yet estimated (open question 11). Room is open question 15 | MD-9600 flash is tight (open question 15; `CRUCIBLE.md`, MD-9600 default image flash drops; Quick Watch and M17 fit the 720 KB app region only with features off) |

**RAM and the audio paths are not in the flash figure.** `config/crucible.mk` turns `CONFIG_NET_USRP` off on the
STM32F4 radios, the MD-9600 included, because M17 runs at the edge of their RAM (the same list measured main RAM -8 KB
and flash -31 KB). Two consequences for phase 1 on the MD-9600:

- RAM, not only flash, may limit phase 1. usb-audio.md 7 gives 3 KB of RAM for its phase 3 (CAT and the sound card)
  and 5.6 KB for the USRP path. usb-audio.md 7 also gives 4.5 KB of flash for the USRP path (phase 2) and 1 to 2 KB
  of flash and 0.5 KB of RAM for its audio router (phase 1). All of these are STM32F405 estimates, not MD-9600
  measurements.
- The MD-9600's FM audio paths on PC3 (receive) and PC8 (transmit) are compiled with `NET_USRP`
  (`docs/spec/hardware-md9600.md` 19). Their flash is not in the 717,764 B default image, so it comes on top of the
  9 to 11 KB. It is not measured here.

## Decision

1. **The computer is the user interface.** The radio is a tethered device with a defined control surface. The user
   interface for remote and desktop use is a computer app. The app is a later phase. (Owner; the wording is proposed.)
2. **The radio offers these paths to the computer.** (Owner; the screen and buttons are in phase 1, 2026-12-19.)

   | Path | What | Basis |
   |---|---|---|
   | CAT control | Frequency, channel, zone, mode, squelch, PTT and status over the host's serial port | usb-audio.md 4.1, 6.4 |
   | Audio | Half-duplex audio to and from the computer. While the radio is tethered, the computer's audio replaces the microphone and the speaker | usb-audio.md 5.2, 5.3 for the transport where it is USB (the transport on a radio with no USB data port is open question 1); this record **changes** 5.1 (the microphone is replaced only while host PTT is keyed), 6.2 (local PTT switches the source back to the microphone) and 6.5 (the speaker keeps playing) |
   | Screen and buttons | The screen contents and the keys, the knob and PTT, reachable from the computer | Section "What the web pages do today" |

3. **Everything the radio can do is reachable from the computer app.** This needs a function API: one named
   operation for each thing the radio does, with the same refusals the radio's own UI gives. A feature that exists
   only on the radio's keys is a gap in the API. The screen and button path is the fallback that makes the API
   total while the named functions grow. (Owner; the wording is proposed.)
4. **Phase 1 is CAT control, the audio stream, the screen and button path and the function API.** The computer app is
   not in phase 1. (Owner, 2026-12-19. The phases after 1 are proposed.)
5. **Remote users reach the computer app, not the radio.** The radio is never exposed beyond the computer it is
   plugged into. The computer app is where remote access, sign-in and encryption live. (Owner; "never exposed
   beyond the computer" is proposed wording.)
6. **The on-device web pages are removed once the computer path does what they do.** The pages stay in the tree until
   then. (Owner; the gate is proposed.) Whether the HTTP API goes with the pages, and how the removal is gated, are open questions 5 to 7.
7. **The safety rules of usb-audio.md 6 are not relaxed.** Local PTT wins, emergency always wins, host PTT obeys
   every refusal the radio has, and each host PTT source has its watchdog. The computer is not trusted to unkey the
   radio. The screen and button path keeps today's PTT limits: 4 s per press, a 3 minute limit, and a key released
   after 10 s. How a remote user's link loss reaches the radio is open question 3.
8. **The MD-9600 is the first bench radio.** (Owner, 2026-12-19.) The DM-32UV is not a bench radio for phase 1
   (owner, 2026-12-19). The record names no other radio.

## What the web pages do today

The list comes from reading `core/net/http.c`, `core/net/webctl.c`, `core/net/radio_ctl.c` and
`core/net/webctl_assets/index.html` on `releases/0.16`. Every row is something the computer path must cover, or the
owner must decide to drop, before the pages go. Rows 1, 3 to 8, 11, 12 and 14 are phase 1. Rows 9 and 10 belong to the computer app. Rows 2, 13, 15 and 16 are not
phase 1: they are open questions 5 and 8, the debug link, and the pages' removal.

| # | Function | Where it is today | Moves to |
|---|---|---|---|
| 1 | Status: state (idle, rx, tx, tx_denied), version, uptime, channel, zone and position, frequency, mode, signal, battery, codeplug edit count | `/status`, and the status frame on `/ws` | CAT status (phase 1) |
| 2 | Status read by any web page on the host (`/status` allows any origin) | `http.c` (`cors_any`) | The computer app; see open question 8 |
| 3 | Zone and channel select and step | `/ws` requests `select?zone=`, `step?channel=`, `step?zone=` (`radio_ctl.c`) | CAT (phase 1) |
| 4 | Keys down and up, any key of the keymap, one at a time | `/ws` `d<bit>` and `u<bit>`, released after 10 s | Screen and button path (phase 1) |
| 5 | Knob turns | `/ws` `e<n>` | Screen and button path (phase 1) |
| 6 | PTT from the page (4 s, repeated every 2 s, 3 minute limit) | `/ws` `d<ptt bit>` | CAT `TX` and audio PTT (phase 1) |
| 7 | Receive audio to the page (8 kHz PCM16, 20 ms frames, needs `CONFIG_NET_USRP`) | `/ws` `a1` and `a0` | Audio path (phase 1) |
| 8 | Live screen as changed rows, with the palette | `/ws` `s1` and `s0`; `/api/screen.bmp` as a still | Screen and button path (phase 1) |
| 9 | The radio's front panel drawing, with clickable keys and the hand mic | `webctl_assets/` (`/radio.svg`, `/mic.svg`, `/keys.json`) | The computer app (phase 2, proposed) |
| 10 | Keyboard shortcuts to keys | the page's script | The computer app (phase 2, proposed) |
| 11 | Board GPS fixes to the host | `/ws` `gps`, one frame per GPS second | CAT or the function API (phase 1); see open question 9 |
| 12 | Change notice for control apps (`status?changes`) | `/ws` | The function API (phase 1) |
| 13 | Debug link view sections as JSON | `/api/view` | The debug link, which stays |
| 14 | APRS-IS client settings and state | `/api/aprsis` (`CONFIG_NET_APRSIS`) | The function API (phase 1); see open question 9 |
| 15 | Switch the USB personality from network back to serial, so a tool can use the serial port | `/api/usb?mode=serial` (`CONFIG_USB_SERIAL_REQUEST`) | Open: the flasher uses it today; see open question 5 |
| 16 | Plain status table and screen image at `/` when the front panel page is not built | `http_assets/index.html` | Not needed once the app exists |

The front panel page (rows 4 to 10) exists in Crucible on the MD-9600 only. Adjacent services that share the IP link
but are **not** web pages: KISS over TCP, rigctld, TFTP codeplug and ID database transfer, mDNS, SNMP, the APRS-IS
client and USRP. This record does not remove them (open question 9).

## Alternatives considered

| Alternative | Why not |
|---|---|
| Keep the web pages and add CAT and audio | Keeps the flash cost, and a public-facing server stays on a radio with no security stack |
| Make the web pages smaller | The page is already about 6.9 KB minified and compressed. The cost is the server, the WebSocket framing and the screen encoder, which a smaller page does not remove |
| Move the web server to the computer and keep the `/ws` protocol on the radio | Keeps the radio's TCP stack, WebSocket code and screen encoder. Only the files move, so most of the flash stays |
| Network only (USRP and rigctld, no sound card) | For a radio with a USB data port, the sound card is what every desktop program already understands. The recommendation for CAT plus UAC1 is at the end of usb-audio.md 4.1 |

## Consequences

**For the radio:**

- Flash comes back where `CONFIG_NET_WEBCTL` is on. In Crucible that is one radio today (about 15 KB). Removing
  `CONFIG_NET_HTTP` as well, if the owner decides so (open question 5), touches every radio with the IP link,
  including the UART radios that run it over PPP.
- Phase 1 spends flash and RAM on CAT, audio, the screen and button path and the function API. usb-audio.md 2.1
  estimates 12 to 18 KB for its whole audio design. usb-audio.md 7 gives 9 to 11 KB of flash and 3 KB of RAM for its
  phase 3, which covers CAT, line PTT and the sound card only. The screen and button path and the function API come
  on top, and their cost is not yet estimated (open question 11). Which MD-9600 features come out to make room is
  open question 15.
- On the MD-9600 RAM may limit phase 1 as much as flash does: usb-audio.md 7 gives 3 KB of RAM for CAT and the sound
  card and 5.6 KB for the USRP path, and `config/crucible.mk` keeps `NET_USRP` off on the STM32F4 radios for M17's RAM.
  The FM audio paths on PC3 and PC8 are compiled with `NET_USRP`, so their flash is not in the current image and
  comes on top of the 9 to 11 KB. The sound card's switch,
  `CONFIG_USB_AUDIO`, is planned and not yet in `config/features.mk`. A radio whose image is nearly full needs room
  made first, so phase 1 is judged by the flash it leaves, radio by radio.
- The radio has fewer parts to secure. The `Origin`, `Host` and `Sec-Fetch-Site` rules stay while `CONFIG_NET_HTTP` stays,
  and go with the server only if the owner removes it (open question 5). Removing the pages alone leaves the HTTP API
  and its browser rules.

**For users:**

- A user who opened the radio's page in a browser needs the computer app. Until the app exists there is no
  replacement for the front panel page, so the page stays until then.
- A remote user gets one place to sign in: the computer app. Its security is the computer's, not the radio's.

**For the project:**

- The function API becomes a contract. Each new radio feature gets its API operation, or the feature is not
  reachable from the computer.
- Tools that speak `/ws` today (`tools/rfoundry_ws.py`, `tools/rfoundry_gps.py`, `tools/ws_rig_control.html`, the
  `tests/hil/test_webctl_ctl.py` test, and any third-party control app) must move to the computer path before the
  removal.
- `docs/spec/tcp-services.md` 5 and 5.1 and the user guide pages that describe the web page change when the pages
  go, not before. This record changes usb-audio.md 5.1, 6.2 and 6.5 (decision 2); those edits go with phase 1.

## What is removed, and when

Nothing is removed by this record. It decides the direction.

| Step | What | When |
|---|---|---|
| 1 | Nothing. The pages stay | While the computer path is built |
| 2 | The on-device web pages: `CONFIG_NET_WEBCTL` goes off where it is on, then its code and `webctl_assets/` are deleted. The plain status page at `/` and the still image at `/api/screen.bmp` go too; both are built with `CONFIG_NET_HTTP` alone, so every radio with the IP link serves them. The owner decided to remove the on-device web pages; that these two are among them is proposed | When the computer path does everything the pages do, shown by a person on a bench radio and recorded in the bring-up record (`tools/bringup.py`). Host tests do not replace it |
| 3 | The HTTP API (`/status`, `/api/view`, `/api/aprsis`, `/api/usb`) and `CONFIG_NET_HTTP` | Not decided: open question 5 |

## Phase plan (proposed)

The owner fixed phase 1, including the screen, the button presses and the function API (2026-12-19), and that the
computer app comes later. The phase numbers after 1 are proposed.

| Phase | Content | Done when |
|---|---|---|
| 1 | CAT control (usb-audio.md 4.1, 6.4) and the half-duplex audio stream, with the PTT priority and watchdogs of section 6. The screen and button path and the function API. A reference client for tests. No computer app | The MD-9600, the first bench radio, is keyed and tuned from a computer, its audio is heard from and sent by the computer over USB, every function on the radio's keys has an API call or a button path, and every watchdog unkeys it in a test |
| 2 (proposed) | The computer app: the front panel, the screen, audio, the keyboard shortcuts, and the remote access path | A user drives the radio from the app alone |
| 3 (proposed) | Remove the web pages (step 2 above) | The gate in open question 7, and the owner's go |

Phase 1 reuses what is built: the host link's CAT recognizer plan and PTT arming
rules (usb-audio.md 6.3 and 6.4), rigctld's request path (`radio_ctl.c`, which already turns requests into the
radio core's own requests), and the `/ws` command set as the first draft of the function API.

## Open questions

1. **Radios with no USB data port.** The DM-32UV is out of phase 1 (owner, 2026-12-19; Context). The owner has decided
   nothing else about the radios on that platform, which have only the programming cable's UART. What do the other
   radios on it get?
   - In phase 1: (i) nothing; (ii) CAT only; (iii) CAT plus audio over the UART, by a path still to be designed
     (compressed audio, a faster baud rate, or usb-audio.md phase 5's serial USRP). The FM audio taps on these radios
     are "plausible, unverified" and need proving.
   - In a later phase: (a) CAT plus audio over the UART as in (iii); (b) CAT only, with audio only on radios that
     have a USB data port; (c) these radios keep their web pages (they run the HTTP server over PPP) and are left
     out of the removal.
2. **What a tethered radio is, and what ends it.**
   - What makes a radio tethered: the cable, an open audio stream, or a setting? What ends it?
   - **Decided (owner, 2026-12-19):** while the radio is tethered, the computer's audio replaces the microphone and
     the speaker (Decision 2). This changes usb-audio.md 6.2 and 6.5.
   - Open: may a setting let the speaker also play while tethered?
   - Open: local PTT still wins. What does it send while tethered: the computer's audio, or nothing?
   - What happens on a cable pull or a host suspend during transmit and during receive? Transmit must unkey. The
     speaker and the microphone must return.
   - What does VOX do while the computer replaces the microphone? VOX reads the microphone level, and it is on for
     the MD-9600. It could key the radio from the wrong source, or never.
   - What audio does an emergency transmission send while the microphone is replaced: the microphone, the
     computer's audio, or an alert tone? Emergency always wins (usb-audio.md 6.2).
3. **Remote access safety on the computer side.** The computer app is now the public door.
   - Sign-in, encryption, limits on who may transmit, and who is responsible for a station a remote user keys.
     The radio's rule "keys and PTT only from the host" moves to the app and must not be weakened.
   - **Remote link loss.** Every watchdog in usb-audio.md 6.3 watches the local computer. An app that keeps polling
     CAT or streaming audio holds the radio keyed after the remote user's link drops, until the TOT. How does a
     remote user's link loss unkey the radio, within what time, by a mechanism the radio enforces (a short CAT keying
     lease, for example)?
   - **Screen exposure.** A live screen shows a remote viewer whatever the radio shows (position, contacts, menus).
     Who may see it?
4. **Standalone use without a computer.** The pages work from a phone on the radio's IP link with no computer app.
   After this change, a radio with no computer has no remote interface. Is that acceptable, or does a small computer
   (a single-board computer on the link) count as the computer?
5. **Does the HTTP API go with the pages?** `/status`, `/api/view`, `/api/aprsis` and `/api/usb` are an API, not
   pages. Decision 6 removes the pages only. If `CONFIG_NET_HTTP` goes, every radio with the IP link is touched, the
   UART radios over PPP included. The flasher uses `/api/usb?mode=serial` to get a radio out of network mode before
   an update (`CONFIG_USB_SERIAL_REQUEST`; `CRUCIBLE.md` keeps `CONFIG_NET_HTTP` on for this). If the HTTP server
   goes, the flasher needs another way, or the radio boots into serial.
6. **Is a wait of one release between removing the pages and removing the HTTP API needed?** It would give users and
   third-party tools time to move.
7. **What counts as parity?** The front panel page exists in Crucible on the MD-9600 only, the first bench radio.
   Parity there is shown against that page and the function table above. Does the owner want anything more, such as a
   second radio that has no page?
8. **Third-party use of `/status` and `/ws`.** `/status` is readable by any web page on the host, and control apps
   such as takRF use `/ws` with `status?changes`. Do these users move to CAT and the function API, and is a
   compatibility period needed?
9. **The other network services.** KISS over TCP, rigctld, TFTP, mDNS, SNMP, the APRS-IS client and USRP
    are not web pages. rigctld, KISS and SNMP still listen on the host link. Which stay on the radio, and which does
    the computer path replace? The APRS-IS settings (`/api/aprsis`) and the GPS stream (`gps`) are web-side today and
    need a new home.
10. **One audio path for DMR and FM.** usb-audio.md 5.5 and 5.6 treat FM and DMR audio differently. Is phase 1
    analog FM only, with DMR as a later step (usb-audio.md phase 4)?
11. **Transport and cost of the screen, button and function API path.** Which transport carries it (a second serial
    protocol, a USB class, or the CAT port), and what does it cost in flash and RAM? The cost is not estimated and
    must be before phase 1 starts, because it adds to the 9 to 11 KB above.
12. **Which function API operations a remote user may use.** The function API reaches every operation, including
    codeplug and settings writes, privacy keys, update mode and resets. Which of them does the computer app allow a
    remote user, and which stay with the local user only?
13. **What arms key injection, CAT transmit and function API operations over the serial port.** usb-audio.md 6.3 arms
    line PTT only (the "serial PTT" setting, no MMDVM or CPS session). What arms the screen and button path's key
    injection, CAT `TX` and the function API on the host link, so that a CPS or MMDVM session, or a stray program on
    the port, cannot press keys, key the radio or run an operation?
14. **Phases 2 and 3.** This record proposes the computer app as phase 2 and the pages' removal as phase 3. Does the
    owner confirm the order, or change it?
15. **Which features come out of the MD-9600 image to make room for phase 1.** This is the owner's call; the list
    gives candidates, not a choice. The owner weighs RAM as well as flash.
    - **Flash.** The MD-9600 default image was 717,764 B with 19,516 B free in the 737,280 B app region on
      2026-12-19, with Quick Watch on (`docs/feature-matrix.md`, Quick Watch row). CAT and the sound card need 9 to
      11 KB, and the screen, button and function API cost is not estimated. The FM audio paths on PC3 and PC8 are
      compiled with `NET_USRP`, which is off on this radio, so their flash is not in the 717,764 B and comes on top.
      It is not measured.
    - **RAM.** `config/crucible.mk` keeps `NET_USRP` and other network services off on the STM32F4 radios so M17 has
      RAM (main RAM -8 KB and flash -31 KB measured for that list). usb-audio.md 7 gives 3 KB of RAM for CAT and the
      sound card and 5.6 KB for the USRP path. Turning features off for flash may not free the RAM phase 1 needs, and
      the screen, button and function API RAM is not estimated.
    - **Which figures are MD-9600 data.** The Quick Watch size is the difference between the matrix row's two
      MD-9600 images, 717,764 B and 701,468 B: 16,296 B. The table row that starts with `TONE_SEARCH` and ends with `CRASH_SCREEN`
      has MD-9600 sizes, as GCC 15.2 measured them. Every other figure below is the matrix's DM-1701 column (the same
      STM32F4 platform) and is not measured on the MD-9600. No build was made for this record.

    | Candidate | State on the MD-9600 default image | Bytes | What leaving it out costs |
    |---|---|---|---|
    | `QUICK_WATCH` | On | 16,296 (MD-9600) | The Quick Watch views and five slots, added in 0.16 |
    | `M17` | On | 27,712 (DM-1701) | M17 voice calls |
    | `YSF` | On | 26,100 (DM-1701) | YSF DN, VW and V/D mode 1 |
    | `NXDN` | On | 10,512 (DM-1701) | NXDN calls |
    | `APRS_AFSK` | On | 23,956 (DM-1701) | APRS over FM, and with it KISS over TCP and APRS-IS (positions by DMR stay) |
    | `SATELLITE_TLE` with `CLOCK` | On | 28,184 and 3,660 (DM-1701) | Satellite tracking and its clock |
    | `NET_HTTP` | On | 20,304 (DM-1701) | The status page, the HTTP API and the flasher's `/api/usb` (open question 5) |
    | `NET_WEBCTL` | On (this radio only) | 14,908 (DM-1701), about 15 KB in `config/crucible.mk` | The front panel page. Its removal is the goal of this record. Under the proposed gate (parity first) it cannot fund phase 1 |
    | Board revision drivers `MD9600_V1V3`, `V4`, `V5` | On | not measured | One image runs on every board revision. Turning revisions off gives a smaller image for one board |
    | `TONE_SEARCH`, `RSSI_GRAPH`, `ZONE_PRIORITY`, `SIG_TONES`, `GPS_SKY` with `GPS_UTM`, `TASK_STACKS`, `CRASH_SCREEN` | Already off | 1,548, 1,912, 1,080, 4,720, 6,892, 928, 3,976 (MD-9600) | Already dropped (`boards/md9600/config.mk`); nothing more to take |
    | `VOICE_PROMPTS`, `MIC_TEST`, `MDC1200` | Already off | 8,376, 4,340, 1,268 (DM-1701) | Already dropped; nothing more to take |

    The owner decides which candidates go, and whether the hotspot image's different feature set affects the choice.
16. **Can host software change the limits the safety model rests on?** The function API reaches settings writes. May
    host-side writes change the TOT, TX inhibit or power limits, so that a host program lengthens or turns off the
    TOT, clears TX inhibit or raises power before it keys? Decision 7 falls back on the TOT, so this decides whether
    host PTT has a hard limit.
17. **A local stop.** Local PTT takes a transmission over, but nothing says a person at the radio can end a host or
    remote transmission, or the tether itself, from the radio's own keys. Should there be one?
18. **Receive audio and privacy.** Question 3 covers who may see the screen. Who may hear receive audio, which
    includes calls the radio decrypted with its privacy keys?
19. **Unattended high-power transmit.** The first bench radio is a mobile. A remote user could key it with nobody
    present. What duty cycle and power limits apply to remote transmit, and does it need someone at the radio?

## Not verified

- Flash numbers are from `config/crucible.mk` (about 15 KB for the page), `docs/feature-matrix.md` and usb-audio.md
  2.1 and 7. No build was
  made for this record, and no radio was touched.
- The table of what the pages do comes from reading the code on `releases/0.16`. A function that only shows up at run
  time on a radio is not in it. The review of this record should look for any such function.
- The MD-9600's free RAM is not stated or measured anywhere in this record.
- Whether phase 1 fits the flash of each radio is not known. The screen, button and function API cost has no
  estimate. Both are measured when phase 1 is built.
- The MD-9600 facts above come from the hardware page and were not rechecked on a radio. VBUS sensing off is marked
  unverified there. PC3 is marked unverified in the pin tables, with bench levels in section 19.9. PC8 is marked
  unverified in the early pin tables and checked in the section 19 pin table.
