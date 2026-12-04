<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
<!-- Copyright (c) 2026 David Behnke -->

# ADR 014 material: the measurements behind the record

Prototypes only. Nothing here is built by the firmware or by `tools/ci.sh`.

| File | What |
|---|---|
| `measure.py` | Bytes of each language's table today, with Huffman and with byte-pair encoding (BPE). Reads a build's `gen/lang_tables.h` |
| `gen.py` | Writes `tables.h` from a `gen/lang_tables.h`: each language raw, as BPE and as Huffman, for the decoders |
| `dec.c` | The decoders: today's lookup (`dec_look`), the lookup with a copy (`dec_raw`), BPE (`dec_bpe`), Huffman (`dec_huf`) |
| `host.c` | Every string of every language decodes back exactly, by each method |
| `m4.c`, `m4.ld` | Instructions per lookup on a Cortex-M4: QEMU `mps2-an386` with `-icount shift=0` |
| `cs.c` | The same on C-SKY CK803: XuanTie QEMU `smartl`, whose timer counts one tick per instruction |
| `arena-experiment.diff` | The host-test experiment of record section 4: every `tr()` result copied into a poisoned frame arena |

## Run

```
make BOARD=dm1701 BUILD=build/t-i18n build/t-i18n/gen/lang_tables.h
python3 measure.py build/t-i18n/gen/lang_tables.h
python3 gen.py build/t-i18n/gen/lang_tables.h tables.h
cc -O2 -Wall -o host host.c && ./host
arm-none-eabi-gcc -mcpu=cortex-m4 -mthumb -Os -ffunction-sections -fdata-sections -nostartfiles --specs=nano.specs \
	-T m4.ld -Wl,--gc-sections -o m4.elf m4.c
qemu-system-arm -M mps2-an386 -nographic -icount shift=0 -semihosting-config enable=on,target=native -kernel m4.elf
```

`cs.c` builds with the firmware's C-SKY flags (`-mcpu=ck803s -Os`), a start file that sets the stack and calls
`main_c`, and a linker script that puts everything at 0. It prints on the `smartl` UART (`-serial file:out.txt`).

The arena experiment: `git apply arena-experiment.diff`, then `make -C tests/host` and `U138=1 tests/host/uiFlowTest`.
Revert it afterwards.
