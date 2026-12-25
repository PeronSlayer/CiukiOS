# fx-nvfslife: nv2d full-screen lifecycle reached the DRI1 DRIMasterFD

Directive: `docs/directives/fx-nvfslife.md`. Checked on 2026-12-22 from
03:36 CET, base `56e38bef2` (wt/beta-img53L). Host evidence only: no QEMU,
no image, no hardware.

## Finding reproduced

`CIUKI_FSLIFE_FAMILIES=nv2d python3 -B -m unittest
tests.host.test_presenter_display.PresenterTests.test_fullscreen_lifecycle_families`
failed at `56e38bef2` (exit 1, 211 s). The failure is in the fslife model
build (`fullscreen_models.build_model`), which runs the nv30 DDX model
executable (`NV30_DDX_MODEL=1`). With `UBSAN_OPTIONS=print_stacktrace=1`:

```
xorg-server-1.7.7/hw/xfree86/dri/dri.c:133:33: runtime error: member access within null pointer of type 'struct _DRIEntPrivRec'
    #0 DRIMasterFD                    xorg-server-1.7.7/hw/xfree86/dri/dri.c:133:33
    #1 nouveau_rotation_test          tests/host/nouveau_ddx_rotation.h:17:12
    #2 nouveau_ddx_model_run          tests/host/nv30_ddx_client.c:91:12
    #3 ddx_chip                       tests/host/nv30_port_test.c:3019:33
```

The caller is the host fixture, not the nouveau DDX: the DDX's own
`DRIOpenDRMMaster`/`DRIMasterFD` calls in `NVPreInitDRM` (nv_driver.c 569,
578, 589) are routed to the server's KMS master by
`ciuki/native_driver.c` (PATCHES.md item 18, N-DRIMASTER).

## First failing commit

Each revision was exported with `git archive` into `build/i686check`, the
same command was run there, and the export was deleted afterwards.

| Revision | Role | Result |
| --- | --- | --- |
| `c713866ae` | first parent of the merge (main line, has the fx-nvops rotation helper) | exit 0, 254 s, `PASS fx-fslife actual family=nv2d` |
| `e3637db4d` | second parent (fx-intelops tip, no rotation helper) | exit 0, 241 s, `PASS fx-fslife actual family=nv2d` |
| `8a2c892c7` | `Merge fx-intelops` | exit 1, 210 s, the UBSan report above |
| `56e38bef2` | base of this lane | exit 1, 211 s, the same report |

The first failing commit is the merge `8a2c892c7`. Nothing in the files
involved changed between `8a2c892c7` and `56e38bef2`.

## Cause: a semantic merge conflict in the host fixtures

- Up to `c713866ae`, `xddx/drm.c` itself defined `DRIOpenDRMMaster` and
  `DRIMasterFD` as the KMS master (drmOpen, drmSetMaster,
  `s->drm_master_fd`).
- fx-intelops round 5 compiled xorg-server 1.7.7 `hw/xfree86/dri/dri.c`
  whole (`xddx/gen/dri.c.inc`) for the DRI1 screens, renamed the glue's pair
  to `xddx_kms_open_master`/`xddx_kms_master_fd`, routed the nouveau DDX to
  them with macros (N-DRIMASTER), and changed the one host call that existed
  on its merge base `d6619b162` (`nv30_ddx_client.c`, `drmAuthMagic`).
- fx-nvops `b391fe88f` (main line, 2026-12-03, not in that merge base) had
  added `tests/host/nouveau_ddx_rotation.h`, included by
  `nv30_ddx_client.c` and `nouveau_ddx_vieux_client.c`; fx-nvops
  `7a5a90be4` (the same day, also not in that merge base) added the vieux
  client's `drmAuthMagic(DRIMasterFD(...))`.
- Git merged without a textual conflict (the combined diff of `8a2c892c7`
  for these files is empty). The two stale calls then bound to the 1.7.7
  `DRIMasterFD`, `return DRI_ENT_PRIV(pScrn)->drmFD;` (dri.c 130-134).
  `DRI_ENT_PRIV` (dristruct.h 71-75) is NULL while `DRIEntPrivIndex` is -1;
  only the 1.7.7 `DRIOpenDRMMaster` allocates that index (dri.c 165-166) and
  stores the entity private (dri.c 279-289). No nouveau screen runs it, so
  the accessor dereferences NULL and UBSan aborts the model.
- Upstream xf86-video-nouveau 1.0.1 `NVPreInitDRM` (nv_driver.c 558-592)
  always opens the master before it asks `DRIMasterFD` for it, on the same
  screen; the routed DDX keeps that pairing. The fixtures broke it by
  asking the DRI1 module for a master it never opened.
- Production is unaffected: outside dri.c, the only references to
  `DRIMasterFD`/`DRIOpenDRMMaster` in `src/`, `sdk/`, `tests/` and the DDX
  `ciuki/` glue were these two fixture sites, and the symbol audit below
  finds none in the production nouveau runtime.

Why the other two log lines appear (both also print at the passing parent
`c713866ae`, so neither relates to the fault):

- `(EE) 725: Given depth (15) is not supported by this driver`:
  `nv30_ddx_client.c` first starts the DDX with `{bpp 16, depth 15}` on
  purpose. Upstream `NVPreInit` accepts 16 and 24 (30 on G80+); `case 15`
  falls to the default (nv_driver.c 712-725) and `NVPreInitFail` prints
  `__LINE__` (nv_driver.c 508-512). The client then checks that the start
  failed and left no DRM file, mapping or master.
