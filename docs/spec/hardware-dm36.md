<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 The RadioFoundry Authors -->
<!-- Copyright (c) 2026 David Behnke -->

# Baofeng DM-36 hardware

## 1. Board

The board marked DM36-C7000-V2.0 uses an HR_C7000, an FD6818B and a 240 × 320 color panel. The owner’s handset reported stock version DM36.NRFB.01.020 and bootloader BFUV36-V1. The programming jack carries the wired host link. USB-C on the battery supplies charging power. [HR_C7000 platform](platform-hrc7000.md)

## 2. Reset and program flash

The application starts at 0x0300C000. The first 48 KiB of the 1 MiB program flash contain the factory bootloader. The linker reserves program flash from 0x030E8000 for the codec slot. A codec-free build boots and can exercise the user interface and debug link.

### 2.1 Codec windows

The NRFB.01.020 codec profile identifies the code and tables by hash. Tables load at 0x18000EFC and end at 0x18003E74. The NRFB.01.026 profile has the same code length and entry points; its tables load at 0x18000F8C and end at 0x18003F04, where the linker script's table window ends. For DMR voice the owner can merge the codec from their matching program-flash backup. The repository contains the placement map and hashes. [Codec placement](codec-placement.md#hr_c7000-radios)

## 3. Wired programming

The programming jack uses UART0 at 115200 baud. Power up on the cable and use the debug link to read the board name and revision. The battery's USB-C socket provides no data link. For the first install, use the supervised boot-ROM stub procedure with verified backups of both flashes. The DM-36 board profile excludes the factory updater. [Board installation instructions](../../boards/dm36/board.toml)

## 4. GPIO

### 4.1 Boot state

The common initialization latches power, disables both PA selects, and mutes the amplifier. The board then applies its reset levels before setting the three final GPIO direction registers. The module enable at PTB16 and keypad backlight at PTB8 stay configured as outputs with their latches low. The board preflash host test exercises initial GPIO values and verifies the resulting levels and directions. [Board initialization](../../boards/dm36/io_init.h)

## 5. Controls

### 5.1 Knobs

The top channel encoder uses PTB7 and PTB6, with two transitions per detent. The separate volume/power knob is a potentiometer on ADC0. The firmware maps its measured taper to the speaker volume steps.

### 5.2 Keys

The keypad shares pins with the display. The two side keys have their own active-low inputs. The board pin definitions give the matrix ordering and GPIO assignments. [Board pins](../../boards/dm36/pins.h)

**Open check (RadioFoundry #2094).** RadioFoundry reports the two side-key pins reversed on a DM-36: SK1 pulling PTB5
(0x25) low and SK2 pulling PTB9 (0x29) low, while `pins.h` has SK1 on PTB9 and SK2 on PTB5. No Crucible DM-36 has
been checked, so the pins are unchanged. Before any swap, read both pins over the debug link with a key held:

| Step | Command and result |
|---|---|
| Idle | `rfoundry_debug.py pin PTB5` and `pin PTB9` both read high |
| Hold the key under PTT | Note which pin reads low (no `--dangerous`, so the pin is only read) |
| Hold the key above it | Note which pin reads low |
| Record | The pin each physical key pulls low, the radio's label for it and the firmware's `KEY_SK1`/`KEY_SK2` action |

The swap in `pins.h` follows only when the key the radio's bootloader hold calls SK1 (the bottom side key,
`boards/dm36/board.toml`) pulls PTB5 low.

## 6. Module power

Firmware drives PTB16 low during board initialization to disable the fitted module. The board uses the programming cable for host traffic.

## 7. Display

