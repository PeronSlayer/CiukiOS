# fx-tdfxall — 3dfx Voodoo4 (0007) and multichip Voodoo5 (2026-11-25)

Directive [fx-tdfxall](../directives/fx-tdfxall.md), lane 5 of the hardware
matrix (`build/codex/cxhwmatrix-report.md`). Contract and upstream facts:
[f7-family-3dfx-voodoo.md](../design/f7-family-3dfx-voodoo.md), section
"fx-tdfxall". Earlier records: [fx-mesatdfx](fx-mesatdfx.md) (Mesa tdfx +
Glide3x h5 + Linux tdfx module), [fx-gap61-tdfxddx](fx-gap61-tdfxddx.md)
(X.Org tdfx DDX 2D owner).

## Result

| Item | State | Evidence tier |
| --- | --- | --- |
| 121a:0007 through the kernel owner lifecycle (identity, chip class, limits, Q1-Q4, marker, Mesa DRM admission, verifier) | done | host |
| 121a:0007 Mesa client (Glide detection + Mesa ID hunks, identity only) | done, lead decision (hunks may be dropped) | host |
| Voodoo5 board (2 or 4 dies) outside SLI/AA: driven on the master die, read-only topology proof, no slave resource | done | host (model with slave configuration spaces) |
| Voodoo5 board in SLI/AA state, unknown topology, multi-function without dies | refused, firmware/VESA path, one log line | host |
| Slave dies visible as display functions: counted as one display (`companion` hook) | done | host |
| SLI band interleave, FSAA | not implemented: no upstream source in the mandated stack; owner decision | record |
| Real 0007 board, Voodoo5 5500/6000 board | not run | board / tester logs |