- `[XvMC] Failed to initialize extension.`: `NVInitVideo` associates an
  XvMC adaptor with the first texture adaptor (nouveau_xv.c 2118-2130) and
  calls `vlInitXvMC`, which logs this when `xf86XvMCScreenInit` refuses
  (vl_hwmc.c 157-158). `xddx/xvmc.c` refuses as xorg-server 1.7.7
  `xf86xvmc.c` 170 does without an XvMC extension (`XvMCScreenInitProc`
  NULL). Xv itself continues.

## Fix (test layer; no upstream line changes)

- `tests/host/nouveau_ddx_rotation.h` and `nouveau_ddx_vieux_client.c` ask
  for the DDX's master through `xddx_kms_master_fd`, as the routed DDX and
  `nv30_ddx_client.c` (since fx-intelops) do. dri.c's `DRIMasterFD` stays
  upstream's unchecked accessor: no NULL guard.
- `nv2d/ddx/build.py` `DRI1_MASTER` and `dri1_master_references(objects)`
  (one `llvm-nm --undefined-only` call) list the objects of a nouveau
  composition that reference `DRIOpenDRMMaster`, `DRIMasterFD`,
  `DRIMasterSareaPointer` or `DRIMasterSareaHandle`; only dri.c's own object
  may use them. It is asserted empty by both host DDX builders
  (`test_nv30_port.host_build`, which the nv2d fslife model also uses, and
  `test_nouveau_port.ddx_object`), by `test_nouveau_ddx.test_runtime_target_link`
  for the production runtime compiled with the kernel flags, and by the new
  `test_nouveau_ddx.test_fixture_kms_master`.
- `third_party/xf86-video-nouveau-1.0.1/PATCHES.md` item 18 records the
  consequence of N-DRIMASTER for code outside the DDX.

The shared xddx DRI glue and the nv2d model are unchanged, so the DRI1
families (i810, savage, mga, ...) are not touched by this change.

## Verification

See `build/codex/nvfslife-report.md` for the full table with exact commands
and exit codes. Summary:

| Command (each under `nice -n 19 chrt --idle 0 ionice -c3`, LeakSanitizer on) | Exit | Time |
| --- | --- | --- |
| `test_presenter_display` nv2d fslife case (`CIUKI_FSLIFE_FAMILIES=nv2d`) | 0 | 252 s |
| `python3 -B -m unittest -v tests.host.test_presenter_display`, all 22 families, `CIUKI_FSLIFE_FAMILIES` unset | 0 | 1643 s |
| `tests/host/test_nouveau_ddx.py` (13 tests, new `test_fixture_kms_master`) | 0 | 93 s |
| `tests/host/test_nv30_port.py`; `--ubsan`; `--ddx`; `--ubsan --ddx`; `--ddx-lp64`; `--ubsan --ddx-lp64` | 0 each | 74, 27, 106, 47, 94, 40 s |
| `tests/host/test_nouveau_port.py`; `--ddx-vieux`; `--ubsan --ddx-vieux` | 0 each | 307, 71, 49 s |
| `test_nouveau_port.py --ddx-vieux` at the base `56e38bef2` (export) | 1 | 48 s, the same NULL dereference via `nouveau_ddx_vieux_client.c:98` |

Reverted-fix control (the two fixture calls back to `DRIMasterFD`, the fix
then restored and compared with `cmp`): `test_fixture_kms_master` fails
(both client objects reference `DRIMasterFD`), and the nv2d fslife case
fails in `test_nv30_port.host_build` with
`AssertionError: {'.../tests/host/nv30_ddx_client.c': ['DRIMasterFD']}`
before any model runs (exit 1, 191 s). The new case also compiles reverted
copies of both clients on every run and asserts that the audit flags them.

## Sources

- xorg-server 1.7.7,
  <https://www.x.org/releases/individual/xserver/xorg-server-1.7.7.tar.bz2>
  (SHA-256 `54c4d32bfeb8852adbea3ddae6981f3bc2eadb330124d9b35226c617c01926ff`):
  `hw/xfree86/dri/dri.c`, `hw/xfree86/dri/dristruct.h`,
  `hw/xfree86/common/xf86xvmc.c`, vendored byte for byte in
  `third_party/xorg-server-headers` (SHA256SUMS rechecked 2026-12-22).
- xf86-video-nouveau 1.0.1,
  <https://xorg.freedesktop.org/archive/individual/driver/xf86-video-nouveau-1.0.1.tar.bz2>
  (SHA-256 `0b27a3bbbd97e71fb2248864b5c6c769f844d5e6bbb21351baa54f36a5f839f1`):
  `src/nv_driver.c`, `src/nouveau_xv.c`, `src/vl_hwmc.c`, vendored in
  `third_party/xf86-video-nouveau-1.0.1` (SHA256SUMS rechecked 2026-12-22).
- Linux 6.1.100 `drivers/gpu/drm/drm_ioctl.c` 562-590: `DRM_IOCTL_ADD_MAP` is
  a `DRM_LEGACY_IOCTL_DEF`, the reason N-DRIMASTER does not use the 1.7.7
  `DRIOpenDRMMaster` for nouveau.
