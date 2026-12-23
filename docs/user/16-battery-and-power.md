<!-- SPDX-License-Identifier: MIT AND GPL-3.0-or-later -->
<!-- Copyright (c) 2026 David Behnke -->

# Battery and Power

The battery, power level and power switch values depend on the radio. The [Radio reference](23-radios.md) has them
for each radio. A radio without a battery (a mobile on a fixed supply) has none of the battery items in this chapter:
no battery icon or percentage, no Battery saver or Low battery warning setting, and no battery warnings.

## Battery level

The status line shows the battery as an icon and a percentage. On a small screen a page's title takes over the
status line, so the battery shows on Home and on the larger screens' pages. The percentage turns to the warning color at the low
battery warning level and below. The level is set in **Settings > Power saving > Low battery warning** (15 % by default).

The radio reads the battery once a second. It doesn't read it while transmitting or for 3 s after, because the
voltage sags under transmit. The percentage stays where it was while you transmit.

### Battery graph

On radios that measure battery voltage, open **Settings > Power saving > Battery graph** (or press **OK** in
**Tools > Diagnostics**) to plot measured battery voltage against elapsed time since power-on, with the starting and
current voltages shown above the graph. Sampling follows the same rule (none during transmit or for 3 s after) and
continues while the screen is off or scanning. On long runs the history rescales in RAM so the starting reading stays
on the left edge. Turning the radio off clears the history; nothing is written to flash. Radios that cannot measure
battery voltage hide this screen.

## Low and critical battery

At the low battery warning level the radio shows the banner "Battery 15%: charge soon" (with the actual percentage)
and plays the low battery beep. The warning repeats every 5 minutes while the battery stays at or below that level.
It stops once the battery is 3 % above the level (charged).

Most radios also have two voltage thresholds. Whichever warning comes first applies.

| Level | What the radio does |
|---|---|
| Low | Low battery beep (800 Hz, then 600 Hz), again every 2 minutes. The backlight is limited to 30 % |
| Critical | Critical beep (600 Hz three times), again every 30 s. Every transmission is refused |

Three readings in a row below a threshold change the level. The level goes back up when the battery is 0.2 V above
the threshold. A radio without voltage thresholds has the percentage warning only.

## Transmit power

Each radio has its own set of power levels. Each channel's power comes from the codeplug. A channel without one uses
the radio's default level. Set it in **Settings > Talk & listen > Default TX power**: choose
**Factory default**, or any of the radio's supported levels. A channel with an explicit power keeps its own
level. Changing the default reloads the current channel and clears temporary changes.

In the channel editor, **Power** offers every supported level and **Radio's (level)** to inherit the
current radio default. Names follow the transmit band where the board provides different labels.

| Way to change it | Levels |
|---|---|
| **\***, **1** | Opens a picker with every supported level; **OK** applies the selected level, **Back** cancels |
| **Power level** key on Home | All of the radio's levels, one per press (radios with that key only) |

Both changes are temporary on a saved channel. Hold **OK** on Home to save the level to the channel.
The VFO keeps its own power across restarts. Builds without `CONFIG_TX_POWER_MENU` omit the default-power menu.
Quick Power cycles through the lowest, factory default and highest levels. If the factory default is the lowest
or highest and the radio has at least three levels, the second level serves as the middle stop. On a radio with
one or two levels, Quick Power uses those levels. The channel editor still offers every level.

Power levels use the radio's calibration. Use the lowest power that reaches the other station.

### Power calibration on the radio

Some radios have **Settings > Advanced > Power calibration** ([which radios](../feature-matrix.md)). It sets the
power of each level on a frequency you choose, and you do not need a computer. You need a wattmeter and a dummy load.

**Caution:** Measure with a dummy load, in a place where you may transmit. Too much power can damage the radio.

1. Unplug the programming cable, which can act as PTT on some radios. Connect the wattmeter and the dummy load.
   Open **Power calibration** and press **OK**.
2. Choose one of the four slots. For an empty slot, type the frequency and press **OK**.
3. Choose a power level.
4. Hold **PTT** and read the wattmeter. Press **Up** or **Down** to change the power, then release **PTT**. The radio
   stops by itself after 30 seconds or at the transmit time-out. With Busy Channel Lockout on, the radio refuses a test
   on a busy channel, as it refuses any transmission there, and the refused press disarms the test. Release **PTT** and
   wait for the channel to clear, then arm the test again before you hold **PTT**: press **Up** or **Down** to change
   the value, or press **Back** and choose the level again to test the same value.