Production Voodoo4 4500 and Voodoo5 boards report 121a:0009 (pci.ids
2026.10.01: "0009 Voodoo 4 / Voodoo 5"; subsystems 121a:0003 "Voodoo5 PCI
5500", 121a:0009 "Voodoo5 AGP 5500/6000"); pci.ids has no 0007 entry. The
single-chip 0009 path was already admitted; this lane adds the multichip
boards and the 0007 identity.

## What changed

Kernel (CiukiOS glue):

- `src/kernel/drivers/video/tdfx/driver.c`: `topology()` — die discovery by
  direct configuration reads of functions 1-3 (Glide `minihwc.c:1779-1811`)
  and the inventory's same-device functions (DDX `TDFXFindChips`), alias
  filter, accepted 1/2/4 dies, per-die proof of the `TDFXDisableSLI` bits
  (`cfgInitEnable` snoop 11-14, `cfgVideoCtrl0` 0-1, `cfgSliLfbCtrl` 24-28,
  `cfgAALfbCtrl` 26-28) on every die and on every other VSA-100 in the
  inventory; multi-function header/bit accepted only with dies; `companion`
  for the selector; `single_adapter()` of the DOS mode provider skips slave
  dies; `engine.dies`; start line `dies= pci_decode=`; refusal line
  `[tdfx] board refused reason=... at=bb:dd.f value=... fallback=firmware`.
- `src/kernel/drivers/video/tdfx/engine.h`: `unsigned dies` in the owner record.
- `src/kernel/drivers/video/tdfx/tdfx3d.c/.h`: `tdfx3d_chip_of` (0005
  Voodoo3, 0007/0009 VSA-100); `tdfx3d_chip_limits` through it.
- `src/kernel/drivers/video/tdfx/tdfx3d_owner.c`: qualification identity
  through `tdfx3d_chip_of`; `phase=armed` line adds `dies=`.
- `src/kernel/include/ciuki/display_driver.h`, `src/kernel/drivers/video/registry.c`:
  optional `companion` hook; `display_driver_select` does not count a
  display function that a driver of the table declares a slave die of
  function 0 of the same device. No other driver sets it; selection is
  unchanged for every other family.

Upstream (identity only, listed in [fx-mesatdfx](fx-mesatdfx.md) "Upstream
modifications", `third_party/glide3x/UPSTREAM.json`, `NOTICE.txt`):

- `third_party/glide3x/glide3x/h5/glide3/src/gpci.c:20-25,1075` (dated notice,
  `hwcInit(0x121a, 0x7)`).
- `third_party/mesa-7.11.2/src/mesa/drivers/dri/tdfx/tdfx_context.h:190`
  (`PCI_CHIP_VOODOO4` 0x0007), `tdfx_context.c:814` (`case PCI_CHIP_VOODOO4`).

No register value, register sequence, Glide code path, DDX source or Linux
module source changed. No configuration write was added (the xddx service
still refuses them).

## Upstream sources and hashes

| Source | Identity | SHA-256 (archive or file) |
| --- | --- | --- |
| Glide3x h5 | sezero/glide `2f226f0f9225ce8ee83e6a4a7042981e719d19ee` | `third_party/glide3x/SHA256SUMS` (original `gpci.c` `6877d78079520dcbe311cf12f795ea21a03e2c7b3871b7ece964febbc6cbac6d`, re-verified against `git show HEAD:` bytes) |
| Mesa 7.11.2 | MesaLib-7.11.2.tar.bz2 | `57746aa8c60bc6f5596ec6c6c7274de40fa12edce5ec33fe899e704fa00b5357`; original `tdfx_context.c` `8d0f9401…3900`, `tdfx_context.h` `5e177200…7edd` (`TDFX-SHA256SUMS`) |
| xf86-video-tdfx | 1.5.0 | `2f4580e1f66901dd578d6e1f73df8150fd4b8480eb0c9653d4c5d8e0f8e78561` |
| Linux tdfx DRM | v6.2 | `third_party/linux-dri1-drm/tdfx/SHA256SUMS` |
| X server PCI table | xorg-server 1.7.7 `xf86PciInfo.h` | `third_party/xorg-server-headers/SHA256SUMS` |
| PCI ID repository | pci.ids 2026.10.01 (host `/usr/share/hwdata/pci.ids`) | lookup only |

Windows 98 Resource Kit (read-only, `build/rskt`): chapter 24 already cited by
the family record — the display driver falls back to the generic display path
when initialization fails; it gives no multichip or SLI recipe.

## Host evidence (2026-11-25, worktree wt/tdfxall, `nice -n 19`, one at a time)

| Command (from the worktree root) | Exit | Result |
| --- | --- | --- |
| `python3 -m unittest tests.host.test_tdfx` | 0 | 16 driver scenarios on the chip model with slave configuration spaces: `voodoo4_0007`, `voodoo5_2` (slaves listed as display functions), `voodoo5_2_plain` (found by direct reads only), `voodoo5_4`, `topology` (14 refusals, 4 accepts); upstream single-chip facts pinned |
| `python3 -m unittest tests.host.test_tdfx3d` | 0 | owner `h5-v4` (0007 qualified Q1_Q4), `h5-v5` (`dies=2`), `h5-banshee` (refused, no write) |
| `python3 tests/host/test_mesa_tdfx.py` and `--ubsan` | 0, 0 | complete Mesa tdfx + Glide3x h5 on 0007 at 32 and 16 bpp, beside Voodoo3, VSA-100 0009 and Banshee |
| `python3 tests/host/test_mesa_tdfx_wgl.py` | 0 | WGL and Half-Life H1 states on 0007, zero fallback |
| `test_tdfx_ddx`, `test_tdfx_mesa_platform`, `test_tdfx3d_gl`, `test_display_driver_model`, `test_display_driver_names`, `test_cirrus`, `test_s3legacy`, `test_vesa_ddx`, `test_s3virge_ddx`, `test_xddx`, `test_nv2d`, `test_intel_legacy_video`, `test_vmwaresvga`, `test_splash_progress` | 0 each | unchanged behaviour of the DDX model and of every driver that shares the selector |

Model evidence only: no silicon, raster or timing claim. Exact commands and
the strict-compile note: `build/codex/tdfxall-report.md`.

## What a real board must show (serial / disk log)

Voodoo5 5500 AGP, firmware 1024x768x32, slaves not in SLI:

```
[display] mode_driver=tdfx engine_driver=tdfx
[tdfx] start result=0 reason=none pci=121a:0009 sub=121a:0009 mode=1024x768x32 ... dies=2 pci_decode=<hex>
[3d] probe driver=tdfx phase=armed pci=121a:0009 revision=<n> dies=2 ...
[3d] probe driver=tdfx result=qualified reason=Q1_Q4 ...
```

`dies=1` on a 5500 means the slave is invisible to configuration reads (the
board then still renders on the master die only; record it). A board left in
SLI/AA by a previous OS shows `[tdfx] board refused reason=die_<snoop|video|sli|aa> at=bb:dd.f`
and stays on the firmware/VESA path; a cold boot should clear it. `ddx_vram_kb`
must equal `vram/1024`: if the board's VBE reports the total of both dies the
start is refused (memory count mismatch) and the VESA path stays — tester logs
must report the VBE total and `ddx_vram_kb`. GL renderer string: Glide's
"Voodoo4" (one die).
