<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
<!-- Copyright (c) 2026 David Behnke -->

# 011. Voice prompts: language packs in external flash, IMA ADPCM, callsigns from position-aware clips

| | |
|---|---|
| Status | Accepted (2026-12-03) |
| Date | 2026-12-03 |
| Target | 0.10.0 (was 0.9.0 until the releases moved up one for D-STAR, 2026-12-03) |
| Decides | What the radio speaks, the phrase list and its keys, the pack format, where a pack is stored on each radio, how it is loaded, the codec, how callsigns are spoken, how prompts share the speaker with receive and stay off the air, the switch, and the text-to-speech source and its license |

## Context

The owner asked for voice prompts (2026-12-03):

> make it language agnostic.. we'd have the phrases defined in english, and our release would be english, but make it
> so anyone could make a language pack if they wanted to. for compression i would use something light that decoding
> wouldnt require a lot of cpu power. it should be able to read callsigns and not sound robotic.

1. **Nothing exists.** The radio has beeps only ([radio-features.md](../../spec/radio-features.md) 4). The beep player
   already has what a prompt player needs: 8 kHz PCM through `hal_audio_t`, its own stream when the radio is idle,
   mixed into the DMR voice stream otherwise (`beep_mix`), the volume rules, and the hold-off on boards whose beeps
   can't sound while DMR transmits (`CAP_BEEP_NOT_ON_AIR`). ADR 010's comparison with OpenGD77 lists voice prompts as
   the one large gap.
2. **The open-firmware layout has a voice prompt slot, but it is not usable.** The open-firmware image reserves an
   area at `openfw_flash + 0x8F400` for prompts. Crucible's ID database (format 'n') uses it as storage
   (`IDDB_AREA2_VP`, `core/codeplug/dmr_iddb.c`), the CPS is told "no voice prompts" (`cps_openfw.c`), and the
   area is about 165 KB, too small. Prompts for other firmware are made for its own codec. Crucible ships no AMBE codec.
3. **OpenGD77's public user guide** (read only; its code stays out). Prompts are a file loaded by its CPS, separate
   from the firmware. Three levels: level 1 speaks key presses, menu items and values as the user moves through them;
   level 3 adds channel and talkgroup names. One side key repeats the last prompt and stops a prompt that is playing.
   Its prompts are made with an online text-to-speech service. The guide gives no codec, storage size or callsign
   reading.
4. **The audio source.** The Mutara voice server 1.4.0 runs text to speech with Kokoro-82M v1.0 (ONNX, through
   kokoro-onnx 0.6.1). It is a build tool here: the radio never talks to it. Its API takes plain text (400 characters
   at most, no SSML, no phoneme input) and returns 24 kHz mono 16-bit WAV, normalized to -20 dBFS RMS. The same text,
   voice and speed always give the same bytes. When the server times out, a Mutara node falls back to a different
   built-in voice, so a pack build calls the server directly and checks `GET /health` for `kokoro-v1.0`.