5. Press **OK** to keep the value, then set the other levels.
6. Choose **Save slot**, check the list and the 10 MHz block it names, and press **OK**.

The screen shows the change and the stored value, such as **+3 (68)**: three steps above the radio's own value,
stored as 68. On most radios a level stops at the radio's limits and never passes the level above or below it, and the
screen says so when you reach a limit.

At a limit, the arrow toward that limit changes nothing and does not arm a disarmed test again. To test the value at
the limit after a refused press, press **Back** and choose the level again, or press the other arrow once and then
the arrow toward the limit.

Some radios leave the range to you. A level then goes from 1 to 255, whatever the other levels are set to. When a value
is higher than the radio's factory **High**, the screen shows **Above factory High**. Nothing above that value has been
measured, so it can damage the radio.

A saved slot applies to every channel and VFO frequency in its 10 MHz block. For example, a slot saved at 446.00000 MHz
sets the power from 440.00000 to 449.99999 MHz. Each block holds one slot, and the save and clear pages show the block.
Outside every slot's block, the radio uses its own levels. A calibration from an older firmware can have two slots in
one block. Each of those slots then applies only on its own frequency, until you clear one of them. The other slot then
applies to the whole block, and the clear page says so before you confirm.

**Undo last save** puts a slot back as it was before your last change, and **Clear slot** returns that block to the
radio's own levels, or to the other slot in the block. After you clear one slot of such a pair, **Undo last save**
puts that slot back beside the other one, so the pair applies as before. The radio refuses the Undo only while a slot
that was not in the block at the clear is there now: the other slot after you changed it, or a slot saved in the block
since. The radio then names the slot that is in the way. If you cleared both slots of the pair, **Undo last save** puts
back only the slot you undo, and that slot then applies to the whole block. After a restore from a computer, **Undo
last save** in any restored slot puts back all the slots the restore changed, as they were before the restore. Undo
and the calibration survive a restart, and a factory reset keeps them. A level that shows **Not used** has a stored
value outside the radio's current limits, and the next save removes it.

An update from Crucible 0.15.10 keeps the slots and their Undo as they were. On a radio without this menu, the levels
saved earlier still apply.

### Back up the calibration

Back up the slots from a computer. In the Codeplug Editor's **Radio** tab, open **Calibration backup**, then select
**Save calibration to file** or **Load calibration from file**. The radio needs the calibration menu and Crucible
0.15.10 or later. The editor does not set power values, so use the radio's own menu to calibrate.

Before a load writes anything, the editor tunes the VFO to each slot's frequency and checks every slot. Then the
editor writes the slots and reads them back, and the radio shows a list of the restored slots. Afterward, the editor
puts back the VFO's frequencies, transmit offset, mode and tones, and names any setting that could not be put back.
While the radio is on a temporary channel, the editor stops before changing anything.

What a load guarantees depends on what the firmware on the radio can do. `rfoundry_debug.py patune slots --load` works
the same way:

| Firmware on the radio | Before the first write | If a load stops before the end | Undo last save after a load | Two slots in one block |
|---|---|---|---|---|
| This release | The radio checks every slot, including each slot the load clears | Nothing is written. Load the file again | Puts back all the restored slots together | Loaded back as a pair |
| A test build whose radio checks the slots but stores each write as it comes | The radio checks every slot, including each slot the load clears | The editor says how many writes were made and names each slot written. Load the file again | Puts back all the restored slots together, or each slot on its own on a 0.15 test build | Refused before any write |
| Crucible 0.15.10 | The editor checks every slot by the rules of that firmware | The editor says how many writes were made and names each slot written. Load the file again | Puts back each slot on its own | Refused before any write |
| Other firmware | The editor refuses the load | Nothing is written | Not changed | Refused |

If the radio stops answering just as the last write of a load is made, the editor reads the slots back to find out
whether the load was stored. When the slots cannot be read either, the editor says that the result is unknown, so
check the slots before you transmit.

With Crucible 0.15.10 on the radio, the editor cannot put back a VFO split, so the editor stops before changing
anything. Set the VFO to simplex or update the firmware, then try again.

A radio keeps three slots, or four with the calibration menu. A file with four slots in use does not load on a radio
that keeps three. A file with three slots loads on a radio with four, and the fourth slot stays empty.

