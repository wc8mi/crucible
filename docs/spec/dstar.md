<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
<!-- Copyright (c) 2026 David Behnke -->

# D-STAR DV receive

D-STAR digital voice (DV), receive only, on the air interface ([air-interface.md](air-interface.md)). Switch:
`CONFIG_DSTAR`, off by default; it needs `P25` and turns on `MBE2400` ([build-config.md](../build-config.md)). Sources:
JARL D-STAR specification sections 4.1 and 6, appendices 1 and 2.

D-STAR is a registered trademark of Icom Incorporated. Crucible is not affiliated with or endorsed by Icom.

| Part | State |
|---|---|
| Air profile and the soft modem's 2-level path | written, host tested (`airSoftmodemTest`) |
| Header code (K=3) | written, host tested (`fecTest`) |
| Voice codec | `MBE2400` ([mbe-2400.md](mbe-2400.md)) |
| Receive engine, radio, UI | not written |

## 1. The air profile (`core/dstar/dstar_air.h`)

| Item | Value |
|---|---|
| Modulation | binary GMSK, BT 0.5, 4800 bit/s, +-1200 Hz: a 1 on the +3 level, a 0 on -3 |
| Transmission | a 64-bit preamble (1010...), a 15-bit frame sync, the 660-bit coded header, 96-bit voice frames, a 48-bit end pattern |
| Voice frame | 72 bits of voice, 24 of slow data. Frame 0 of each 21 carries the data sync in its slow data: 2016 bits apart |
| Header pattern | the preamble's last 9 bits and the frame sync (24 symbols), 1 error taken, start only; the coded header follows |
| Data sync | 24 symbols, 1 error taken, periodic; it sits at symbol 72 of its frame. A late receiver joins on it |
| Sense | each pattern in both senses: a received copy may be inverted. The pattern seen gives the sense |

## 2. The soft modem's 2-level path

A 2-level profile's sync fit takes 3 times the 4-level residual limit: GMSK's slow steps leave a residual the
4-level limit refuses, and 30 s of noise alone finds no sync at the wider one. The fit of a Gaussian profile (BT 0.5)
uses levels shaped by its inter-symbol interference: a symbol between two of the other sign is pulled toward zero.
Host test: 4 channels by 2 senses at 3 noise levels, and 30 s of noise alone with no sync found (`airSoftmodemTest`).

## 3. The header code

A rate 1/2 convolutional code, K = 3: G1 = 1 + D + D^2, G2 = 1 + D^2, two tail bits (`core/fec/conv.h`, the
constraint length from the polynomials).