5. **The radios.** The six radios in crucible.toml `[radios]`. The STM32F4 radios run at 72 MHz (ADR 006, "The
   CPU"), the HR_C7000 radios at 168 MHz.

### Free external flash

From each board's `hal_flash_map_t` and hardware page. The ID database grows from `openfw_flash + 0xB8000` up to
`openfw_end` (`dmr_iddb.c`), so space below `openfw_end` is not free.

| Radio | Data flash | Map | Largest free range |
|---|---|---|---|
| DM-1701 | W25Q128, 16 MiB | `boards/uv380_family/flash_uvf.c` | 0xF40000-0xFFFFFF, **768 KB** (above the staging area and the satellite TLE) |
| MD-UV380 | W25Q128, 16 MiB | the same file | 0xF40000-0xFFFFFF, **768 KB**. u77 took 0x01E000 (4 KB, power tuning) |
| MD-9600 | W25Q128 class, 16 MiB | `boards/md9600/store_md9600.c` | 0xF40000-0xFFFFFF, **768 KB** |
| DM-36 | Puya, 16 MiB | `boards/dm36/board.c` | 0xE00000-0xEFFFFF, **1 MiB**: `openfw_end` is 0xE00000 and the next MiB is "reserved" with no user ([hardware-dm36.md](../../spec/hardware-dm36.md) 10.3) |
| DM-32 | GD25Q128 class, 16 MiB | `boards/dm32/board.c` | **None**: the ID database room runs to `openfw_end` 0xF00000, the native codeplug area above it |
| DB25-D | 256 MB SPI NAND; the 2 MB NOR holds the program only | `boards/db25d/flash_db25d.c` | **None** in the logical map (2.375 MB, full). NAND blocks between the vendor's data and block 1920 look unused, but the vendor firmware's use of them is not checked ([hardware-db25d.md](../../spec/hardware-db25d.md) 6.6) |

The 1 MiB native codeplug area on every radio is not built yet (`codeplug-native.md` 4), but it is upstream's plan.
This record does not take it.

### Codecs measured

Measured on the host (Apple M4 Pro, `cc -O2`) and in instructions on a Cortex-M4F (`-Os`, the firmware's level, qemu
`mps2-an386` with `-icount`). Codec 2's count, 439k instructions per 20 ms frame on average and 481k at most, matches
ADR 006's count on the CK803S emulator (438k / 479k), which supports the method. Cycles are estimated as instructions
x 1.2 to 1.5, ADR 006's factor for flash wait states, and the C-SKY count is taken as equal to Thumb-2's. No codec has
been timed on a radio yet. Quality: PESQ (narrowband) on 28.5 s of speech: TTS with a spelled callsign, and the
repository's synthesized test speech (`tests/data/voice`). PESQ ranks waveform codecs; it is not valid for vocoders,
which need a listening test.

| Codec | Bytes per second | M4 instructions per 20 ms, avg / max | CPU at 72 MHz (est.) | CPU at 168 MHz (est.) | PESQ, TTS / test speech | Decoder flash / RAM | In the image now |
|---|---|---|---|---|---|---|---|
| mu-law (G.711) | 8,000 | 2.7k | 0.2-0.3 % | 0.1 % | 4.06 / 3.72 | < 0.5 KB / 0 | No |
| **IMA ADPCM 4-bit** | **4,000** | **6.4k** | **0.5-0.7 %** | **0.2-0.3 %** | 2.57 / 2.92; **2.92** on TTS with a trellis encoder | **0.4 KB / 4 B** | No (new code) |
| IMA ADPCM 3-bit, 2-bit | 3,000, 2,000 | about 6k | < 1 % | < 0.3 % | 1.90 / 2.21, 1.68 / 1.74: granular noise | 0.4 KB / 4 B | No |
| G.726 32 kbit/s | 4,000 | not measured, est. 150-250k | est. 12-25 % | est. 5-10 % | 3.56 / 3.77 | needs a port | No |
| Codec 2 3200 | 400 | 439k / 481k | 37-46 % (worst frame 40-50 %) | 16-20 % | 2.72 / 2.83; buzzy, smears F and S | 16.2 KB / 3,060 B + 1,444 B stack | Yes (M17) |
| IMBE 4400 (`core/mbe`) | 550 | 191k / 296k | 16-20 % (worst 25-31 %) | 7-9 % (worst 11-13 %) | 3.34 / 2.87; metallic | 8.5 KB / 3,448 B | Yes (P25) |

IMA's error is broadband hiss, which PESQ punishes hard, but it keeps the fricatives: the F and S of a spelled
callsign stay apart. The vocoders are parametric and risk merging F and S, and "eight" and "A". They are in the image
already, but their working memory is the M17 and P25 voice blocks, so a prompt during a call in that mode would compete
with the call. The decoded test files (WAV, not committed) are listed in the u80 card's note for the owner to hear.

## Decision

### 1. What the radio speaks

Settings > Sound > **Voice prompts**: Off, 1, 2, 3. Prompts follow the beep volume rules.

| Level | Speaks |
|---|---|
| 1 | Each menu item and screen title as the cursor reaches it; a value as it changes; digits and letters as they are typed; mode, channel up/down as a number; battery and the clock on request. Errors keep their beep |
| 2 | Level 1, plus the channel and zone name on a change, the VFO frequency, the talk target, and the scan stop |
| 3 | Level 2, plus the caller's callsign (or ID) after a received call ends |

- A new key action, **Say again**, repeats the last prompt; pressed while a prompt plays, it stops it.
- A new key action, **Say status**, speaks the channel, the mode and the battery.
- A new key press stops the prompt that is playing and starts its own, so fast navigation is not held back.

### 2. Keys and the phrase list

A prompt is named by a key, as a translated string is. **One key, one meaning, in every language.**

- A prompt for text the screen shows uses that text's existing `TR` key (`SET_SOUND_TITLE`, `VALUE_ON`). Its speech
  text is the key's English, or the translation in the pack's language. *Amended 2026-12-03 for menu rows and
  values: see [Amendments](#amendments).*
- Speech that has no screen text uses a `VOICE_` key: `VOICE_LETTER_A_INITIAL`, `VOICE_DIGIT_7_FINAL`,
  `VOICE_NATO_A`, `VOICE_POINT`, `VOICE_MEGAHERTZ`, `VOICE_WORD_REPEATER`.
- The list of keys a pack holds, with the level each one needs, is one text file in the tree:
  `core/ui/voice/phrases.txt`. A line is `<level> <key>`, plus `say="..."` where the spoken text must differ from
  the screen text ("CTCSS" is said "C T C S S"). A comment line starts with `#`.
- Speech text for a language is a gettext catalog, `core/ui/voice/lang/<lang>.po`, beside the screen catalogs. It holds
  the `VOICE_` keys and the `say` overrides only. Every other key takes its text from `core/ui/lang/<lang>.po`, so
  the 1,300 translated screen strings are already speech text for those languages.
- `tools/i18n.py --sync` checks the voice catalogs as it checks the others. A missing translation is a warning, not a
  CI failure: a language pack is optional.
- The firmware refers to a prompt by a 32-bit hash of its key (FNV-1a over the key's ASCII). The tool refuses a phrase
  list with two keys of one hash. A pack built from a newer list still plays on older firmware, and the reverse: a
  key the pack does not have is skipped and the radio beeps once instead.

### 3. Codec: IMA ADPCM, 4 bits, 8 kHz

- IMA ADPCM (the DVI/IMA step table), 4 bits a sample, 8 kHz mono: 4,000 bytes a second.
- Encoded off the radio with a trellis (look-ahead) encoder: the output is a normal IMA stream, so the decoder does
  not change, and the quality is better (PESQ 2.92 against 2.57 on the TTS speech).
- Each clip starts with its own predictor (16 bits) and step index (8 bits), so a clip decodes alone and two clips
  join with no state carried over.
- The decoder is new code (GPL-3.0-or-later), about 0.4 KB, with 4 bytes of state, and below 1 % of the CPU on every
  radio. It shares no memory with any voice mode, so a prompt plays during an M17, P25 or DMR call.
- The pack header names the codec. Version 1 knows only IMA 4-bit. A later version may add a denser one for a
  language that does not fit (see Options considered).

### 4. The pack

One file, `crucible-voice-<lang>-<pack version>.cvp`, little-endian, the same on every radio.

| Part | Content |
|---|---|
| Header, 64 bytes | magic `CVP1`; format version (1); codec (1 = IMA 4-bit); sample rate (8000); language tag (BCP 47, 8 bytes, NUL padded); pack version (u32, `YYYYMMDDn`); clip count; offsets and sizes of the index and the data; the pack's total size; CRC-32 of everything after the header; CRC-32 of the header |
| Name, 32 bytes | the voice and its source, for the About screen and the support info ("Kokoro-82M v1.0 af_heart") |
| Index, 12 bytes a clip | key hash (u32), data offset (u32), length in bytes (u24), flags (u8). Sorted by hash: the radio finds a clip by binary search, reading the index from flash, with no RAM table |
| Data | the clips, each a 4-byte IMA header and its nibbles, back to back |

- The radio checks the header CRC at start and the whole-pack CRC when a load commits. A pack that fails either is
  not used: prompts are off, beeps play as before, and Settings says "No voice pack".
- The pack is never committed to the repository (AGENTS.md rule 2). It is built from text when a release is built,
  attached to the release beside the firmware ZIP, and rebuilt the same way at any time: the voice server's output
  is reproducible for the same text, voice and speed.

### 5. Where it is stored

A new `hal_flash_map_t` field pair, `voice_addr` and `voice_size`, as `satellite_*`. The area holds one pack at a time.
**The English pack and every pack must fit 768 KB**, the smallest area, so one file serves every radio.

| Radio | Voice area | Change |
|---|---|---|
| DM-1701, MD-UV380, MD-9600 | 0xF40000, 768 KB | none: the range is free |
| DM-36 | 0xE00000, 1 MiB | uses the reserved MiB under the native area |
| DM-32 | 0xE00000, 1 MiB | `openfw_end` from 0xF00000 to 0xE00000, as on the DM-36. The ID database's room goes from about 7.2 MB to 6.2 MB, the DM-36's size. A measured 133,148-record database takes 3.6 MB in format N and about 1.45 MB in format C ([iddb-compact.md](../../spec/iddb-compact.md) 1); a format N database of more than about 220,000 records no longer fits and needs format C or fewer records. A stored database that runs past the new end fails the header check and must be loaded again; the flasher says so before it writes a pack |
| DB25-D | none in 0.10.0 | `BOARD_NOT_WRITTEN` until a NAND block range is checked as unused on the owner's radio, read only, against the vendor firmware |

### 6. How a pack is loaded

- The Crucible flasher site gets a **Voice prompts** page, built as the Satellite TLE page is: the same shell, the
  same Web Serial or WebUSB debug link, linked from the front page and offered after an update. It lists the packs of
  the release the radio runs, or takes a local `.cvp` file. It checks the header and the size against the radio's
  area before it writes.
- The transport is **CPS-fast** ([cps-fast.md](../../spec/cps-fast.md)), not the satellite command: the satellite
  command has 16-bit offsets and 59-byte chunks, made for 3.4 KB. CPS-fast moves 4 KB blocks with a CRC each, skips
  blank and unchanged blocks, and stages a write under a power-safe record. It gets an area byte: 0 is the codeplug
  image (today's behavior), 1 is the voice area. The radio's VERSION features list `VOICE_PACK` when the build has it.
  A pack update then moves only the blocks that changed.
- The header block is written last, so a cut load leaves no valid pack. Loading a pack does not restart the radio.
- Loading a pack when Voice prompts is Off sets it to 1: whoever loads a pack wants to hear it.

### 7. Callsigns and other spelled text

Concatenated clips, each recorded in the position it is used in. Every letter and digit has three clips: **initial**,
**medial** and **final**. Spoken text takes the initial clip for its first symbol, the final clip for its last, and
the medial clip between. That gives the rise and fall of a person reading out a callsign, instead of one flat clip
repeated.

- **Making the clips.** The tool speaks each symbol `s` in three short lists with fixed neighbors: `s, Q, X.` (initial),
  `Q, s, X.` (medial), `Q, X, s.` (final). The commas give pauses the tool cuts at; it checks that it found three
  parts, trims silence to a 5 ms margin, and fades each end over 5 ms. A cut that fails stops the build and names the
  symbol.
- **Joining.** 70 ms of silence between symbols, 10 ms crossfades at the joins, each clip's loudness matched in the
  tool. The gap is one value in the pack header, so a language can choose its own.
- **Phonetic alphabet.** A setting, Callsigns: **Letters** ("K F 8 S", the default: short) or **Phonetic**
  ("Kilo Foxtrot Eight Sierra"). The phonetic words have initial, medial and final clips as well.
- **Channel and zone names.** A name is split into words. A word in the pack's word list (`VOICE_WORD_REPEATER`
  also matches "RPT") is said as a word; any other word is spelled with the callsign clips. Full text to speech on the
  radio is out of reach (flash and CPU).
- **Numbers.** Frequencies are read digit by digit with the same clips ("one four six point nine four"), with
  "megahertz" at level 2 only after a typed frequency. Values on screen (power, squelch, volume) use whole-number
  clips 0 to 100 where the pack has them, else digits.

### 8. Receive, transmit and the air

- **Never on the air.** A prompt does not play while the radio transmits. PTT stops a prompt that is playing. On boards
  with `CAP_BEEP_NOT_ON_AIR` the beep rule applies as it is. Prompts use only the speaker path a beep uses.
- **During a call.** A prompt the user asked for (a key, a menu step) plays at once. In DMR it mixes into the voice
  stream as a beep does (`beep_mix`) and the received audio is lowered 12 dB while it plays. Where FM receive does not
  pass through PCM, the speaker goes to PCM for the prompt, as for a beep in FM receive, and the FM audio is muted
  for its length.
- **Prompts the radio starts** (level 3's caller, a scan stop) wait until the call has ended and the speaker is free.
- **Player.** In the radio task, as `beep_service`: a queue of up to 32 clips for one sentence, two 20 ms PCM blocks
  (640 bytes), and an 80-byte flash read for each block. The SPI read for a block takes under 0.2 ms at the slowest
  bus (4.5 MHz). No RTOS calls in the sentence builder, so the host tests run it.

### 9. Switch, accessibility, support

- `CONFIG_VOICE_PROMPTS`, in `config/features.mk` and `core/config.h`. On in `config/crucible.mk` once written; the
  DB25-D is `BOARD_NOT_WRITTEN` (5). Estimated cost: 4-6 KB of flash (decoder, player, sentence builder, the settings
  and key actions), about 1 KB of RAM.
- **Turning prompts on without the screen.** A key held at power-on turns Voice prompts to 1 and speaks "Voice prompts
  on". The key is the same on every radio where the keypad allows it, and named on each radio's user page. Loading a
  pack also turns them on (6).
- The debug link gets a view key for the prompt being played (its key hash and the queue length) and an op to play a
  key, so HIL tests can check prompts through the speaker test's capture.
- The About screen and the support info show the pack's language, version and voice.

### 10. The tool, and making a language pack

`tools/voice_pack.py`:

| Command | Does |
|---|---|
| `build --lang <tag> --tts <source> --out <file>` | Speaks each key of the phrase list in the language, cuts and prepares the callsign clips, resamples to 8 kHz with a 3.4 kHz low-pass, trims, matches loudness, trellis-encodes, and writes the pack. Fails above 768 KB |
| `check <file>` | The header, CRCs, size, missing keys against the phrase list, hash collisions |
| `say <file> "<text>"` | Builds a sentence ("K F 8 S", "146.940") the way the radio does, decodes it with the firmware's decoder, and writes a WAV to listen to |

`--tts` takes three sources: `mutara:<url>` (Crucible's releases), `kokoro` (kokoro-onnx run locally, for anyone
without a Mutara server), or `wav:<folder>`, one WAV per key, so a person can record their own voice or use any text
to speech they have rights to. A language pack maker translates `core/ui/voice/lang/<lang>.po` (and the screen
catalog, if it is not done), runs `build`, listens with `say`, and shares the `.cvp`. The Voice prompts page loads any
valid pack; Crucible publishes only its own.

### 11. The voice and its license

- **Engine and weights:** Kokoro-82M v1.0, Apache-2.0 (model card). kokoro-onnx is MIT. eSpeak NG (GPL-3.0-or-later)
  only turns text into phonemes while the pack is built; nothing of it is in the pack or the firmware.
- **Voices:** the model card and VOICES.md state no separate license for the voice style vectors, and the
  `model-files-v1.0` release states none. The card says the training data is public domain audio, permissive-licensed
  audio, CC BY audio (named and credited), and synthetic audio from closed TTS models of unnamed large providers.
- **Output:** no term on generated audio is stated anywhere; the card welcomes commercial use. "None known" is not
  "checked none": the unnamed providers' terms are the risk, and it rests with the model's training, not with us.
- **Crucible's pack:** published under CC0-1.0, with a credit to Kokoro-82M and the voice in the pack's name field,
  in CREDITS.md and in the release notes.
- **Voice:** af_heart (graded A in VOICES.md) rather than the server's default af_sarah (C+), after a listening test
  by the owner. Speed 1.0, not the server's 0.8: prompts must be short.

### 12. The owner's answers (2026-12-03)

The owner took every recommended answer ("all recommended for the adrs").

| Question | Decided |
|---|---|
| 1. Voice | **af_heart** (graded A). Before the pack is final, the owner listens to the sample files through IMA at 8 kHz |
| 2. Codec | **IMA ADPCM 4-bit with a trellis encoder.** Before the pack is final, the owner listens to the sample files. If the hiss is too much, G.726 32k is the next step at the same size |
| 3. DM-32 space | Lower `openfw_end` to **0xE00000**, as the DM-36 |
| 4. DB25-D | **`BOARD_NOT_WRITTEN` in 0.10.0**, and a card to read the NAND's block use on the owner's radio (read only) |
| 5. Callsign default | **Letters**, with Phonetic as a setting |
| 6. Level 3's caller callsign | **In 0.10.0** |
| 7. Pack license | **CC0-1.0**, with credit (section 11). We ask the Mutara side to record the Kokoro model and voice in its THIRD_PARTY.md as checked for redistribution of output. If it cannot, this record says so |
| 8. Turn-on key at power-on | **Decided in the plan:** the same key on every radio the keypads allow, tested blind |

### Size of the English pack

Estimated with trimmed TTS at speed 1.0:

| Part | Clips | Seconds | KB |
|---|---|---|---|
| Letters and digits, three positions | 108 | 38 | 152 |
| Phonetic words, three positions | 78 | 39 | 156 |
| Whole numbers 10-100, units, number words | about 110 | 45 | 180 |
| Level 1 and 2 phrases (titles, items, values) | about 180 | 65 | 260 |
| Name words, level 3 | about 30 | 12 | 48 |
| **Total** | about 500 | 199 | **796** |

That is over the 768 KB area. The phrase list for 0.10.0 therefore drops whole numbers 10-100 (91 clips, about 33 s:
numbers are read digit by digit, -132 KB) to land near 664 KB, and the tool's limit enforces it. Whole numbers come back if a later pack format
adds a denser codec.

## Options considered

| Option | Why not |
|---|---|
| Codec 2 3200 for clips | 10 times smaller, already in the image, but 37-46 % of an STM32F4 radio's CPU, buzzy on TTS, merges fricatives in callsigns, and competes with an M17 call for its memory |
| IMBE for clips | Already in the image, better than Codec 2 on TTS, 16-20 % CPU at 72 MHz, metallic. Kept as the codec a later format version may add for long phrases, after a listening test |
| G.726 32 kbit/s | Best quality at IMA's size, but a new port and an estimated 12-25 % CPU at 72 MHz |
| mu-law | Best quality and cheapest decoder, but twice the bytes: under 100 s of speech fits |
| IMA 3-bit or 2-bit | Noisy, and still 5 times the bytes of a vocoder |
| AMBE prompts (as other firmware) | Crucible ships no AMBE codec; a radio without the codec file would be silent |
| Text to speech on the radio | Neither the flash nor the CPU |
| One clip per letter, no positions | The robotic sound the owner ruled out |
| The satellite TLE command as transport | 16-bit offsets, 59-byte chunks: made for 3.4 KB, not 700 KB |
| The native codeplug area for packs | Upstream's reservation on every radio; a merge would conflict |
| Number-indexed prompts (prompt 17) | A new prompt would renumber every pack; key hashes keep old packs and new firmware working together |
| Prompts in the firmware image | Every language a separate firmware; the program flash has no room |

## Consequences

- A blind operator can use the menus and hear callsigns, on five of the six radios in 0.10.0.
- A release gets one more asset per language (about 0.7 MB). The release build needs the voice server or kokoro-onnx.
- The DM-32's ID database room shrinks by 1 MiB, to the DM-36's. A database stored there that runs past 0xE00000 must be
  loaded again, and a very large format N database needs format C.
- Translators get a small second catalog. Screen translations become speech text without new work.
- CPS-fast gets an area byte; tools that speak it today are unchanged (area 0).
- The DB25-D waits for a NAND check on the owner's radio.

## Plan

1. Phrase list, voice catalog and `tools/voice_pack.py` (build, check, say), with a self-test. The owner listens to
   the English pack's `say` output.
2. The decoder and sentence builder in `core/`, host tests against a tool-made pack (a golden decode).
3. The player on the beep path, the settings, the key actions, the debug link view key and op.
4. `voice_addr`/`voice_size` on five boards; the DM-32's `openfw_end`.
5. CPS-fast's area byte, `VOICE_PACK` in VERSION, the flasher page, the release build step.
6. Docs: a `docs/spec/voice-prompts.md`, the user guide's Sound page, the STE pages, build-config.md.
7. HIL: a feature entry, a test that plays a key and checks the speaker capture. The owner checks on the radios at the
   end.

## Amendments

**2026-12-03, crucible-27, pending the owner's look.** This changes section 2, first bullet, for menu rows and values.

- Menu rows and values are looked up by an FNV-1a hash of the shown item text: its stored label or value, not the
  drawn text. They are not looked up by `tr_en(id)`.
- Why: a row reaches the UI only as translated text. To add an id to each of about 105 row sites would make every
  upstream merge cost more.
- The pack stores each clip under the hash of its English text, plus an alias entry for each translation.
- Titles and other places that keep a `tr_id_t` still use `tr_en(id)`.
- A miss is silent and counted (`vprompt.missing`).
- The collision check becomes "same translation, different English". It is information only.