The shared ST7789-class display driver drives the 240 × 320 panel over the i8080 bus. Verify the visible edges and backlight on the handset. [Panel reset and initialization](display-st7789.md#reset-and-initialization)

Quick Watch Stage 2 bars and Stage 3 Last heard are on for this board when `SCAN` is on (`config/crucible.mk`):
style A bars with blended theme-color history, a PTT line under the bars, listening pips, the assignable key, and
T2 Last heard from the shared `scan_heard` store. A live call shows the caller large, a cycling detail line, the
slot name, a live bar, and the slot strip. Flash measured 2026-12-20 (azimuth GCC 15.2 merge gate:
822,880 B / 78,240 B free in the 880 KB app region). Spec: [radio-features.md](radio-features.md) 2.2a.

## 8. Radio

The FD6818B provides the RF path for the HR_C7000 baseband. The rated bands are 136–174 and 400–470 MHz. The board's UHF tuning table extends to 480 MHz. Airband, broadcast and extended coverage entries are receive-only. The extended coverage beside the synthesizer's gap follows the RF section start-up finds: 480-628 and 761-880 MHz on set-up A, 480-584 and 740-880 MHz on set-up B ([synthesizer lock](rf-fd6818.md#synthesizer-lock)). These are the DM-32UV's measured edges: the DM-36 has the same FD6818 RF sections, and no DM-36 has been measured. [FD6818 bus timing](rf-fd6818.md#bus-timing)

### 8.3 DMR receive and key-up

The measured UHF receive setting on the owner's handset is FD6818 register 0x48 = 0xB2F8 in DMR mode. The FD6818's AFC is off in DMR (0x73 = 0x6691); FM keeps the power-on word 0x6681. The board sets the PA drive once at key-up without an initial boost. Absolute output power at each setting requires a wattmeter. The earlier conducted measurements used a build with a software PA drive ceiling. A bench that relies on that ceiling requires the image that implements and reports it.

Crucible uses -L, L, M, H, and H+ on both bands. L, M, and H use the factory Low, Mid, and High drives
at the transmit frequency. -L follows L and H+ follows H until tuned. The Codeplug
Editor can override all five levels and all three calibration rows on both bands. Measure output into a dummy load
with a wattmeter before and after changing a value.

### 8.4 Airband entry

On set-up B, airband entry writes bandwidth register 0x43 = 0x0048, then 0x47 = 0x6740, 0x4A = 0x5450 and 0x13 = 0x03FF. The sequence preserves volume register 0x48. In FM the gated AF word is 0x6042 when muted and 0x6142 when open.

### 8.5 FM squelch

The DM-36 sets `BOARD_FD6818_FM_SQL_RSSI` to 1 in `boards/dm36/pins.h`, so in FM its squelch value is
`fd6818_fm_sql_noise`: the noise reading less the strength over a learned floor. It uses the same band offsets and
floor rules as the DM-32UV, whose receiver and radio file it shares; they were measured on the DM-32UV, not on a
DM-36. Not yet checked on a DM-36: its idle and carrier readings (`fd_noise_raw`, `fm_sql`, `fm_sql_floor_*`,
`fm_sql_credit` among the debug link's board keys) still need a measurement.
[FM squelch value](rf-fd6818.md#fm-squelch-value)

### 8.6 P25 Phase 1 receive filter

Ported from RadioFoundry #1825. On set-up B, the 4800-symbol/s C4FM receive path uses 0x43 = 0x3028. At a −2 kHz
offset on one UHF handset in RadioFoundry's measurement, the narrower 0x3048 setting split a single transmission into
multiple calls. Opening the session selects the filter after the initial tune. Retunes keep it, and closing the
session restores the digital receive bandwidth. FM uses the channel bandwidth. DMR, NXDN and P25 Phase 2 keep 0x3048.
The AF level (0x48 = 0xB2F8), tracking (0x7E = 0xB03F) and transmit settings stay the same. Set-up A and the DM-32UV
do not define `BOARD_FD6818_B_C4FM_BW`, so they keep their filter.

Transmitting during an open P25 session (set-up B). The air provider keys once, at its first RF TX interrupt, and
holds the transmitter to the end of the transmission. It turns the receive copy off for that time, so the radio
receives nothing between bursts. Step by step:

| Step | Register 0x43 |
|---|---|
| TX entry (`tx_start`, the board is in its digital mode) | Written with the DMR word 0x3048, over 0x3028 |
| The one switch to TX (`burst_on`) | Not written |
| End of the transmission (`tx_stop` in the provider: the switch back to RX with `burst_off`, then the receive copy on) | Not written: the set-up B burst tables write only 0x52 and 0x30. The copy receives at 0x3048 |
| `AIR_EV_TX_DONE` reaches the core, which calls `tx_off` (a normal retune, `rx_tune`) | Written from `digital_rx_bw()`: 0x3028 while the P25 session is open |

So 0x43 holds 0x3048 from the TX entry until the core's `tx_off` runs, including the first receive after the
transmission. The DMR-only turnaround that skips the retune (`dmr_tx_end`) is not used by P25.

`receiveControlTest` (`test_p25_tx_turnaround`) runs the board's `tx`, `burst_off` and `tx_off` with a stand-in for the
driver's burst switch that follows the driver's rule (set-up B writes only its burst tables). It does not run the
provider or the driver, and it does not see the window between the receive copy coming on and `tx_off`.

Not yet checked on a Crucible DM-36 or on a repeater. The side keys are not part of this change.

Bench steps. The HIL test (`boards/dm36/hil/test_dm36_p25_filter.py`) only observes. It is marked `observe_only` and
takes the `radio_observer` fixture: the open debug link, without the `radio` fixture's start-up (auto lock and
language reset, the test TX limit) or its restore, PTT release and TX limit after the test. It reads 0x43 on the
channel the operator chose and sends no key, BACK or mode request, so a temporary power or talkaround stays as it is.
It skips while a scan, Quick Watch or Dual Watch is on or held, and while the radio transmits (core `state` tx or
tx_denied, where 0x3048 is the right word on a P25 session). It samples the view and 0x43 in turn (view, view, 0x43, view, 0x43, view), 0.3 s apart, and judges the word only when
every view shows the same channel (mode, zone, channel number and name, receive and transmit frequency, VFO), the same
receive state (idle or rx) and, on a P25 channel, the same P25 transmit counters (`p25.tx_calls`, `p25.tx_syms`,
`p25.tx_failed`, `p25.tx`), and both reads agree. Any change in between skips, so a transmission that began and ended
between two idle views, which leaves 0x3048, is inconclusive and not a failure. A wrong word on a steady channel fails.
Limit: a build whose view lacks one of those counters cannot rule that transmission out, so only a 0x3048 on a P25
channel skips there. Any other stable wrong word (such as 0x0000 or 0x5028) fails, and a correct 0x3028 passes. Run it from `tests/hil`, which holds the plugin (a
standalone `pytest boards/dm36/hil/...` fails to import), once per channel:

    python3 -m pytest tests/hil -k test_dm36_p25_filter --radio-port <port>

| Step | Expect 0x43 |
|---|---|
| On a DMR channel, run the test | 0x3048 |
| On a P25 Phase 1 channel, run the test | 0x3028 |
| Change from the P25 channel to the DMR channel with the radio's own keys, read with `rfoundry_debug.py reg` (chip 0, register 0x43) | 0x3048 |
| Key a P25 transmission, read after it ends and again after a second | 0x3028 (the settled state only) |
| NXDN channel | 0x3048 |
| FM channel | 0x3028 at 25 kHz and 0x3048 at 12.5 kHz: the FM filter, not the P25 one |

A manual read after a transmission shows only the settled state. It cannot show that 0x43 held 0x3048 from the TX entry
until `tx_off`: that needs a timed trace of the register across the end of the transmission.

## 9. Audio and power

### 9.1 Speaker route

PTB15 selects the audio source and PTB14 follows the radio mode. The FD6818 AF output is gated during FM receive. For direct analog speaker audio, FD6818 register 0x48 keeps its low nibble at 1 and advances bits 9–4 from 0 at step 1 to 63 at the top step, about 2 codes per step. In an earlier receive-only bench sweep, codes 3 to 63 in increments of 4 produced increasing levels at the modem input. Code 0 at step 1 was chosen by ear for quiet rooms. When APRS takes that input, the firmware restores the APRS gain map. At step 0 the receive path keeps the speaker amplifier off, including when the APRS listener starts or stops with squelch open. DMR listening volume uses the HR_C7000 line-out gain and preserves the modem input level.

### 9.2 DMR receive hiss

In DMR the FD6818 AF output stays on because the modem demodulates it, and it also reaches the speaker amplifier after the volume control. With the amplifier on and no speech, the speaker line measured -55 dBFS. Muting the FD6818 AF output, or turning the amplifier off, brought it to the -97 dBFS floor. Cutting the codec output mid-call removed the voice but not the hiss. The board turns the amplifier off after 15 decoded voice frames (300 ms) whose peaks stay at or below 400, and back on at the first louder frame. The decoder's silent frames peak at 10–72. The gate applies only while DMR receive audio alone holds the amplifier.

### 9.3 ADC connections

ADC0 measures the volume knob and ADC2 measures the battery. This board does not supply a VOX hook. [Platform microphone level](platform-hrc7000.md#microphone-level)

### 9.4 Battery scale

The owner's handset gave 103 ADC counts per volt. Verify the reading against a meter on another handset.

### 9.5 Volume taper

The board uses nine points from sweeps of the volume knob to interpolate its position. The host test checks the FM gain steps and the mute end of the range.

### 9.6 Broadcast receiver

The receiver uses PTA25 and PTA26 for the control bus and an active-low enable on PTA29.

## 10. Data flash

The owner's 16 MiB SPI NOR reported JEDEC ID 85 20 18. Populated stock ranges extended through 0x6E7FFF.

### 10.1 Calibration

The factory calibration is in the page pool below 0xC9000. The owner's handset had one page tagged 2 at 0x78000. A calibration reading from an earlier build is evidence for that handset only.

### 10.3 RadioFoundry storage

The DM-36 uses the [16 MiB data flash layout](platform-hrc7000.md#data-flash-layout). Its open-firmware region ends at 0xE00000. The next MiB stays reserved before the native codeplug at 0xF00000; with `CONFIG_VOICE_PROMPTS` it holds the voice prompt pack ([voice-prompts.md](voice-prompts.md) 7).

The sector at `0x71F000` stores power tuning overrides. A backup restore preserves this sector. **Back to factory**
clears the overrides and resumes using the factory calibration at its original location.
Guided calibration uses one VHF profile and two independent UHF profiles. Each profile stores five drive steps
at a frequency selected by the operator. The radio estimates drive on other channels in the same range from the
local factory High drive. [Guided calibration in the Codeplug Editor](../../site/crucible/docs/channels.md#guided-calibration)

## 11. Bring-up checks

Keep complete program- and data-flash backups before installing an image. The owner's integrated build has separate handset results. On this standalone build, check the wired link, display, keypad, both knobs, battery reading and calibration before any RF test. Check FM and DMR receive and transmit with a second receiver, voice with an owner-supplied codec, and power on a meter. [Handset results from the integrated build](https://github.com/RadioFoundry/RadioFoundry/pull/607#issuecomment-6942014561)
