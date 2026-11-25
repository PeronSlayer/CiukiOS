# fx-tdfxold — 3dfx Banshee/Velocity 3D and the Voodoo Graphics/Voodoo2 record (2026-11-25)

Directive [fx-tdfxold](../directives/fx-tdfxold.md). Contract, upstream facts
and decisions: [f7-family-3dfx-voodoo.md](../design/f7-family-3dfx-voodoo.md),
section "fx-tdfxold". Earlier records: [fx-mesatdfx](fx-mesatdfx.md) (Mesa
tdfx + Glide3x h5 + Linux tdfx module), [fx-tdfxall](fx-tdfxall.md) (0007 and
multichip Voodoo5), [fx-gap61-tdfxddx](fx-gap61-tdfxddx.md) (2D owner).

## Result

| Item | State | Evidence tier |
| --- | --- | --- |
| Banshee 121a:0003 through the tdfx 3D owner lifecycle (identity, limits, one-TMU plan, whitelist/shadow without the TMU1 bank, no TMU1 page claim, Q1-Q4, marker, per-chip feature mask) | done | host |
| Banshee Mesa tdfx + Glide3x h5 client through the DRM verifier (Linux `tdfx_PCI_IDS` admission) | done (already ran on the model; now reachable on a qualified owner) | host |
| 121a:0004 (DDX `PCI_CHIP_VELOCITY`, Glide `SST_DEVICE_ID_H4`) as Voodoo3 class in the kernel | done | host |
| 121a:0004 Mesa client (Glide detection + Mesa `PCI_CHIP_VELOCITY`, identity only) | done, lead decision (hunks may be dropped) | host |
| Velocity 100/200 retail boards (121a:0005, subsystems 004b/004c) | Voodoo3 path unchanged (two TMUs, as Glide/Mesa on Linux) | host (Voodoo3 paths) |
| Voodoo Graphics 121a:0001 / Voodoo2 121a:0002 | researched; upstream pair recorded; **not implemented**, owner decisions listed in the design section | record |
| Real Banshee / 0004 / Velocity boards | not run | board / tester logs |

## What changed

Kernel (CiukiOS glue, `src/kernel/drivers/video/tdfx/`):

- `tdfx3d.h`: `TDFX3D_BANSHEE` (appended), `tdfx3d_h3()`, `tdfx3d_tmus()`,
  `tdfx3d_backend_chip()`.
- `tdfx3d.c`: `tdfx3d_chip_of` (0003 Banshee; 0004/0005 Voodoo3; 0007/0009
  VSA-100), limits (Banshee one unit), RGB565 format rule for both H3 chips,
  `tdfx3d_plan_vram` with one texture partition on Banshee.
- `tdfx3d_experiment.c`: whitelist/shadow bank loop bounded by the unit
  count (no TMU1 register on Banshee), `R3D_TEXTURE1` refused before any
  emission on Banshee, per-unit state/flush/upload loops, H3 formats.
- `tdfx3d_backend.c`: one guarded texture copy per unit, single-copy
  addresses on Banshee, capability snapshot (`texture_units`, features),
  `tdfx3d_backend_chip()` (Banshee mask without `R3D_TEXTURE1`).
- `tdfx3d_probe.c`: Q2/Q3 scenes keep the single unit on Banshee.
- `tdfx3d_owner.c`: the TMU1 page (BAR0+0x201000) is claimed and mapped only
  with two TMUs; texture-pool minimum per unit; attached service uses the
  chip's backend; armed line adds `tmus=` and `mmio_extra=`.
- `mesa_drm.c`: comment only (why TMU1-addressed writes stay admitted on
  Banshee; see below).

