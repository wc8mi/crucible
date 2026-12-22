<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
<!-- Copyright (c) 2026 David Behnke -->

# 016. Computer-tethered radio: the computer is the user interface, the on-device web pages go (the status page stays on serial-only radios)

| | |
|---|---|
| Status | Proposed; targets 0.17 |
| Date | 2026-12-19; the owner's answers to the open questions are dated 2026-12-22 |
| Decides | Where the remote user interface lives, what the radio must offer a computer, and that the on-device web pages are removed once the computer path replaces them, except the status page on the serial-only radios (question 31). Item 132 (computer-tethered radio, phase 1) |

Every decision in this record is the owner's (Dave), except where it is marked as this record's own. Those made on 2026-12-19 are in the Context and the Decision
section. The owner answered the 19 questions of the earlier draft on 2026-12-22. The same day the owner decided the plain
status page and `/api/screen.bmp` (recorded inside answer 5, not as a numbered answer), and four points a review found
(answers 20 to 23). The answers are in
[Answers to the earlier open questions](#answers-to-the-earlier-open-questions), numbered 1 to 23. A later review found
more points. They are questions 24 to 62. The owner decided every one on 2026-12-22 (questions 31, 32 and the two sentences of 41
earlier the same day, the rest by taking the recommended choice of each). None of 24 to 62 is open. The decisions are
under each question, in "Questions 24 to 62". Later picks of the same day: the local mark replaces the hello for a
standard CAT session (53, 61); rigctld, USRP, KISS over TCP, the page PTT, the debug link PTT and its transmitting data commands, and the DMR IP
gateway's transmit cannot key in phase 1 at all, in every phase 1 image (22, 58, 50); arming, the hello and the mark are built only in the flag build (answer 22);
the local mark and the re-arm press are never tier, so an injected key cannot give them (20, 22, 36); polling counts for a local session's host-silence timeout (30); every new hello needs a person at
the radio to re-arm (36); a local-marked session is armed and tethered (Terms); the radio does not check the transmit
right, the app does (48, 50). The values of four parameters (the session timeout, the pairing code length, the attempt
count and the minimum pause between host keyings) are not chosen yet; the owner chooses them in the spec.
The work targets 0.17, which is cut after 0.16 releases. No code is written for this record before then.

**Terms.** In this record "armed" is the state of answer 13: the "Computer control" setting is on and either the hello
handshake is done (an app session) or the owner has set the local mark at the radio (a standard CAT session, where the
mark replaces the hello). "Tethered" is used for the same state. A local-marked session is armed and tethered, so
computer audio, the answer 16 write limits, the answer 20 blanking, the debug link blocks, the on-screen indicator and
the one-session binding (question 40) apply to it. Every disarm also clears the mark: host silence, a long Back,
`/api/usb` (question 49), the start of a CPS or MMDVM session, a cable pull, a restart (question 34) and port close
(question 40; a re-plug closes the port). The owner decided this on 2026-12-22, so that a local-marked session cannot
arm itself again without a person. The mark and the re-arm press are given at the radio, never by an injected key
(`/ws`, debug link or button path): they are in the never-over-the-tether tier (answers 20 and 22, question 36). The mark
is set at the radio after the host has opened the port, because it binds to that open port (this record's reading). The owner decided on 2026-12-22 that armed and tethered are one state (question 53).

ADRs 014 and 015 are on other branches (015 is on `releases/0.16`) and are not on `main`, so this record is 016.

**Where the figures come from.** This record is based on `main`. Several figures it uses exist only on
`origin/releases/0.16` (figures read at `ca597187c`, committed 2026-12-20; the tip is now `18d54cbfc`, and the files cited here did not change between them), not on `main`: the MD-9600 image size
and free bytes (717,796 B, 19,484 B, 701,500 B, the 16,296 B Quick Watch size; the azimuth GCC 15.2 gate of
2026-12-20, commit `0ddac7164`, which replaced the 2026-12-19 figures), the Quick Watch row of `docs/feature-matrix.md`, the GCC 15.2
MD-9600 sizes, the list of features already off in `boards/md9600/config.mk`, and the flash-drops row of
`CRUCIBLE.md`. A figure marked "(0.16)" below is one of these. `main` has none of them (the 720 KB app region is 737,280 B), and the Quick Watch switch
does not exist there. The figures are inputs for the measurement in answer 11, not facts about `main`.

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
  setting is on and no MMDVM or CPS session is active. This record's own reading, not an owner answer: this record does not change that setting. Line PTT of a
  local-marked CAT session, and of a remote one, still needs it on, and "Computer control" and the local mark or the
  hello are further conditions.

**Why the DM-32UV dropped out.** The DM-32UV has no USB data port: `platform/hrc7000/config.mk` sets
`CONFIG_USB ?= n` and `BOARD_UNSUPPORTED += USB`, and the host link runs on the programming cable's UART at 115200
baud. A UAC1 sound card, which usb-audio.md bases phase 1 on, needs `CONFIG_USB`. Uncompressed 8 kHz PCM needs about
17.6 KB/s each way. The UART carries about 11.5 KB/s each way, which is why `boards/dm32/config.mk` marks `NET_USRP`
as not written. The same holds for every radio on this platform. CAT over the UART is possible. The owner decided
the DM-32UV drop on 2026-12-19. The owner's answer for the other radios on this platform is answer 1.

**Why the MD-9600.** Facts from `docs/spec/hardware-md9600.md` (sections 15 and 19.9) and
usb-audio.md 7:

| Fact | State |
|---|---|
| USB is OTG_FS on PA11 and PA12, mini-USB on the rear, straight to the MCU with no UART bridge | Stated in the hardware page |
| VBUS sensing must be off, because PA9 is the microphone and GPS supply switch | Marked unverified in the hardware page |
| FM receive audio is on PC3 (the discriminator, ADC IN13) | Marked unverified in the pin tables. Later sections record bench levels for the `NET_USRP` path |
| FM transmit is PWM on PC8 into the microphone input | Marked unverified in the early pin tables and checked in the section 19 pin table. Later sections record bench deviation for the `NET_USRP` path |
| CAT and the sound card need 9 to 11 KB of flash and 3 KB of RAM (usb-audio.md 7, phase 3). The screen and button path and the function API cost more, not yet estimated (answer 11). Room is answer 15 | MD-9600 flash is tight (answer 15). On `releases/0.16` the `CRUCIBLE.md` Voice prompts row says Quick Watch and M17 fit the 720 KB app region (737,280 B, the same region) only with voice prompts off, and its MD-9600 default image flash drops row lists the other drops and keeps digital modes and Satellite on; `main` has neither |

**RAM and the audio paths are not in the flash figure.** `config/crucible.mk` turns `CONFIG_NET_USRP` off on the
STM32F4 radios, the MD-9600 included, because M17 runs at the edge of their RAM (the same list measured main RAM -8 KB
and flash -31 KB). Two consequences for phase 1 on the MD-9600:

- RAM, not only flash, may limit phase 1. usb-audio.md 7 gives 3 KB of RAM for its phase 3 (CAT and the sound card)
  and 5.6 KB for the USRP path. usb-audio.md 7 also gives 4.5 KB of flash for the USRP path (phase 2) and 1 to 2 KB
  of flash and 0.5 KB of RAM for its audio router (phase 1). All of these are STM32F405 estimates, not MD-9600
  measurements.
- The MD-9600's FM audio paths on PC3 (receive) and PC8 (transmit) are compiled with `NET_USRP`
  (`docs/spec/hardware-md9600.md` 19). Their flash is not in the 717,796 B (0.16) default image, so it comes on top of the
  9 to 11 KB. It is not measured here.

## Decision

1. **The computer is the user interface.** The radio is a tethered device with a defined control surface. The user
   interface for remote and desktop use is a computer app. The app is a later phase (phase 2). (Owner, 2026-12-19.)
2. **The radio offers these paths to the computer.** (Owner, 2026-12-19; the details are in the answers of
   2026-12-22.)

   | Path | What | Basis |
   |---|---|---|
   | CAT control | Frequency, channel, zone, mode, squelch, PTT and status over the host's serial port | usb-audio.md 4.1, 6.4 |
   | Audio | Half-duplex analog FM audio to and from the computer (answer 10). While the radio is tethered, the computer's audio replaces the microphone and the speaker (answer 2) | usb-audio.md 5.2, 5.3 for the transport where it is USB. This record **changes** 5.1 (today: host audio replaces the microphone only while host PTT is keyed; becomes: the same, while the radio is tethered), 6.2 (today: local PTT switches the source back to the microphone; becomes: it also cuts the computer audio for that transmission, and VOX, a PTT source there, is off while tethered), 6.3 (see the note below the table) and 6.5 (today: the speaker keeps playing; becomes: it is silent while tethered) |
   | Screen and buttons | The screen contents and the keys, the knob and PTT, reachable from the computer | Section "What the web pages do today"; transport in answer 11 |

**The usb-audio.md 6.3 change.** Today CAT `TX;` unkeys after 5 s without traffic and line PTT follows the audio
stream. The 2 s keying lease of answer 21 covers every host PTT source for remote keying only, so it does not cover a
local CAT `TX`. The computer's own sessions keep the 5 s watchdog (question 32, DECIDED by the owner, 2026-12-22).
Local line PTT keeps the 1 s stream-stop watchdog (question 60). Every key is remote unless the owner marks a session
local at the radio (question 61). The hello is needed before any host PTT (question 53), and the local mark replaces
the hello for that session: a standard CAT or RTS program may key once the owner has marked its session local at the
radio. The pairing code and the 2 s lease apply to remote keys and app sessions. A local-marked session is armed and
tethered, and the one-session binding applies to it too (Terms). An app session can also be marked local (question 62
implies it); it still needs the hello, because the mark replaces the hello only for a standard CAT session (this
record's reading). For host
silence (answer 13), polling counts toward the timeout for a local session, and hold-key or paired-app traffic counts
for a remote one (question 30).

3. **Everything the radio can do is reachable from the computer app, through a function API.** The API has one named
   operation for each thing the radio does, with the same refusals the radio's own UI gives. A feature that exists
   only on the radio's keys is a gap in the API. The screen and button path is the fallback that makes the API
   total while the named functions grow. The path does not reach the never-over-the-tether tier or the limits of
   answer 16 (answer 20, decided by the owner, 2026-12-22). Each operation has a flag, and the operations are in tiers (answer 12).
   (Owner, 2026-12-19 and 2026-12-22.)
4. **Phase 1 is CAT control, analog FM audio, the screen and button path and the function API.** The computer app is
   not in phase 1. Phase 1 targets 0.17. (Owner, 2026-12-19; phase order confirmed 2026-12-22, answer 14.)
5. **Remote users reach the computer app, not the radio.** The radio is never exposed beyond the computer it is
   plugged into. The computer app is where remote access, sign-in, encryption and per-user rights live (answer 3).
   (Owner, 2026-12-19 and 2026-12-22.)
6. **The on-device web pages are removed once the computer path does what they do.** The front panel page goes
   (`CONFIG_NET_WEBCTL`, MD-9600 only) after parity (answer 7). The status page stays on the serial-only radios
   (question 31). The HTTP server (`CONFIG_NET_HTTP`) and its API stay
   (answer 5). (Owner, 2026-12-19 and 2026-12-22.)
7. **The safety rules of usb-audio.md 6 are not relaxed.** Local PTT wins, emergency always wins, host PTT obeys
   every refusal the radio has, and each host PTT source has its watchdog. The computer is not trusted to unkey the
   radio. A radio-enforced keying lease of about 2 s for remote keying (answers 3 and 21), a local stop (answer 17), limits on host writes while
   armed (answer 16) and the arming rules (answer 13) add to them. (Owner, 2026-12-19 and 2026-12-22.) This record
   carries over from tcp-services.md 5.1 the button path's PTT limits of 4 s per press, a 3 minute limit and a key
   released after 10 s. The owner decided on 2026-12-22 that the 2 s lease covers every host PTT source, for remote
   keying only, and that the stricter limit wins for a remote key (answer 21). The owner also decided on 2026-12-22 that the computer's own
   sessions keep the 5 s CAT watchdog and the lease applies to remote keying only (question 32). On 2026-12-22 the owner also decided that the computer's own sessions keep the button path's 4 s, 3 minute and 10 s
   limits (question 62), that local line PTT keeps the 1 s stream-stop watchdog (question 60), and that every key is
   remote unless the owner marks a session local at the radio (question 61).
8. **The MD-9600 is the first bench radio.** The DM-32UV is not a bench radio for phase 1. (Owner, 2026-12-19.) The
   record names no other radio.

## What the web pages do today

The list comes from reading `core/net/http.c`, `core/net/webctl.c`, `core/net/radio_ctl.c` and
`core/net/webctl_assets/index.html`. The files read are the same on `main`, except one line of `http.c`, so the table holds on `main`. Every row is something the computer path must cover, or the
owner must have dropped, before the pages go. Rows 1, 3 to 8, 11, 12 and 14 are phase 1. Rows 9 and 10 belong to the computer app (phase 2). Rows 2, 13 and 15 stay
as they are (answers 5 and 8), and row 16 is a page (see the note under the table).

| # | Function | Where it is today | Moves to |
|---|---|---|---|
| 1 | Status: state (idle, rx, tx, tx_denied), version, uptime, channel, zone and place in the zone (`pos`, not a location), frequency, mode, signal, battery, codeplug edit count | `/status`, and the status frame on `/ws` | CAT status (phase 1) |
| 2 | Status read by any web page on the host (`/status` allows any origin) | `http.c` (`cors_any`) | Stays: `/status` keeps working (answer 8) |
| 3 | Zone and channel select and step | `/ws` requests `select?zone=`, `step?channel=`, `step?zone=` (`radio_ctl.c`) | CAT (phase 1) |
| 4 | Keys down and up, any key of the keymap, one at a time | `/ws` `d<bit>` and `u<bit>`, released after 10 s | Screen and button path (phase 1) |
| 5 | Knob turns | `/ws` `e<n>` | Screen and button path (phase 1) |
| 6 | PTT from the page (4 s, repeated every 2 s, 3 minute limit, today) | `/ws` `d<ptt bit>` | CAT `TX` and audio PTT (phase 1). The page stays as a web page for status and screen, but its PTT cannot key in phase 1: it has no hold-key and cannot be marked local (answer 22) |
| 7 | Receive audio to the page (8 kHz PCM16, 20 ms frames, needs `CONFIG_NET_USRP`) | `/ws` `a1` and `a0` | Audio path, analog FM only (phase 1, answer 10). `CONFIG_NET_USRP` is off on the MD-9600, the only radio with the page, so parity (answer 7) is measured against a page that has no audio there |
| 8 | Live screen as changed rows, with the palette | `/ws` `s1` and `s0`; `/api/screen.bmp` as a still | Screen and button path (phase 1). `/api/screen.bmp` stays as a fallback (owner, 2026-12-22) |
| 9 | The radio's front panel drawing, with clickable keys and the hand mic | `webctl_assets/` (`index.html`; `/radio.svg`, `/mic.svg` and `/keys.json` are made by `tools/gen_webctl_assets.py`) | The computer app (phase 2) |
| 10 | Keyboard shortcuts to keys | the page's script | The computer app (phase 2) |
| 11 | Board GPS fixes to the host | `/ws` `gps`, one frame per GPS second | CAT or the function API (phase 1, answer 9) |
| 12 | Change notice for control apps (`status?changes`) | `/ws` | The function API (phase 1) |
| 13 | Debug link view sections as JSON | `/api/view` | Stays: the debug link keeps it |
| 14 | APRS-IS client settings and state | `/api/aprsis` (`CONFIG_NET_APRSIS`) | The function API (phase 1, answer 9) |
| 15 | Switch the USB personality from network back to serial, so a tool can use the serial port | `/api/usb?mode=serial` (`CONFIG_USB_SERIAL_REQUEST`) | Stays: the flasher keeps it (answer 5) |
| 16 | Plain status table and screen image at `/` when the front panel page is not built | `http_assets/index.html` | Removed with the pages in phase 3 (owner, 2026-12-22; radios with no USB data port keep the status page: question 31, DECIDED by the owner, 2026-12-22) |

The front panel page (rows 4 to 10) exists in Crucible on the MD-9600 only. Adjacent services that share the IP link
but are **not** web pages: KISS over TCP, rigctld, TFTP codeplug and ID database transfer, mDNS, SNMP, the APRS-IS
client and USRP. This record removes none of them in phase 1 (answer 9). From phase 1 their transmit paths are blocked: rigctld, USRP,
KISS over TCP and the DMR IP gateway cannot transmit (answer 22). They keep running for receive and for commands that
do not key.

The plain status page at `/` (row 16) and the still image at `/api/screen.bmp` (row 8) are built with `CONFIG_NET_HTTP`
alone, so every radio with the IP link serves them. The owner's answer 5 is that the HTTP server and its API stay and
only the pages go. On 2026-12-22 the owner decided the two: the plain status page at `/` goes with the pages in
phase 3, and `/api/screen.bmp` stays, as an API call and a cheap fallback for the screen path. The status page
removal does not apply to the radios of answer 1: the owner decided on 2026-12-22 that they keep it (question 31).

## Alternatives considered

| Alternative | Why not |
|---|---|
| Keep the web pages and add CAT and audio | Keeps the flash cost, and a public-facing server stays on a radio with no security stack |
| Make the web pages smaller | The page is already about 6.9 KB minified and compressed. The cost is the server, the WebSocket framing and the screen encoder, which a smaller page does not remove |
| Move the web server to the computer and keep the `/ws` protocol on the radio | Keeps the radio's TCP stack, WebSocket code and screen encoder. Only the files move, so most of the flash stays |
| Network only (USRP and rigctld, no sound card) | For a radio with a USB data port, the sound card is what every desktop program already understands. The control recommendation (RTS/DTR PTT and CAT) is at the end of usb-audio.md 4.1, and the sound card transport is row (c) of usb-audio.md 4.4 |

## Consequences

**For the radio:**

- Flash comes back where `CONFIG_NET_WEBCTL` is on. In Crucible that is one radio today (about 15 KB). The HTTP
  server and its API stay (answer 5), so `CONFIG_NET_HTTP`, the UART radios' PPP link and the `Origin`, `Host` and
  `Sec-Fetch-Site` rules stay too.
- Phase 1 spends flash and RAM on CAT, audio, the screen and button path and the function API. usb-audio.md 2.1
  estimates 12 to 18 KB for its whole audio design. usb-audio.md 7 gives 9 to 11 KB of flash and 3 KB of RAM for its
  phase 3, which covers CAT, line PTT and the sound card only. The screen and button path and the function API come
  on top. The owner's answer is to measure first on the MD-9600, against the free 19.5 KB (0.16: 19,484 B free in
  the `releases/0.16` image, measured 2026-12-20; `main` has no such figure), before phase 1 builds anything (answers 11 and 15).
- On the MD-9600 RAM may limit phase 1 as much as flash does: usb-audio.md 7 gives 3 KB of RAM for CAT and the sound
  card and 5.6 KB for the USRP path, and `config/crucible.mk` keeps `NET_USRP` off on the STM32F4 radios for M17's RAM.
  The FM audio paths on PC3 and PC8 are compiled with `NET_USRP`, so their flash is not in the current image and
  comes on top of the 9 to 11 KB. The sound card's switch, `CONFIG_USB_AUDIO`, is planned and not yet in
  `config/features.mk`.
- Phase 1 builds behind a flag that is off in the default MD-9600 image (answer 15). No feature is removed without
  the owner's say. Arming, the hello and the local mark are built only in that flag build. The block of the transmit paths (below) is
  compiled in every phase 1 image, the default MD-9600 image and every other radio's phase 1 image included, except the bench and HIL test build that leaves the block out, which the owner allowed to combine with the arming flag, for bench and HIL only, never in a release image.
- The radios with no USB data port get no arming, no computer audio and no page work in phase 1, and keep their web page. Their transmit services that exist (rigctld, KISS over TCP, the gateway, the debug link) stay blocked as in answer 22 (answer 1 says pages; the plain status page at `/` is the only page they have and stays on them: question 31, DECIDED by the owner, 2026-12-22).

**For users:**

- A user who opened the front panel page in a browser needs the computer app. Until the app exists there is no
  replacement for the page, so the page stays until parity as a web page for status and screen, and its PTT cannot key in phase 1 (answer 22). The block of the page PTT, rigctld, USRP, KISS over TCP,
  the gateway's transmit, and the debug link PTT and its transmitting data commands is compiled in every phase 1 image, except the bench and HIL test build that leaves the block out, which the owner allowed to combine with the arming flag, for bench and HIL only, never in a release image,
  so no phase 1 image keys from them.
  Arming, the hello and the mark are built only in the flag build. Users of `/ws` get a one-release notice in the release
  text and move to CAT and the function API (answer 8).
- A radio with no computer has no remote interface after the page goes. A small single-board computer on the link
  counts as the computer, so the app must run on small computers (answer 4).
- DMR users get CAT, the screen and the function API in phase 1, but no computer audio (answer 10).
- A remote user gets one place to sign in: the computer app. Its security is the computer's, not the radio's.

**For the project:**

- The function API becomes a contract. Each new radio feature gets its API operation and its flag, or the feature
  is not reachable from the computer.
- Tools that speak `/ws` today (`tools/rfoundry_ws.py`, `tools/rfoundry_gps.py`, `tools/ws_rig_control.html`, the
  `tests/hil/test_webctl_ctl.py` test, and any third-party control app) must move to the computer path before the
  page is removed. The HIL tests that key through a blocked path stop keying on every phase 1 image:
  those that key by the debug link (`tests/hil`, `L.ptt`, `test_audio_probe.py`, `hil_plugin.py`), `test_usrp.py`
  (`test_usrp_fm_tx`, USRP keyup), `test_aprs.py` (`test_aprs_tx_link_answers[kiss_tcp]`) and the DMR IP gateway data
  tests. They key only on a build without the block: a test-only build option, named in the phase 1 spec.
  **DECIDED (owner, 2026-12-22):** the test-only build may combine with the arming flag, for
  bench and HIL use only, and is never set in a release image. Users of rigctld PTT, USRP, KISS over TCP and the gateway lose
  transmit in every phase 1 image with no replacement there. **DECIDED (owner, 2026-12-22):** the release notes carry a
  notice for users of rigctld, USRP keyup, KISS over TCP and the DMR IP gateway, saying their transmit is blocked from
  phase 1; the notice text is written for the release, not in this record. Answer 8's notice covers `/ws` users.
- `docs/spec/tcp-services.md` 5 and 5.1 and the user guide pages that describe the front panel page change when it
  goes, not before, except its rules for clients beyond the host (question 26) and its page PTT, rigctld and KISS rules, which change in
  phase 1 (answer 22), as do the rules for USRP, the gateway and the debug link in their specs and `tests/hil/README.md`. This record changes usb-audio.md 5.1, 6.2, 6.3 and 6.5 (decision 2); those edits go with phase 1.

## What is removed, and when

Nothing is removed by this record. It decides the direction. Phase 1 changes what keys, not what is removed: the page
PTT, rigctld, USRP keyup, KISS over TCP, the gateway's transmit, and the debug link PTT and its transmitting data commands cannot key in phase 1, in every
phase 1 image (answer 22). The HIL tests that key through them key only on a build without the block (see the project
consequences).

| Step | What | When |
|---|---|---|
| 1 | Nothing. The pages stay | While the computer path is built (phases 1 and 2) |
| 2 | The front panel page: `CONFIG_NET_WEBCTL` goes off where it is on (the MD-9600), then its code, `webctl_assets/` and `/ws` are deleted. The plain status page at `/` (`http_assets/index.html`) goes too, except on the radios of answer 1, where it stays (owner, 2026-12-22; question 31). The page is built with `CONFIG_NET_HTTP` alone today, so keeping it only there needs a build condition, chosen by capability (no USB data port) and not by radio (AGENTS.md rule 4) | Phase 3, after parity (answer 7) and after a one-release notice in the release text (answer 8) |
| 3 | Nothing else. The HTTP server (`CONFIG_NET_HTTP`) and its API (`/status`, `/api/view`, `/api/screen.bmp`, `/api/aprsis`, `/api/usb`) stay (answer 5; `/api/screen.bmp` owner, 2026-12-22). Any later removal of the API gets a one-release notice (answer 6) | Not scheduled; whether to revisit if flash gets tight is not decided |

## Phase plan

Phase 1 targets 0.17. `releases/0.17` is cut after 0.16 releases, and no code is written before then. The phase order was confirmed by the owner on 2026-12-22 (answer 14).

| Phase | Content | Done when |
|---|---|---|
| 1 (firmware) | CAT control (usb-audio.md 4.1, 6.4) and the half-duplex analog FM audio stream, with the PTT priority and watchdogs of section 6; the screen and button path; the function API with its tiers; the "Computer control" setting, its handshake and the owner's local mark, which opens computer audio and replaces the hello for a standard CAT session (questions 53 and 61); rigctld, USRP, KISS over TCP, the page PTT, the debug link PTT and its transmitting data commands, and the gateway's transmit cannot key, a block compiled in every phase 1 image, except the bench and HIL test build that leaves the block out, which the owner allowed to combine with the arming flag, for bench and HIL only, never in a release image (answer 22); the setting, hello and mark are built only in the flag build, and the serial-only radios get no arming, audio or function API (answer 1); the radio's own limits (the 180 s cap on a host-keyed transmission, question 42; the minimum pause between host keyings, question 56; the refusals of questions 52 and 57; the beyond-the-host rules, question 26; the never tier outside a session, question 36; the session timeout, question 30). A reference client for tests (this record's addition). No computer app. First, a measurement on the MD-9600 of the flash and RAM of the screen, button and function API path against the free 19.5 KB (0.16, not on `main`; answer 11). Builds behind a flag, off in the default MD-9600 image | The MD-9600, the first bench radio, is keyed and tuned from a computer, its FM audio is heard from and sent by the computer over USB, every function on the radio's keys has an API call or a button path, and every watchdog (the 5 s CAT watchdog, the 1 s line PTT stream stop of question 60, and the button path limits of question 62) and, for remote keying, the 2 s keying lease unkey it in a test, with a cable pull and a host suspend included (question 54). Every key is remote unless the owner marks a session local at the radio (question 61), and the hello is needed first, or the local mark in its place (questions 53 and 61), so the phase 1 test uses the reference client's hello for remote keys, and a standard CAT or RTS program keys once the owner marks the session local at the radio. The test also covers the 180 s cap, the minimum pause and the session timeout, and that a hello without a person's press, the first included, is refused, that each blocked path does not key, and that a disarm clears the local mark |
| 2 (the computer app) | The front panel, the screen, audio, the keyboard shortcuts, and the remote access path, with per-user rights. It runs on small computers | A user drives the radio from the app alone |
| 3 (page removal) | Remove the front panel page and the plain status page at `/` (step 2 above; the status page stays on the radios of answer 1: owner, 2026-12-22, question 31). `/api/screen.bmp` stays (owner, 2026-12-22) | Parity on the MD-9600 against its front panel page and the function table (answer 7), and the one-release notice (answer 8) |

Phase 1 reuses what is built: the host link's CAT recognizer plan and PTT arming
rules (usb-audio.md 6.3 and 6.4), the `/ws` zone and channel control (`radio_ctl.c`, which already turns requests into the
radio core's own requests; tcp-services.md 8), and the `/ws` command set as the first draft of the function API.
On `main`, `core/net/radio_ctl.c` is built only with `CONFIG_NET_WEBCTL` (`Makefile` line 294), and rigctld is off on
the MD-9600 (`config/crucible.mk`). So removal step 2, which deletes the code of `CONFIG_NET_WEBCTL`, deletes code
that phase 1 reuses. The owner decided on 2026-12-22 to split the request path out of `CONFIG_NET_WEBCTL` into the function API's switch before step 2 (question 24).

## Answers to the earlier open questions

All answers are decided (owner, 2026-12-22). The wordings marked "proposed" in answers 8, 18 and 19 were kept by the owner (question 41). Answers 1 to 19 are numbered as the questions of the earlier draft were; 20 to 23 answer four points of a later review.

1. **Radios with no USB data port** (the serial-only HR_C7000 family, the DM-32UV among them). Phase 1 gives them no arming, no
   computer audio and no page work; their transmit services that exist stay blocked by the block, as in answer 22. They keep their web pages and stay out of the removal (the plain status page at `/` is the only page they have and stays on them: question 31, DECIDED by the owner, 2026-12-22). Whether and when to revisit this is not decided.
2. **Tethered audio.** The speaker is silent while the radio is tethered, and there is no setting for it in phase 1.
   Local PTT switches back to the microphone and cuts the computer audio for that transmission. A cable pull or a
   host suspend unkeys within the limit of the key (question 54: the 5 s CAT watchdog for a local CAT key, the 1 s stream
   stop for a local line PTT key, the 2 s lease for a remote key) and restores the speaker and the microphone. VOX is off while tethered. An emergency
   sends the radio's alert tone.
3. **Remote safety.** The computer app owns sign-in, encryption and per-user rights: listen, screen and transmit.
   Transmit is off by default. The radio keeps its host-only rule for keys and PTT. The radio enforces a keying
   lease of about 2 s. The lease needs an explicit hold-key message: polling and audio do not count. The TOT is the
   backstop. Viewing the screen is its own permission, off by default for remote users. The station owner is
   responsible. (This record's note, not an owner answer: what these
   limits do not cover is question 50, decided: transmissions that are not PTT need the transmit right.)
4. **Standalone use.** Accepted. With no computer there is no remote interface after the pages go. A small
   single-board computer on the link counts as the computer, so the app must run on small computers (phase 2).
5. **The HTTP server.** `CONFIG_NET_HTTP` and its API stay. Only the pages go. The flasher keeps
   `/api/usb?mode=serial`. Whether to revisit this if flash gets tight is not decided. On 2026-12-22 the owner decided that
   the plain status page at `/` goes with the pages in phase 3 (except on the radios of answer 1, where it stays: owner, 2026-12-22, question 31)
   and that `/api/screen.bmp` stays.
6. **A gap between removals.** None is needed, because the API stays. Any future removal of the API gets a
   one-release notice.
7. **Parity.** Parity is the MD-9600 against its front panel page and the function table. Other radios get their
   own parity check later.
8. **`/status` and `/ws`.** `/status` keeps working. `/ws` ends with the front panel page (MD-9600 only), after a
   one-release notice in the release text. Users move to CAT and the function API. The weakness of `cors_any` is
   noted and not changed (proposed wording, kept by the owner: question 41).
9. **The other network services.** No network service is removed in phase 1: KISS, rigctld, TFTP, mDNS, SNMP, the
   APRS-IS client and USRP stay. The APRS-IS settings and the GPS stream move into the function API or CAT. Whether
   rigctld or CAT is kept is decided in phase 2. From phase 1 the transmit paths of rigctld, USRP, KISS over TCP and the DMR IP gateway are blocked; they keep running
   for receive and for commands that do not key (answer 22).
10. **DMR and FM audio.** Phase 1 is analog FM audio only. DMR audio is a later phase (usb-audio.md phase 4). DMR
    users get CAT, the screen and the function API in phase 1, but no computer audio.
11. **Transport of the screen, button and function API path.** A second serial port that reuses the debug link
    framing, measured on the MD-9600 (flash and RAM against the free 19.5 KB, a 0.16 figure that `main` lacks) before phase 1
    builds anything. Sharing
    the CAT port is the fallback.
12. **Function API tiers.** The app enforces the tiers, and each operation gets a flag.
    - Remote users may read status, change channel, zone, mode, squelch and volume, change the power level within
      limits, key with the lease, send messages, and read call logs.
    - Only the station owner, at the computer, may write the codeplug and settings, change the TOT and TX inhibit,
      and edit contacts. Also owner tier: starting and cancelling an emergency (question 38), the station's position
      (question 44) and the button path (question 55). A remote user is limited to the codeplug's channels and cannot
      set a frequency, offset, tones or talkgroup (question 43).
    - Never over the tether, local keys only: privacy keys, firmware update mode, factory reset and calibration,
      including the on-radio power calibration menu, the "Computer control" setting itself (question 28), and the local mark and the re-arm press (question 36). (The calibration phrase is confirmed by the owner, 2026-12-22, question 41; the mark and the press are the question 36 pick.)
13. **Arming.** One setting, "Computer control", off by default, plus an explicit hello handshake. The session ends
    and the radio disarms, which unkeys it, on the start of a CPS or MMDVM session, a cable pull, a long Back (answer 17), `/api/usb` (question 49), a restart, port close or host silence (the timeout of question 30: polling counts for a local session, hold-key or paired-app traffic for a remote one).
    An on-screen indicator shows while the radio is armed. A session is armed by the hello or, for a standard CAT
    program, by the owner's local mark, which ends on every disarm: host silence, a long Back, `/api/usb`, the start of a CPS or MMDVM session, a cable pull, a
    restart and port close (a re-plug closes the port); every disarm also clears the mark. Every new hello needs a person at the radio to press to re-arm (question 36).
14. **Phase order.** Confirmed. Phase 1 is firmware (CAT, FM audio, the screen and button path, the function API).
    Phase 2 is the computer app. Phase 3 is page removal, after parity.
15. **Making room on the MD-9600.** Cut nothing now. Phase 1 builds behind a flag, off in the default MD-9600
    image. Measure first (answer 11). If the build is over, the exact overage goes to the owner, who decides. No
    feature is removed without the owner's say. The existing rules stand: digital modes and Satellite are never
    cut, and the FM tones stay. The flag is off in the default MD-9600 image, but the block of the transmit paths (answer 22) is
    compiled in every phase 1 image, that image included, except the bench and HIL test build that leaves the block out, which the owner allowed to combine with the arming flag, for bench and HIL only, never in a release image. The reference figures below were gathered for the discussion.
    - **Flash (0.16).** On `releases/0.16` the MD-9600 default image was 717,796 B with 19,484 B free in the
      737,280 B app region (azimuth GCC 15.2 gate, 2026-12-20, commit `0ddac7164`), with Quick Watch on (`docs/feature-matrix.md` on that branch, Quick Watch
      row). `main` has no such row and no Quick Watch switch. CAT and the sound card need 9 to
      11 KB, and the screen, button and function API cost is not estimated. The FM audio paths on PC3 and PC8 are
      compiled with `NET_USRP`, which is off on this radio, so their flash is not in the 717,796 B and comes on top.
      It is not measured.
    - **RAM.** `config/crucible.mk` keeps `NET_USRP` and other network services off on the STM32F4 radios so M17 has
      RAM (main RAM -8 KB and flash -31 KB measured for that list). usb-audio.md 7 gives 3 KB of RAM for CAT and the
      sound card and 5.6 KB for the USRP path. Turning features off for flash may not free the RAM phase 1 needs, and
      the screen, button and function API RAM is not estimated.
    - **Which figures are MD-9600 data.** The 0.16 matrix row gives two MD-9600 images, 717,796 B and 701,500 B, so
      the Quick Watch size is 16,296 B. The table row that starts with `TONE_SEARCH` and ends with `CRASH_SCREEN` has
      MD-9600 sizes, as GCC 15.2 measured them on `releases/0.16`; the matrix on `main` has only the DM-1701 and
      MD-380 columns for those rows. Every other figure is the DM-1701 column (the same STM32F4 platform) and is not
      measured on the MD-9600. No build was made for this record.

    | Reference (answer 15 says digital modes and Satellite are never cut) | State on the MD-9600 default image | Bytes | What leaving it out costs |
    |---|---|---|---|
    | `QUICK_WATCH` | On (0.16 only; the switch is not on `main`) | 16,296 (MD-9600, 0.16) | The Quick Watch views and five slots, added in 0.16 |
    | `M17` | On | 27,712 (DM-1701) | M17 voice calls |
    | `YSF` | On | 26,100 (DM-1701 column of the 0.16 matrix; the `main` matrix has no byte figure) | YSF DN, VW and V/D mode 1 |
    | `NXDN` | On | 10,512 (DM-1701) | NXDN calls |
    | `APRS_AFSK` | On | 23,956 (DM-1701) | APRS over FM, and with it KISS over TCP and APRS-IS (positions by DMR stay) |
    | `SATELLITE_TLE` with `CLOCK` | On | 28,184 and 3,660 (DM-1701) | Satellite tracking and its clock |
    | `NET_HTTP` | On | 20,304 (DM-1701) | The status page, the HTTP API and the flasher's `/api/usb` (answer 5) |
    | `NET_WEBCTL` | On (this radio only) | 14,908 (DM-1701), about 15 KB in `config/crucible.mk` | The front panel page. Its removal is the goal of this record. The owner's gate is parity first (answer 7), so it cannot fund phase 1 |
    | Board revision drivers `MD9600_V1V3`, `V4`, `V5` | On | not measured | One image runs on every board revision. Turning revisions off gives a smaller image for one board |
    | `TONE_SEARCH`, `RSSI_GRAPH`, `ZONE_PRIORITY`, `SIG_TONES`, `GPS_SKY` with `GPS_UTM`, `TASK_STACKS`, `CRASH_SCREEN` | Already off on `releases/0.16` only (`boards/md9600/config.mk` there; `main` sets none of them off) | 1,548, 1,912, 1,080, 4,720, 6,892, 928, 3,976 (MD-9600, 0.16) | Already dropped on 0.16; nothing more to take there |
    | `VOICE_PROMPTS`, `MIC_TEST`, `MDC1200` | Already off on `releases/0.16` only | 8,376, 4,340, 1,268 (DM-1701) | Already dropped on 0.16; nothing more to take there |

16. **Host writes while armed.** While the radio is armed, it refuses host writes to the TOT, TX inhibit and the
    power ceilings. Reads are allowed. Power may be lowered and never raised above the radio's setting. These change
    only at the radio, or by a codeplug write outside a tether session.
17. **A local stop.** Any key press at the radio ends a host-keyed transmission. A long Back (about 2 s) ends the
    Computer control session and restores the speaker and the microphone. The radio briefly shows that the tether
    was ended locally, and tells the host.
18. **Receive audio and privacy.** Listening is its own per-user right, off by default for remote users. Decrypted
    (privacy-key) audio is a second, separate right, off by default and "shown clearly to the owner" (proposed wording, kept by the owner: question 41). Privacy keys
    never leave the radio.
19. **Remote transmit.** Remote transmit defaults to the lowest power. The app caps each remote over (for example
    60 s) with a pause before the next (proposed wording, kept by the owner: question 41), and tracks a rolling duty-cycle limit set by the owner. No one needs to be at
    the radio: the station owner is the control operator (confirmed by the owner, 2026-12-22, question 41; this holds only after a person armed the session, and a host-silence disarm ends an unattended station until a person returns). The radio keeps the TOT and the 2 s keying lease as hard
    limits. (What these limits do not cover is question 50, decided: transmissions that are not PTT need the transmit right.)

20. **Injected keys.** Injected keys on the screen and button path are blocked from the never-over-the-tether tier
    (answer 12) and from the armed-write limits of answer 16. While the radio is armed, it blanks those menus on the
    screen path. Outside a session the never tier also guards against injected keys from the host (question 36). Injected keys are also
refused for setting the local mark and for giving the re-arm press, which are in the never tier (answer 22). (Owner, 2026-12-22.)
21. **The keying lease.** The 2 s lease covers every host PTT source: CAT `TX`, line PTT, button-path PTT and a
    function API key, for remote keying only.
    For a key that comes from a remote user, the stricter limit wins. (Owner, 2026-12-22.)
    Refined on the same date (question 32, owner, 2026-12-22): the computer's own sessions keep the 5 s CAT watchdog of
    usb-audio.md 6.3, and the 2 s lease applies to remote keying only. Decided the same day, with the recommended choices: the
    computer's own sessions keep the button path's 4 s, 3 minute and 10 s limits (question 62), local line PTT keeps
    the 1 s stream-stop watchdog (question 60), and every key is remote unless the owner marks a session local at the
    radio (question 61). That last answer means a standard CAT or RTS program keys only after that mark, which replaces the hello for that session (questions 53 and 61). That session is armed and tethered (Terms).
22. **Other host services.** While the radio is armed, only the armed session may key it or write the answer 16
    settings. rigctld, USRP keyup, KISS over TCP, the page PTT, the debug link PTT and the transmit of the DMR IP gateway
    cannot key in phase 1 at all: they have no hold-key and cannot be marked local, so their transmit paths are
    blocked. The page keeps its status and screen only. The debug link's data commands that transmit (APRS and DMR data
    commands) are blocked the same way. Receive, and commands that do not key, are unchanged. The block is compiled in
    every phase 1 image, the default MD-9600 image and every other radio's included, except the bench and HIL test build that leaves the block out, which the owner allowed to combine with the arming flag, for bench and HIL only, never in a release image. A serial-only radio keeps its
    rigctld, KISS, gateway and debug link transmit blocked the same way where those services exist, and gets no arming, audio or
    function API (answer 1). Only arming, the hello and the local mark are behind the flag build. The serial KISS TNC is
    blocked while armed unless it comes from the armed session (this record's reading). HIL tests that key through a
    blocked path therefore key only on a build without the block (see the project consequences). Injected keys (`/ws`, the
    debug link, the button path) are refused for setting the local mark and for giving the re-arm press, which are in
    the never-over-the-tether tier. The hello handshake carries a pairing code the owner sets and the radio shows on its
    screen. Every new hello needs a person at the radio to press to re-arm, and a stored code alone is not enough
    (question 36). A CPS write outside a tether session stays as it is and itself needs no person, but arming does.
    (Owner, 2026-12-22.)
23. **Smaller points.** (a) A codeplug read is in the owner tier, and a read over the tether leaves out the privacy
    keys. (b) After a local stop (answer 17) the host cannot key for about 2 s. (c) The app keeps a transmit log.
    (Owner, 2026-12-22.)

## Questions 24 to 62 (all decided)

The owner answered the 19 earlier questions and the four points of the first review (answers 20 to 23) on 2026-12-22.
Later reviews found the questions below. The owner decided every one on 2026-12-22, and none of 24 to 62 is open. Each
keeps its number and its text, with the decision under it. Numbers are not reused or changed.

24. **Split the request path out of `CONFIG_NET_WEBCTL`?** On `main`, `core/net/radio_ctl.c` is built only with
    `CONFIG_NET_WEBCTL` (`Makefile` line 294), and rigctld is off on the MD-9600. Removal step 2 deletes the code of
    that switch, and phase 1 reuses `radio_ctl.c`. Is the request path split out of `CONFIG_NET_WEBCTL` into the
    function API's own switch before step 2, or is it handled another way?
    **DECIDED (owner, 2026-12-22, all recommended): A. The request path is split out of `CONFIG_NET_WEBCTL` into the function API's switch before removal step 2, so phase 1 keeps `radio_ctl.c`.**
25. **`/api/screen.bmp` and the screen right.** The owner keeps `/api/screen.bmp`. On `main` its request path has a Host-name check (`core/net/http.c`, `HF_NAME`: the radio's data and controls
    answer only at the radio's own address or `.local` name; it does not tell who is asking). It has no host-only check
    and no arming check: only `http_screen_ok()` (`core/net/http.c`). It needs no "Computer control". Any program on
    the computer, and any client that reaches the radio's address, can read the screen. Answer 3 makes the screen its
    own permission, off by default for remote users. Does the still image follow that right, the host-only rule or the
    arming rule?
    **DECIDED (owner, 2026-12-22, all recommended): A. `/api/screen.bmp` is host only and follows the screen right, as the screen view does.**
26. **Reach beyond the host.** Decision 5 says the radio is never exposed beyond the computer it is plugged into.
    tcp-services.md has rules for clients beyond the host (403 for keys, PTT and `gps`; status, audio and the screen
    image are served). Who can reach the radio's address through the IP gateway? Options: phase 1 closes that reach (host only), phase 1 leaves it as tcp-services.md has it, or phase 1 closes only some services.
    **DECIDED (owner, 2026-12-22, all recommended): A. Phase 1 closes the reach beyond the host: the radio's services answer the host only.**
27. **Transmit without listen.** Listen and transmit are separate rights, both off by default (answers 3 and 18). A
    remote user with transmit and no listen can key a channel that user cannot hear. Busy channel lockout is per
    channel and optional. Does transmit need listen?
    **DECIDED (owner, 2026-12-22, all recommended): A. Transmit needs listen: a remote user cannot transmit on a channel that user cannot hear.**
28. **Who may turn "Computer control" on.** Answer 13 sets it off by default, but no tier says who may change it. If a
    CPS settings write, the debug link or an injected key can turn it on, the host arms itself. Is it in the owner
    tier, or in the never-over-the-tether tier?
    **DECIDED (owner, 2026-12-22, all recommended): B. "Computer control" is in the never-over-the-tether tier: it changes only at the radio, so the host cannot arm itself.**
29. **Privacy keys on other read paths.** Answer 23 (a) covers a codeplug read. The debug link memory read (`READ_MEM`)
    and `/api/view` are host read paths too. Answer 11 reuses the debug link framing on the new port. Does the new port
    carry no debug link commands, and do these reads leave out the privacy keys?
    **DECIDED (owner, 2026-12-22, all recommended): A. The new port carries no debug link commands. A codeplug read, `READ_MEM` and `/api/view` are host reads on other paths, and they leave out the privacy keys.**
30. **A number for host silence.** Answer 13 disarms on host silence. The keying lease is about 2 s and the CAT
    watchdog is 5 s. The record gives no timeout for the session itself, or whether polling counts for it. What is it? Options: a session timeout that polling resets, one that only hold-key or traffic from the paired app resets, or none beyond the lease and the CAT watchdog.
    **DECIDED (owner, 2026-12-22, all recommended): B, with a later pick (owner, 2026-12-22). Hold-key or paired-app traffic resets the session timeout for a remote session. Polling counts toward it for a local session, whose 5 s CAT watchdog counts polling too. The timeout value is a phase 1 parameter set in the spec, not a figure of this record.**

31. **Do the serial-only radios keep the plain status page at `/`?** DECIDED (owner, 2026-12-22): they keep it. The
    status page at `/` is not removed from the serial-only radios. The question as asked: Answer 1 says the radios with no USB data port keep
    their web pages and stay out of the removal. Answer 5, the page table (row 16), removal step 2 and phase 3 remove
    the plain status page at `/` (`http_assets/index.html`) with no exception. On `main` the front panel page is off on
    every radio but the MD-9600, so the status page is the only web page those radios have. Both answers stand as the
    owner gave them. Is there a carve-out, so that the status page stays on the radios of answer 1, or does it go with
    the pages everywhere?
32. **Is there a carve-out from the lease for local computer sessions?** DECIDED (owner, 2026-12-22): the computer's
    own sessions keep the 5 s CAT watchdog (usb-audio.md 6.3), and the 2 s lease applies to remote keying only. The
    button path's 4 s, 3 minute and 10 s limits for local sessions (question 62), local line PTT (question 60) and how a
    key is marked remote or local (question 61) were decided the same day (see those questions). The
    question as asked (before the answer; the first sentence of answer 21 now holds for a remote key only): the 2 s
    keying lease, which needs an explicit hold-key message, covered every host PTT source, CAT `TX` and line PTT included. usb-audio.md 6.3
    today unkeys CAT `TX;` after 5 s without traffic (polling counts) and holds line PTT while the audio stream runs. A
    standard program (RTS PTT, Kenwood CAT) cannot send a hold-key message. Is there a carve-out, so that a local
    computer session keeps the usb-audio.md 6.3 watchdogs, or is there none? The same carve-out question covers the
    button path's 4 s, 3 minute and 10 s limits, which Decision 7 and answer 21 left open then (now question 62, decided).
33. **The pairing code on screens the host can read.** Answer 22 shows the pairing code on the radio screen.
    `/api/screen.bmp` (question 25), the `/ws` screen stream and the debug link screenshot let a program on the host
    read the screen before a session exists. Is the code hidden from those paths (options: hidden from all host paths, hidden only from the bitmap, or left visible)? What is its length, is there a limit
    on wrong attempts (options: a fixed count then a lockout, or none), and may the app store it (options: yes, or no, enter it each session)?
    **DECIDED (owner, 2026-12-22, all recommended): A, A, A. The pairing code is hidden from every host path (the bitmap, the `/ws` screen stream and the debug link screenshot). A wrong-attempt limit is a fixed count, then a lockout. The app may store the code. The code length and the attempt count are phase 1 parameters set in the spec, not figures of this record.**
34. **Re-arming after a power cycle or a re-plug.** Does an armed session survive a restart or a re-plug? May an app that
    kept the pairing code arm the radio again with nobody present? Options: a restart or re-plug always disarms and needs a person at the radio, the session resumes with the stored code, or the owner sets which. With remote transmit this would be an unattended
    station that arms itself after a power failure.
    **DECIDED (owner, 2026-12-22, all recommended): A. A restart or a re-plug always disarms. Arming again needs a person at the radio.**
35. **Is the lease tied to the remote operator?** The lease shows that the app is alive, not that the remote user is
    still connected. If the remote connection drops while the radio is keyed, a healthy app could go on sending
    hold-key until its over cap or the TOT (answer 19 gives 60 s as an example, kept by the owner: question 41). Must the app tie hold-key to the remote client's own heartbeat?
    **DECIDED (owner, 2026-12-22, all recommended): A. The app ties hold-key to the remote client's own heartbeat.**
36. **Host trust outside a session.** Answer 16 guards a tether session, and answer 22 leaves CPS writes outside one as
    they are. A program on the host can end the session, write the TOT, TX inhibit and power by CPS, and arm again.
    Injected keys from the debug link or `/ws` outside a session can reach factory reset, calibration and the privacy
    keys menus, because answer 20 blanks them only while armed. Is the never-over-the-tether tier a rule for the armed
    app only, or must it also guard against the host?
    **DECIDED (owner, 2026-12-22, all recommended): B. The never tier also guards against injected keys from the host outside a session, not only the armed app. The CPS loop (a host that ends the session, writes the TOT and power by CPS and arms again) is closed by a later pick: every new hello needs a person at the radio to press to re-arm, and the stored pairing code alone is not enough. The CPS write itself still needs no person (answer 22), but arming does. The mark and the re-arm press are never
tier: an injected key from `/ws`, the debug link or the button path cannot set the mark or give the press (later pick, owner, 2026-12-22). Questions 34 and 28 stay as decided.**
37. **What counts as a local stop?** Answer 17 says any key press at the radio ends a host-keyed transmission.
    Keys from the button path, `/ws` and the debug link go through the same input path. Do injected keys count as a
    local stop, and can they clear the 2 s lockout of answer 23 (b)? Is a physical key ever blocked by a held injected
    key?
    **DECIDED (owner, 2026-12-22, all recommended): A. Injected keys do not count as a local stop and do not clear the lockout of answer 23 (b). A physical key is never blocked by an injected key held down.**
38. **Emergency has no tier.** Answer 2 says what an emergency sends. No tier in answer 12 says whether a remote user,
    or the owner at the computer, may start or cancel an emergency, by the function API or by an injected key. Which
    tier covers starting an emergency and which covers cancelling it? Options: remote, owner at the computer, or local
    keys only.
    **DECIDED (owner, 2026-12-22, all recommended): A. Starting and cancelling an emergency is owner tier, at the computer.**
39. **A silent speaker and the person at the radio.** With the speaker silent while tethered (answer 2, no setting), a
    person at the radio cannot hear the channel before a local PTT, and received alert tones or an incoming emergency
    are silent too. The on-screen indicator is the only sign. Is that accepted, or does the radio need a rule?
    **DECIDED (owner, 2026-12-22, all recommended): A. Accepted: the on-screen indicator is the sign that the radio is tethered, and the speaker stays silent (answer 2).**
40. **Session take-over on the host.** Only the armed app may key (answer 22). How does the radio tell a second program
    on the same port from the first after the hello? Is there one session at a time, bound to the open port and ended
    when the port closes?
    **DECIDED (owner, 2026-12-22, all recommended): A. One session at a time, bound to the open port and ended when the port closes, which also clears the local mark (Terms). It applies to a local-marked session too.**
41. **Confirm two sentences with the owner.** CONFIRMED (owner, 2026-12-22): both sentences of answers 19 and 12 stand
    as written. The three "proposed" wordings are kept (see below). The relayed answers named at the end of this question are not
    part of that choice.
    The question as asked: Two sentences in the answers go beyond the decisions the review could
    check. Answer 19: "No one needs to be at the radio: the station owner is the control operator." Answer 12:
    "including the on-radio power calibration menu." Are both the owner's words? Keep, change or remove them. Three more wordings are marked "proposed" and need the same
    answer: the `cors_any` sentence in answer 8, the "shown clearly to the owner" phrase in answer 18, and the 60 s
    example and the pause in answer 19. Keep, change or remove each. The record also states the pairing code on the
    radio screen (answer 22), the blanked menus (answer 20) and the long Back (answer 17) as the owner's; they were
    relayed, not checked against the owner's own words.
    **CONFIRMED, all three wordings kept (owner, 2026-12-22, all recommended): A. Keep all three wordings: the `cors_any` sentence in answer 8, "shown clearly to the owner" in answer 18, and the 60 s example and the pause in answer 19. The relayed answers 17, 20 and 22 are not part of this choice and stay as relayed.**

42. **The TOT can be off.** The TOT can be set to 0 (none). Answers 3 and 19 call the TOT the backstop and a hard limit.
    With the TOT off, an app that keeps sending hold-key transmits without end. USRP (180 s), `/ws` and rigctld (3
    minutes) have their own caps. CAT `TX` and a function API key have none. Does the radio get a hard cap of its own
    on a host-keyed transmission that does not depend on the TOT? Options: a fixed cap, a cap the owner sets, or the
    TOT only.
    **DECIDED (owner, 2026-12-22, all recommended): A. The radio has a fixed hard cap of 180 s on a host-keyed transmission, independent of the TOT.**
43. **Frequency, offset and tones have no tier.** Decision 2 puts frequency in CAT. Answer 12 lets a remote user change
    channel, zone, mode, squelch, volume and power. Which tier covers a VFO frequency, a repeater offset, tones and
    a talkgroup or call target? Without a tier, a remote user's transmit frequency is not bounded to the codeplug.
    Options: remote, owner at the computer, or limited to the codeplug.
    **DECIDED (owner, 2026-12-22, all recommended): A. A remote user is limited to the codeplug's channels and cannot set a VFO frequency, offset, tones or talkgroup.**
44. **Position has no tier.** Answer 9 moves the GPS stream into the function API or CAT. Today `gps` is host only and
    `/status` never has a position (tcp-services.md 5.1). Which tier or per-user right covers the station's position
    for remote users? Options: owner only, its own right off by default, or no remote access.
    **DECIDED (owner, 2026-12-22, all recommended): A. The station's position is owner tier only.**
45. **The microphone and remote listening.** usb-audio.md 5.1 says "the mic is not sent". This record rewrites 5.1 for
    the tethered state and does not restate that the radio's microphone never goes to the host. Remote listen exists.
    Does the microphone never go to the host, as a decision of the record, or is it open?
    **DECIDED (owner, 2026-12-22, all recommended): A. The radio's microphone never goes to the host. This is a decision of this record.**
46. **Debug link restart and write commands.** Question 29 covers reads only. The debug link also has `REBOOT`, `STUB`
    (the RAM monitor stub), `STORAGE`, `RADIO` and the fast `CODEPLUG` protocol (`tools/rfoundry_debug.py`), and it
    answers on UDP 3334 in network mode. Answer 22 blocks its PTT and transmitting data commands in every phase 1 image, and blocks it from the answer 16
    settings while armed.
    It does not say whether it is blocked from a restart into update mode, a storage write or a memory-level change,
    which reach the never-over-the-tether tier. Answer 11 reuses its framing on the new port. Which of these are
    blocked while armed?
    **DECIDED (owner, 2026-12-22, all recommended): A. While armed, the debug link is blocked from restart, storage, memory and codeplug writes. Reads are allowed, and the privacy keys are left out (question 29).**
47. **Answers 12 and 16 on the TOT and TX inhibit.** Answer 12 lets the station owner at the computer change the TOT and
    TX inhibit and write the codeplug and settings. Answer 16 refuses host writes to those while armed and allows them
    only at the radio or by a codeplug write outside a session. How do they fit? Options: the owner tier's writes work
    only outside an armed session, or a codeplug and settings write is also refused while armed because it carries
    the same fields.
    **DECIDED (owner, 2026-12-22, all recommended): A. The owner tier's writes of the TOT and TX inhibit work only outside an armed session.**
48. **The tiers are enforced by the app only.** A program on the computer that speaks the port itself, or a compromised
    app, has the whole remote and owner tier. Only the never tier (also outside a session, question 36), the armed-write limits, the lease for remote keys (question 61), the 180 s cap (question 42), the minimum pause (question 56), the refusals of questions 52 and 57, the beyond-the-host rules (question 26), the answer 22 gate, the person's press to re-arm (question 36) and the one-session binding (question 40), the mark clearing on every disarm (Terms) and the block of the transmit paths (answer 22) are the
    radio's. Receive audio on the sound card, decrypted audio included, reaches any program on the host: the radio sends it to the
    computer, and the app's listen rights do not stop another program from reading it. Who selects the lease for a key, the app or the radio, is question 61. Is this an accepted risk, to be
    recorded beside question 36, or does the radio enforce more?
    **DECIDED (owner, 2026-12-22, all recommended): A. The tiers are enforced by the app only. This is an accepted risk, recorded beside question 36.**
49. **`/api/usb?mode=serial` during a session.** It stays (answer 5) and switches the USB personality 500 ms later. Does
    it end the session and unkey, as a cable pull does? Options: yes, it is treated as a cable pull; it is refused
    while armed; or it is left as it is.
    **DECIDED (owner, 2026-12-22, all recommended): A. `/api/usb?mode=serial` during a session is treated as a cable pull and unkeys.**

50. **Transmissions that are not PTT.** Answer 12 gives remote users "send messages" while transmit is off by default.
    KISS over TCP port 8001 and the serial KISS TNC queue frames for RF. APRS and DMR data commands on the debug link
    and the DMR IP gateway also start transmissions. None of these is covered by the 2 s lease, the per-over cap, the
    duty-cycle limit, the lowest-power default or the blocked list of answer 22. Options: (a) they need the transmit
    right and count toward the caps and the log; (b) they are blocked while armed unless they come from the armed
    session; (c) they are left as they are.
    **DECIDED (owner, 2026-12-22, all recommended; from "The radio does not check" on, a later pick, owner, 2026-12-22): A. Transmissions that are not PTT (messages, KISS frames, APRS and DMR data commands, the DMR IP gateway) need the transmit right and count toward the caps and the log. The radio does not check the transmit right; the app enforces it (question 48). KISS over TCP, the DMR IP gateway's transmit and the debug link data commands that transmit are blocked in phase 1 like the other blocked paths (answer 22). The serial KISS TNC is blocked while armed unless it comes from the armed session (this record's reading).**
51. **A key lock and the local stop.** Answer 17 says any key press at the radio ends a host-keyed transmission and a long
    Back ends the session. The record does not say whether a key lock stops these. Options: a key lock never blocks the
    local stop, a key lock blocks it, or the key lock setting decides.
    **DECIDED (owner, 2026-12-22, all recommended): A. A key lock never blocks the local stop.**

52. **Host PTT and receive on a channel that is not analog FM.** Answer 2 makes the speaker silent while tethered, with no
    setting, and the computer's audio replaces the microphone. Answer 10 gives DMR and the other digital modes CAT and
    the function API but no computer audio. Answer 12 lets a remote user change channel and mode and key with the
    lease. On a DMR, YSF, NXDN, P25 or M17 channel, nobody hears the channel (the speaker is silent and no stream goes
    to the computer), and a host or remote key has no defined audio source: it could send the radio's own microphone
    (the room at the station goes on air) or a silent carrier. Questions 39 and 45 do not cover this. Options for the
    key: host PTT is refused on a channel with no computer audio path; it keys with silence; it keys with the local
    microphone. Does the speaker stay silent on such a channel?
    **DECIDED (owner, 2026-12-22, all recommended): A. Host PTT is refused on a channel with no computer audio path (DMR, YSF, NXDN, P25, M17). The speaker stays silent on such a channel (answer 2, no change).**
53. **Are "armed" and "tethered" one state?** The Terms paragraph gave the drafter's definition; the owner decided the
    question. A standard program (RTS PTT, Kenwood CAT, the sound card) cannot send the hello or the pairing code of
    answers 13 and 22. Options: one state, where the hello is needed before any host PTT or computer audio; two states,
    where a sound card or CAT session without the hello is allowed and the record lists which answers apply to it
    (the answer 16 write limits, the answer 20 key blocks, the answer 22 exclusivity, the on-screen indicator, the
    silent speaker, VOX off); or a carve-out, where host PTT without the hello stays as usb-audio.md 6.3 has it (question 32, decided, settles only the 5 s watchdog of a local CAT key. Whether a local host PTT needs the hello is answered below; local line PTT is question 60).
    **DECIDED (owner, 2026-12-22, all recommended): A. One state: the hello is needed before any host PTT or computer audio. A standard CAT or RTS program may key once the owner marks the session local at the radio, and the local mark replaces the hello for that session (question 61). The pairing code and the 2 s lease apply to remote keys and app sessions. The local-marked session is armed and tethered, and the one-session binding applies to it too (later pick, owner, 2026-12-22).**
54. **A cable pull on the MD-9600.** Answer 2 says a cable pull unkeys at once (then within the limit of the key, below). On the MD-9600 VBUS sensing must be off,
    because PA9 is the microphone and GPS supply switch (hardware-md9600.md 15, marked unverified), so the radio cannot
    see the cable leave by VBUS. It has bus suspend, and the limit that applies to the key. The phase 1 bench session is local once the owner marks it so at the radio (question 61), so for it that is the 5 s CAT watchdog and the 1 s stream stop of a local line PTT key (usb-audio.md 6.3; it applies: question 60, decided). The 2 s lease applies to remote keys only.
    The phase 1 "Done when" first named the watchdogs and the remote lease, not a cable pull or a host suspend. How is a cable pull
    detected, and must the phase 1 test include a cable pull and a host suspend? Options for what "at once" means
    without VBUS sensing: bus suspend detection, within the limit of the key (the 5 s watchdog for a local key, the 2 s lease for a remote one), or a figure the owner sets.
    **DECIDED (owner, 2026-12-22, all recommended): A, A. A cable pull is detected by bus suspend, within the limit of the key: the 5 s watchdog for a local CAT key, the 1 s stream stop for a local line PTT key, the 2 s lease for a remote key. The phase 1 test includes a cable pull and a host suspend.**

55. **May a remote user use the button path?** The button path reaches owner-tier menus (channel, contact and settings
    edits). Answer 20 blocks only the never tier and the answer 16 limits. Answer 12 puts those edits in the owner
    tier. Options: the button path is owner tier only; a remote user may use it except the owner-tier menus, which the
    radio blanks as in answer 20; or a remote user may use it as the function API's tiers allow.
    **DECIDED (owner, 2026-12-22, all recommended): A. A remote user does not use the button path. It is owner tier only.**
56. **A radio-enforced duty cycle or re-key limit for host keying.** Question 42 covers one transmission only. Answer 19
    puts the duty-cycle limit in the app. Nothing in the radio stops a host that keys again at once after each over.
    The hardware page records no known PA temperature sensor or fan line on the MD-9600 (hardware-md9600.md, marked
    uncertain), so the radio cannot measure heat. Options: a radio-enforced minimum pause between host keyings; a
    radio-enforced duty cycle over a window the owner sets; or the app's limit only (answer 19).
    **DECIDED (owner, 2026-12-22, all recommended): A. The radio enforces a minimum pause between host keyings (its length is a phase 1 parameter set in the spec). The MD-9600 has no known PA temperature sensor.**
57. **A host key on an FM channel with no audio stream.** usb-audio.md 6.3 unkeys line PTT 1 s after the stream stops.
    For a remote key, the 2 s lease of answer 21 would take the place of that rule (a local key is question 60, decided). A remote host key on an FM channel with no audio stream sends a dead carrier
    until the lease ends, or for as long as the key is held. What should the radio do? Options: refuse the key while no stream is
    running; key and send silence; or key and keep the 1 s stream-stop unkey beside the lease.
    **DECIDED (owner, 2026-12-22, all recommended): A. A remote key is refused while no audio stream runs on the FM channel.**
58. **Are rigctld, USRP keyup and the debug link PTT under the 2 s lease?** Answer 21 names CAT `TX`, line PTT,
    button-path PTT and a function API key, and question 32 as answered names the CAT watchdog only. rigctld, USRP keyup
    and the debug link PTT are not named. rigctld, `/ws` and USRP have their own caps today (3 minutes, 180 s).
    Options: all three are under the lease for remote keys; they keep their own caps and the lease does not apply; or they are blocked
    while armed unless they belong to the session (answer 22), and the lease applies to the rest.
    **DECIDED (owner, 2026-12-22, all recommended; later pick, owner, 2026-12-22): rigctld, USRP keyup, KISS over TCP and the page PTT cannot key in phase 1 at all, because they have no hold-key and cannot be marked local (answer 22). The debug link PTT and the DMR IP gateway's transmit are blocked the same way: no phase 1 image keys from them. The block is compiled in every phase 1 image, except the bench and HIL test build that leaves the block out, which the owner allowed to combine with the arming flag, for bench and HIL only, never in a release image; arming, the hello and the mark are built only in the flag build. HIL tests that key through a blocked path key only on a build without the block (see the project consequences).**
59. **Should the screen view for a remote user hide position and messages?** The screen right (answers 3 and 18) shows
    the radio's screen to a remote user, and the screen can show the station's position and received messages.
    Options: the remote screen view hides them (the radio blanks those fields as in answer 20); they are shown to a
    remote user who has the screen right; or the owner sets it per user.
    **DECIDED (owner, 2026-12-22, all recommended): A. The remote screen view hides position and messages: the radio blanks those fields as in answer 20.**

60. **Local line PTT (RTS/DTR).** usb-audio.md 6.3 holds line PTT while the audio stream runs and unkeys 1 s after the
    stream stops. Question 32 (decided) keeps the 5 s CAT watchdog for local sessions, and the lease applies to remote
    keying only. Local line PTT was not part of that answer. Options: a local session keeps the 1 s stream-stop watchdog
    as usb-audio.md 6.3 has it; it follows the 5 s CAT watchdog; or it is under the 2 s lease like a remote key.
    **DECIDED (owner, 2026-12-22, all recommended): A. Local line PTT keeps the 1 s stream-stop watchdog of usb-audio.md 6.3.**
61. **How does the radio tell a remote key from a local one?** The 2 s lease needs an explicit hold-key message and the 5
    s watchdog counts polling. Which applies depends on whether a key is remote or local, and the radio has no stated
    way to tell. Options: the app declares it in the hello or the hold-key message and the radio trusts it (so the app
    alone selects the limit, and a program that never says "remote" gets the longer watchdog); the radio infers it from
    the source of the key (the port, the session or the pairing); or every key is treated as remote unless the owner
    marks a session local at the radio.
    **DECIDED (owner, 2026-12-22, all recommended): C. Every key is remote unless the owner marks a session local at the radio. A standard CAT or RTS program may key once the owner marks the session local at the radio, and the local mark replaces the hello for that session. The pairing code and the 2 s lease apply to remote keys and app sessions. The local-marked session is armed and tethered (later pick, owner, 2026-12-22).**

62. **The button path's limits for local sessions.** tcp-services.md 5.1 gives the button path a 4 s limit per press
    (repeated every 2 s), a 3 minute limit and a key released after 10 s. Decision 7 carries them over, and question 32
    (decided) did not cover them for the computer's own sessions. Options: local sessions keep all three limits; local
    sessions keep only the 5 s CAT watchdog and the TOT; or the owner sets other figures.
    **DECIDED (owner, 2026-12-22, all recommended): A. Local sessions keep all three limits: 4 s per press, 3 minutes and a key released after 10 s.**

## Not verified

- Flash numbers are from `config/crucible.mk` (about 15 KB for the page, on `main`), `docs/feature-matrix.md` (the
  DM-1701 column on `main`; the MD-9600 figures on `releases/0.16` only, see the header) and usb-audio.md 2.1 and 7.
  No build was made for this record, and no radio was touched.
- The table of what the pages do comes from reading the code (`main`, checked against `releases/0.16` for `http.c`, `webctl.c`, `radio_ctl.c` and `webctl_assets/` only; one comment line differs). A function that only shows up at run
  time on a radio is not in it. The review of this record should look for any such function.
- The MD-9600's free RAM is not stated or measured anywhere in this record.
- Whether phase 1 fits the flash and RAM of the MD-9600 is not known. The screen, button and function API cost has
  no estimate. It is measured first (answer 11).
- The owner's answers of 2026-12-22 were relayed to this record. They were not checked against the code, and answers
  16 and 17 describe behavior that does not exist yet.
- The MD-9600 facts above come from the hardware page and were not rechecked on a radio. VBUS sensing off is marked
  unverified there. PC3 is marked unverified in the pin tables, with bench levels in section 19.9. PC8 is marked
  unverified in the early pin tables and checked in the section 19 pin table.