A file saved from a radio with two slots in one block marks those slots, and loads back as the same pair. Two kinds of
file can hold such a pair without the mark. A file with three slots comes from a firmware that kept each slot on its own
frequency. A file with four slots saved with Crucible 0.15.10 has no marks either. That firmware used the first slot of
a block on every frequency of the block, even where two slots shared the block, so after the load each slot of the pair
applies only on its own frequency, as this release uses a pair. Only this release can load a pair back. On other
firmware, the editor refuses such a file before writing anything. For the same reason, the editor refuses a load that
could stop with one slot of a pair the radio holds alone in its block, with values that neither the radio nor the file
has there. That slot would then set the power for the whole block. For example, a load that clears both slots of the
pair is refused. A load that first updates one slot of the pair and then clears the other slot is not refused, because a
stop between the two writes leaves both slots in the block. After a load, a slot that applied only on its own frequency
and is now alone in its block applies to the whole block, and the editor names each such slot.

A clear asks first and names what then applies in the block. The radio refuses the clear when a slot in that block
changed after you confirmed, for example from another computer, and the editor then writes nothing and asks again. Only
this release can check the block, so with older firmware the editor does not clear slots. To clear a slot from the
editor, update the firmware.

Calibrations saved by unreleased test builds are not supported. When the radio cannot read one, the radio uses its
own levels and the **Power calibration** page says that the calibration was not loaded, so calibrate the levels again.
After an update from such a build, check each level with a wattmeter before you use the radio on the air.

A firmware without the calibration menu keeps three slots and drops the four slots of the menu, so installing one
loses the calibration. Save the calibration to a file first, then load the file after you install a firmware with the
menu again.

## Backlight

**Settings > Display > Brightness** sets the backlight level. Quick settings has it too (**\***, **9**).
On some radios a dimmed screen goes to full brightness while transmitting or receiving a signal, to keep the
backlight out of the audio, and returns to its set level when idle. Key beeps leave the brightness as set.

**Settings > Display > Backlight Dim/Off** sets two times: when the backlight dims to a fifth of the brightness, and
when it goes off. `30s/2m` dims after 30 s and goes off after 2 minutes. `30s/dim` dims after 30 s and stays on,
readable at a glance (on a desk or a bench), at the cost of some battery. Any key brings it back; with the
backlight off, that key only turns it on, except PTT, Monitor, Monitor (hold) and Emergency, which act at once.

The backlight also comes on for what needs you:

| Comes on | Stays as it is |
|---|---|
| A call you hear (DMR), or a signal that opens the squelch (FM) | A DMR call on a talkgroup you don't listen to |
| A message, call alert, private call or emergency | The radio's own data: ARS registration, ACKs, location answers |
| Your own transmission, or a refused PTT | Timed beacons (APRS), roaming probes, hotspot traffic |
| | Broadcast FM that keeps playing |

## Battery saver

**Settings > Power saving > Battery saver** puts the receiver to sleep on an idle FM channel. After 10 s without activity the
receiver sleeps and wakes for 100 ms at a time to listen. It is off by default.

A carrier heard during a listening window keeps the receiver awake so it can check the channel's RX tone. With
squelch set to Open, the saver uses the default squelch level to detect a carrier. A weaker call can be missed
while the receiver is cycling. A carrier with the wrong tone or no tone keeps the receiver awake with the speaker
muted and can use more battery. The idle delay starts again when the carrier clears.

These stop the battery saver:

- a key press, monitor, scan or VOX;
- a DMR channel, or hotspot mode;
- a channel the codeplug marks "no battery saving".

## Auto power off

**Settings > Power saving > Auto power off** switches the radio off after a time without use: Off, 30 min, 1 h or 2 h (Off by
default). A key press, a call received or sent, a scan and hotspot mode count as use. One minute before, the radio
beeps and shows "Switching off in 1 min / Any key keeps it on". Any key cancels it.

On a radio with the power switch on its volume knob, the knob is still on when auto power off acts. Whether each
radio can cut its own power then is in the [Radio reference](23-radios.md). A radio that can't cut it comes back up
after 2 s, shows "Couldn't switch off / Turn the knob off", and keeps running as before.

## Turning off

Turn the radio off with its power switch. On the handhelds this is the volume knob, turned counterclockwise until it
clicks. Where the radio sees the switch, it finishes what it is doing (an ARS deregistration, at most 3 s), saves its
settings and switches off. The [Radio reference](23-radios.md) describes the power switch of each radio.
