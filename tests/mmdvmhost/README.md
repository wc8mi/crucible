<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
<!-- Copyright (c) 2026 David Behnke -->

# MMDVMHost oracle tests

Opt-in host tests that compile MMDVMHost's own protocol classes (G4KLX, GPL-2.0-or-later) next to core code and check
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
| `test_nxdn_mmdvm.cc` | core/nxdn against MMDVMHost's NXDN classes: the scrambler, all 128 LICH values, SACCH and FACCH1 both ways and over bit errors (core/nxdn never decodes fewer right), the voice frames' FEC, and a whole call as the hotspot's NXDN mode passes it ([hotspot-nxdn.md](../../docs/spec/hotspot-nxdn.md)) |

`test_nxdn_mmdvm.cc` and `utils_count.cc` come from lyra XE1POC's fork ([CREDITS.md](../../CREDITS.md)).