Upstream (identity only, listed in [fx-mesatdfx](fx-mesatdfx.md) "Upstream
modifications", `third_party/glide3x/UPSTREAM.json`, `NOTICE.txt`):

- `third_party/glide3x/glide3x/h5/glide3/src/gpci.c:24-27,1081` (dated notice,
  `hwcInit(0x121a, 0x4)` after 0x5). Original SHA-256 `6877d780…ac6d`
  (`SHA256SUMS`), now `8584ce57c941135b02e0298cf1e8bf62122faf71242e6b579ecc3d4f4f7686e8`.
- `third_party/mesa-7.11.2/src/mesa/drivers/dri/tdfx/tdfx_context.h:193-195`
  (`PCI_CHIP_VELOCITY` 0x0004), `tdfx_context.c:811` (`case PCI_CHIP_VELOCITY`).
  Originals `5e177200…7edd` / `8d0f9401…3900` (`TDFX-SHA256SUMS`), now
  `fcea1006…31f3` / `fe2d769c…c6b4`.

Ledger: `scripts/hwledger.py` FAMILIES and the regenerated
`config/hardware-support.json`: `display.3dfx.banshee` OpenGL `implemented`,
Direct3D `partial` (shared WineD3D); new `display.3dfx.voodoo-graphics`
(0001/0002, no driver, IDs verified against Linux 6.1 `sstfb_id_tbl`, all
tiers `absent`).

## Finding recorded during the work

A verifier refusal of TMU1-addressed register writes on Banshee was tried
and reverted: the unchanged Glide h5 emits them on a one-TMU board (state
packets for all `GLIDE_NUM_TMU` units, `gsst.c:1246-1250`; `gtex.c:969`;
NOPs `gtex.c:1050,3040`, `distate.c:1591`). The host Banshee session records
6 writes per session with the TMU1-only mask (registers 0xc0 textureMode
and 0xc1 tLOD, 3 each); with the refusal the Banshee GL session failed
(`DRM ... error=-22`). The verifier keeps upstream DRI1 behaviour: such
writes reach the chip, and only TMU0 is footprint-checked on Banshee. The
f7-28 owner itself never writes the TMU1 bank on Banshee (whitelist).

## Primary sources

| Source | Identity | SHA-256 |
| --- | --- | --- |
| Glide3x h5 | sezero/glide `2f226f0f9225ce8ee83e6a4a7042981e719d19ee` | `third_party/glide3x/SHA256SUMS` |
| Glide3x sst1/cvg, Device3Dfx | same commit, lead cache `build/downloads/f7-sources/glide` | per-file hashes in the design section |
| Mesa 7.11.2 tdfx | `MesaLib-7.11.2.tar.bz2` | `57746aa8…5357` |
| Mesa 7.7.1 (last release with `drivers/glide`) | [archive.mesa3d.org 7.x](https://archive.mesa3d.org/older-versions/7.x/7.7.1/) | `dc44f73e50d2ccdb96e7b72cc71e56024c198a228112c69c5e86dbc610fd4e84` |
| Mesa 7.7 (cached, cited lines) | lead cache `f7-sources/MesaLib-7.7.tar.bz2` | `6252d7d4190b47f70d0e4ec0edbd5a70f2261c5f6e66859e5fd2572c1df6357a` |
| xf86-video-tdfx | 1.5.0 | `2f4580e1…8561` |
| Linux | 6.1 (`sstfb.c`, `pci_ids.h`), v6.2 tdfx module | `2ca1f170…5deb` (tarball) |
| pci.ids | 2026.10.01 (host `/usr/share/hwdata/pci.ids`) | lookup only |
| Velocity TMU report | [AnandTech, 3dfx Velocity 100, p. 3](https://www.anandtech.com/show/401/3) | web |
| xf86-video-voodoo | [freedesktop.org](https://gitlab.freedesktop.org/xorg/driver/xf86-video-voodoo), [voodoo(4)](https://man.archlinux.org/man/voodoo.4.en) | web |
| Windows 98 Resource Kit | `build/rskt/wrkc24_3.htm:465` (secondary display criteria) | `d4a5b4b5…bd1d` |

## Host evidence (2026-11-25, worktree wt/tdfxold, `nice -n 19`, one at a time)

| Command (from the worktree root, `env -u ASAN_OPTIONS`) | Exit | Result |
| --- | --- | --- |
| `python3 -B -m unittest tests.host.test_tdfx3d` | 0 | helpers (Banshee/0004 identity, limits, 20000 plans on three chips); register experiment (Banshee model asserts no TMU1-bank write; differentials, refusals, 654 fault positions, 28 two-stage refusals with zero emissions, Q1-Q3, LRU single TMU, H1 replay `chip=Banshee gpu_draws=11 cpu_draws=1`); owner `h3-banshee` (claims=1, Q1_Q4, revokes=1), `h3-velocity` (0004, Q1_Q4), `h5-banshee` (32-bit mode refused, no write); target objects (no FPU, `tdfx3d_` exports only) |
| `CIUKI_DISPLAY_ASAN=1 python3 -B -m unittest tests.host.test_tdfx3d` | 0 | same under ASan with leak detection |
| `python3 -B tests/host/test_mesa_tdfx.py` | 0 | Banshee and "Velocity 0004" sessions of the complete Mesa tdfx + Glide3x h5 chain; verifier admits TMU1/broadcast state writes on 0003/0004/0005, 32-bit refused on H3 |
| `python3 -B tests/host/test_mesa_tdfx.py --ubsan` | 0 | independent UBSan tier |
| `python3 -B tests/host/test_mesa_tdfx_wgl.py` | 0 | WGL and Half-Life H1 states on Banshee and 0004 (renderer "Voodoo3"), zero fallback |
| `python3 -B -m unittest tests.host.test_tdfx` | 0 | upstream hunk pins (0x4 probe order and notice, `PCI_CHIP_VELOCITY`, Banshee-only single TMU in Mesa) |
| `python3 -B -m unittest tests.host.test_tdfx3d_gl`, `test_tdfx_mesa_platform`, `test_tdfx_ddx` | 0 each | unchanged GL harness, platform and DDX behaviour |
| `python3 -B -m unittest tests.host.test_hwledger`; `python3 -B scripts/hwledger.py generate --check`; `python3 -B scripts/hwledger.py check --upstream-root <linux-6.1 extract>` | 0 each | ledger current; 0001/0002 verified against `sstfb_id_tbl` |
| `python3 -B scripts/native_layout_inventory.py --check-classes` | 0 | unclassified=0, stale=0 |

Model evidence only: no silicon, raster or timing claim.

## What a real board must show (serial / disk log)

Banshee, firmware 16-bit mode:

```
[3d] probe driver=tdfx phase=armed pci=121a:0003 revision=<n> dies=1 ... tmus=1 mmio_extra=0 marker=durable
[3d] probe driver=tdfx result=qualified reason=Q1_Q4 ...
```

A Banshee in a 32-bit mode refuses with `reason=identity_mode_store` (H3
renders RGB565 only). GL renderer string "Mesa DRI VoodooBanshee"; one
texture unit. A 121a:0004 board shows `pci=121a:0004 ... tmus=2
mmio_extra=4096` and renderer "Mesa DRI Voodoo3". Velocity 100/200 retail
boards report 121a:0005 with subsystem 121a:004b/004c: testers should check
that two-texture games (Quake III lightmaps) render correctly, which is the
evidence that the second TMU works as the Linux stack assumes.
