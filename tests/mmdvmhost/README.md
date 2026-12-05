<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
<!-- Copyright (c) 2026 David Behnke -->

# MMDVMHost oracle tests

Opt-in host tests that compile MMDVMHost's own protocol classes (GPL-2.0-or-later) next to core code and check
that both code and decode alike. They need the network once, and `tools/ci.sh` never runs them.

```
make -C tests/mmdvmhost
```

| Item | Rule |
|---|---|
| Source | `fetch.sh` fetches MMDVMHost at a pinned commit into `build/mmdvmhost`. It is never committed |
| Offline | Without the network and without an earlier fetch, each test prints `SKIP` and the run passes. `MMDVMHOST_URL=<unreachable>` tests that |
| Output | `build/mmdvmhost-tests` (`make -C tests/mmdvmhost clean` removes it) |

| Test | Checks |
|---|---|
| `test_ysf_mmdvm.cc` | core/ysf against MMDVMHost's YSF classes: the FICH's Golay(24,12) on all 4096 values and over every pattern of up to two bit errors (three on 64 sampled words), the FICH both ways, and the header's CSD, the V/D mode 1, DN and data-mode DCH and the VW sub-header's DCH, both ways or through MMDVMHost's correct-and-rewrite path; then whole DN, V/D mode 1 and VW calls from core/ysf's call layer, the 120-byte frames the hotspot's YSF mode passes up ([hotspot-ysf.md](../../docs/spec/hotspot-ysf.md)), each frame's FICH, CSD or DCH and voice FEC read by MMDVMHost. MMDVMHost refuses some words of up to three errors that ours corrects: they are counted, not failed |
| `test_nxdn_mmdvm.cc` | core/nxdn against MMDVMHost's NXDN classes: the scrambler, all 128 LICH values, SACCH and FACCH1 both ways and over bit errors (core/nxdn never decodes fewer right), the voice frames' FEC, and a whole call as the hotspot's NXDN mode passes it ([hotspot-nxdn.md](../../docs/spec/hotspot-nxdn.md)) |

`test_nxdn_mmdvm.cc`, `test_ysf_mmdvm.cc`, `utils_count.cc` and `utils_ysf.cc` come from lyra XE1POC's fork
([CREDITS.md](../../CREDITS.md)). `shim/nlohmann/json.hpp` declares the one type MMDVMHost's `Log.h` names, so the
YSF classes build without that library.

`make -C tests/mmdvmhost nxdn` or `ysf` runs one test.
