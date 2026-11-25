# fx-xddxinteg — eight X.Org DDX ports on one shared xddx framework

Directive `docs/directives/fx-xddxinteg.md`. Branch `wt/xddxinteg`, created from the
integration head 536f21b54 (with fx-ddxsis). Design: [xddx.md](../design/xddx.md);
every adaptation of upstream: `third_party/xorg-server-headers/PATCHES.md` and
`third_party/newlib-xddx-math/PATCHES.md`. Host evidence only (no QEMU, no image).

## Sources

- xorg-server 1.7.7, <https://www.x.org/releases/individual/xserver/xorg-server-1.7.7.tar.bz2>,
  SHA-256 `54c4d32bfeb8852adbea3ddae6981f3bc2eadb330124d9b35226c617c01926ff`
  (read-only lead cache). Routines compared where two lanes differed:
  `exa/exa_accel.c` (`exaCopyNtoNTwoDir`, `exaHWCopyNtoN`), `exa/exa.c`
  (`exaDriverInit`), `hw/xfree86/modes/xf86Crtc.c` (`xf86CrtcSetModeTransform`,
  `xf86DisableUnusedFunctions`, `xf86DPMSSet`), `hw/xfree86/common/xf86Helper.c`
  (`xf86AllocateScrnInfoPrivateIndex`), `xf86Globals.c`/`xf86Init.c`
  (`xf86ScreenKey`, `InitOutput`), `miext/damage/damage.h`/`damagestr.h`,
  `render/picturestr.h`, `hw/xfree86/modes/xf86Modes.c` (`xf86SetModeDefaultName`),
  `hw/xfree86/ddc/interpret_edid.c`, `hw/xfree86/modes/xf86EdidModes.c`.
- newlib 4.5.0.20241231, <https://sourceware.org/pub/newlib/newlib-4.5.0.20241231.tar.gz>,
  SHA-256 `33f12605e0054965996c25c1382b3e463b0af91799001f5bb8c0630f2ec8c852`
  (`newlib/libm/math/e_log.c` verified byte for byte against the archive).
- EDID 1.3/1.4 display descriptors: the VESA E-EDID layout as tabulated in
  <https://en.wikipedia.org/wiki/Extended_Display_Identification_Data> ("Display
  descriptors": F8h version byte 5, CVT codes at bytes 6-8/9-11/12-14/15-17, lines
  = byte 0 + byte 1 bits 7:4, aspect byte 1 bits 3:2; FAh six 2-byte standard
  timings) and Linux v6.1 `include/drm/drm_edid.h` (`struct std_timing timings[6]`;
  its `struct cvt_timing cvt[4]` starts at byte 5, i.e. on the version byte, so the
  D7 offset follows the descriptor table; the bit layout and the skipped empty code
  agree with `drm_cvt_modes`).
- Windows 98 Resource Kit ch. 24 "Display Driver Overview" (read-only `build/rskt/wrkc24_3.htm`):
  one universal DIB engine serves every display minidriver, with generic VGA fallback;
  the same split (one shared server layer, per-chip drivers on it) is kept here.

## Merges and conflict resolutions

Conflicted files recomputed with `git merge-tree --write-tree --name-only <parent1> <parent2>`
(release trees under `third_party/xf86-video-*` excluded; they never conflicted).

| # | Merge | Branch (head) | Conflicted | Resolution |
| --- | --- | --- | --- | --- |
| 1 | 5c6927f9b | wt/ddxr128 (edda8debe) | 8 | One soft-float (fx-ddxsis NaN-payload binary64->binary32 kept, r128 binary32 helpers and `__floatsisf` added); one libm header (`fabs` exact builtin); xserver.c keeps the SiS PCI catalogue/strings/sscanf/gamma and the r128 entity-private and modeline helpers; pristine `interpret_edid.c` compiled once (SiS copy wrapper `xddx_interpret_edid_copy`); inventory union (48 files). |
| 2 | a353e6e31 | wt/ddxtrident (311578233) | 14 | One native vgaHW view (N1, riva N4/N5) and one I2C module (`xddx_driver_i2c`, `xddx_i2c_forget`); DDC2 is the shared pristine `ddc.c`; trident EXA dispatch before the r128 direct-XAA fallback; `copysign` builtin; poll bound one million reads. |
| 3 | f530e3d0c | wt/ddxi740 (9f538cc80) | 11 | The i740 native I2C/DDC/EDID/mode/property services become the one set (i2c.c I1-I6, ddc.c D1-D6/P1, monitor.c E1-E5, properties.c); r128 crtc.c mode helpers and xserver.c stubs removed; new E6 (`xddx_free_tracked`); hooks unified as `xddx_driver_i2c`/`xddx_driver_ddc`; one `rint` (`ciuki_sf_rint`). |
| 4 | 7e6f762e5 | wt/ddxcirrus (f706eeb88) | 20 | `XDDX_NATIVE_DDC` and the private cirrus monitor.c folded into the shared modules; indexed waits, `xddx_writes_allowed`, ONLY_LEFT_TO_RIGHT stripes, 32x32/noninterleaved cursors, `xddx_pool` kept. |
| 5 | 12db6126d | wt/ddxmga (d565a61c0) | 13 | MGA's private pristine-source recipe replaced by the shared modules; upstream-style entity private indexes (16 slots, reset per server lifetime); the extra `xf86ValidateModesSync` pass dropped (1.7.7 `xf86ValidateModes` uses `xf86CheckModeForMonitor`). |
| 6 | 8d7e65f80 | wt/ddxriva (1ecb581f4) | 16 | NV03's `XDDX_REAL_I2C` view, hand-written DDC reader and unsupported.c replaced by the shared modules; checked multi-aperture profile, failed-start recovery (`xddx_driver_abort_start`, int `xddx_destroy`) and refresh matching kept; `p->requested` for CRTC PreInit. |
| 7 | 0f14cbcb9 | wt/ddxchrome (2e6960b98) | 30 | See "OpenChrome" below. |
| 8 | 753df8cda | wt/ddxintel (9b9ac6536) | 18 | See "Intel" below. |

### OpenChrome (merge 7)

- The lane's own views of `xf86i2c.c`, `ddc.c`, `interpret_edid.c`, `xf86Modes.c`,
  `xf86Mode.c`, `xf86cvt.c`, `xf86gtf.c`, `xf86EdidModes.c` and its `i2c.c`/`ddc.c`/
  `edid.c`/`modes.c`/`edid_modes.c` map onto the shared views (PATCHES.md "Native
  I2C / DDC / mode views"): I2C1-3 = I2/I4/I5; DDC1-17 = D1/D2/D4; MODE1-3 = E1/E2;
  CVT1/GTF1 = E2 + new E7; EM4 = new E8; warning-only edits not applied. E1 also
  selects `xf86ModeWidth`, `xf86ModeHeight`, `xf86ModeStatusToString`.
- `exa.c`/`fbman.c` replace the trident EXA registration and linear stub;
  `exaDriverInit` defaults `maxPitchPixels` to `maxX` as exa.c 1.7.7 does.
- EXA two-direction copies keep the trident rule (one blit in the vertical direction
  when the rows differ), which is the `exaCopyNtoNTwoDir` decision; the lane's software
  fallback is not upstream.
- One `crtc.c`: the lane's records/transactions plus the r128 desktop services. Upstream
  `xf86CrtcSetModeTransform` restored for a CRTC no output uses
  (`xf86DisableUnusedFunctions`, success); the r128 kept-scanout branch runs first.
- `xf86AllocateScrnInfoPrivateIndex` counts for the process lifetime
  (`xf86ScrnInfoPrivateCount`): a re-probed port kept the static `vgaHWPrivateIndex`
  while the per-port counter restarted, so the CRTC index collided with vgaHW (r128
  panel test SEGV).
- Headers: render/damage vocabulary once (`DamagePtr` = `struct _damage *`, damage.h),
  one `REGION_INIT`, the pristine `shadow.h` and `xf86Parser.h` replace the trident and
  cirrus stand-ins, `DamageRegion` as damage.c.
- A misplaced brace in the earlier soft-float resolution (a function nested in
  `ciuki_sf_rint`) and a duplicate `strcmp` were fixed.

### Intel (merge 8)

- The lane's `native_edid.c`, `native_edid_modes.c`, `native_modes.c`,
  `native_xf86cvt.c`, `native_xf86gtf.c` and `vga_native.c` are removed. Its decoder
  corrections become D7 (CVT 3-byte codes), E9 (six standard timings of a 0xFA
  descriptor through the pinned base decoder, `xddx_decode_standard_timings`) and E10
  (CVT list continues, modes `M_T_DRIVER`) of the shared views.
- Shared for every port: `agp.c`, the DDC-only VBE broker (`native_ddc.c`,
  `native_vbe.c`; hook renamed `xddx_driver_vbe_ddc`), `objects.c` with the pinned DIX
  privates/callbacks and FB/MI pixmap views, MI regions over the vendored pixman
  16-bit algorithm, the XVideo clip helper.
- Replaced stand-ins: the extent-only REGION macros, chrome's partial `DrawableRec`,
  r128's scratch-pixmap stubs, chrome's `ModifyPixmapHeader`, MGA's
  `dixLookupPrivate`/`xf86ScreenKey` stubs. The server registers `xf86ScreenKey` on
  each screen before ScreenInit, as `InitOutput` does (`XF86SCRNINFO`, MGA).
- One parser and property path for both DDC readers (`xddx_ddc_enabled`): the shared
  `xf86SetDDCproperties` notifies the platform `monitor_edid` catalogue; `vbeDoEDID`
  frees a block the parser rejects (D2/D3 ownership).
- Lifecycle union: one checked `int xddx_destroy` (riva retention, Intel GART/object
  cleanup); failed starts retained by either rule; Intel's "no resync after an engine
  timeout" is opt-in (`xddx_driver_timeout_proof`). `find_mode` keeps Intel's
  monitor-timing rank and riva's native-scan preference on `mode_refresh`.
- `xf86SetModeDefaultName` appends `i` to interlaced mode names (xf86Modes.c 1.7.7).

## Shared server functions by lane

| Lane | Shared services now in the one xddx server |
| --- | --- |
| fx-ddxsis (base) | PCI catalogue/iterators, string subset, `xddx_sscanf`, gamma ramp, `xddx_interpret_edid_copy` |
| fx-ddxr128 | `xf86InitialConfiguration`, `xf86SetSingleMode`, `xf86SetDesiredModes`, CRTC cursor multiplexer, kept firmware scanout, fbdevhw refusal set, binary32 helpers, `xddx_rint` |
| fx-ddxtrident | EXA solid/copy dispatch, native vgaHW view (N1), `copysign`/`fabs` builtins, newlib math import, interleave-32 cursor, `xf86IsPc98` |
| fx-ddxi740 | Shared I2C (I1-I6), DDC readers (D1-D6), EDID/CVT/GTF/mode policy (E1-E6), properties (P1), `xddx_driver_i2c`/`xddx_driver_ddc`, `ciuki_sf_rint` |
| fx-ddxcirrus | Indexed status waits, `xddx_writes_allowed`, ONLY_LEFT_TO_RIGHT stripes, 32x32/noninterleaved cursors, cursor position, `xddx_pool`, `xddx_monitor_mode_allowed`, `xf86XVListGenericAdaptors` NULL output |
| fx-ddxmga | Entity private indexes, `xf86GetDevFromEntity`, `pci_device_cfg_write_bits` routing, X GC vocabulary, `X_GETTIMEOFDAY` |
| fx-ddxriva | Checked multi-aperture profile (32-map ledger, `physical_read`/`physical_write`), failed-start recovery, `mode_refresh`, N4/N5, typed GC stubs |
| fx-ddxchrome | CRTC/output records and transactions, DPMS/saver, output EDID, `exa.c`, `fbman.c`, E7/E8, `CreateScreenResources`, pristine `xf86Crtc.h`/`xf86RandR12.h`/`xf86Parser.h`/`xf86Optrec.h`/`shadow.h` |
| fx-ddxintel | `agp.c`, VBE DDC broker, `objects.c`, privates/callbacks/pixmaps, MI regions, XVideo clip, `xddx_copy_area`, scanline buffer reload, 3D handoff/handback, `xddx_release_ready`, host-bridge config, `monitor_edid`, D7/E9/E10 |
| fx-xddxinteg | `xf86DisableUnusedFunctions`, process-lifetime private index, `xf86ScreenKey` registration, `xddx_ddc_enabled`, `xddx_driver_timeout_proof`, `DamageRegion`, `xddx_decode_standard_timings` |

## Newlib unification

`third_party/newlib-xddx-math` (fx-ddxtrident) is the only newlib import. fx-ddxintel's
`third_party/xddx-libm` held the same archive (identical SHA-256) with a copied
`log.c`/`rint.c` view and a private word-access vocabulary; it is removed.
`newlib/libm/math/e_log.c` (SHA-256 `5dbc063986673fce37bb08fe6a7f3004b3a455f5ae1957ed31cf6afc012a41d2`)
joins the import at its archive path and compiles like the other sources
(`xddx/math/include`, pristine `common/fdlibm.h`); `xddx/math/log.c` returns
`__ieee754_log` as `xddx_log` (`libc/math.h` maps `log(x)`). Trident's glob excludes it.
`s_rint.c` is not imported: `rint` is the one `ciuki_sf_rint`, which Intel's 220,000-input
test compares bit for bit with the host `nearbyint`. SiS keeps its pre-existing
`third_party/jsvendor/libm.c` (from the base, outside this directive).

## Integration fixes after the merges

- `config/native-layout-classes.json`: the lanes' new lexical hits ("command",
  "desktop" in DDX glue and comments; the trident `/system/licenses` lines of
  `scripts/build_image.py`) are classified like their neighbours (lexical reference;
  LICENSES move) and the seven fingerprints their edits made stale are removed. The
  remaining 13 unclassified and 2 stale entries are in files this lane did not change
  (`ata_amd.c`, `ata_nv.c`, `net_forcedeth.c`, `net_r8169.c`, `net_sis900_phy.inc`,
  `sis/engine.c`, `sis/register.c`).
- Generated views are UTF-8 (`record_scope_test.py` reads every kernel source so):
  the only Latin-1 upstream file, `xf86cvt.c`, has its two micro signs transcoded
  (PATCHES.md I1); no code byte changes.

## Pre-existing failures (inputs unchanged from 536f21b54)

- `tests/host/test_sis_ddx.py` `test_soft_model` (i386 soft model): SIGSEGV on an
  extract of 536f21b54 as on the integrated tree.
- `tests/host/test_display_driver_model.py`: `linuxdrm` units preprocessed without
  their include directory (`ciuki_linuxdrm.h`) and absent from the nomination tables;
  `linuxdrm` is unchanged by this lane.
- `tests/host/test_play_observer.py` (`crystal_model_unpin`/`crystal_model_revoke`
  undefined) and `tests/host/test_accellost.py` (`tdfx3d_backend_chip` undefined):
  ungrouped steps of `host_kernel_tests.sh` whose sources this lane did not change;
  the first aborts the script under `set -e` at line 132.
- `scripts/native_layout_inventory.py --check-classes`: 13 unclassified and 2 stale
  entries in `ata_amd.c`, `ata_nv.c`, `net_forcedeth.c`, `net_r8169.c`,
  `net_sis900_phy.inc`, `sis/engine.c` and `sis/register.c`. Neither those files nor their
  entries in `config/native-layout-classes.json` differ from 536f21b54.
- `test_presenter_display.py` `test_window_present_families` and
  `test_klog_formats.py` (`%zu`/`%zx` in `linuxdrm/mem.c`): `drivers/video/linuxdrm`
  (fx-gpuplat, in the base) is unchanged; no xddx or DDX format was reported.
- `test_display_modes.py` `test_checkpoint_queue` and `test_hwreport.py`
  `test_smbios_identity`: `task.h` declares `task_sleep_ms` `noinline` (fx-hungdump,
  2f64b46e9) after the tests' own definitions (`-Wignored-attributes`).
- `tests/host/devices_test.c` does not compile (unbalanced brace near line 208, as of
  536f21b54), so `devices_test` exits 127; `irq_work_replay.py` stops at its net replay
  (`tests/host/net/net_test.c`, same base merge). Its earlier firmware-input replay,
  which compiles `vesa/ddx.c` with the xddx server, passed.

## Full host suite

`host_kernel_tests.sh` stops at its first ungrouped failure (line 132), so it was also run
without stopping (`set -e` removed, invocation only). It covered lines 1-673 of the
1414-line script. From line 684 on (the CPU/VME groups and the DOS VM part), only the
steps that compile this lane's code ran: `v86_test` and the three `fwqueue` builds
include `vesa/ddx.c`, and `irq_work_replay.py`. Every failure is one of those listed
above. One step depends on the environment:
`tests/host/desktop/control_completion_target.py` needs `build/tools/ciuki-sdk`, which
this worktree does not have. The rest of the DOS VM part was not run.

Within that part, only one source outside `drivers/video` reaches this lane's code:
`src/kernel/vm/biosvm.c`, through `vesa/ddx.h` -> `xddx/include/xddx_services.h`. That
header gains AGP, configuration-write, physical-access, EDID-notification and quiesce
callbacks. `biosvm.c` builds its `struct xddx_services` with designated initializers,
and it compiles with the kernel main-list rule, as do all 123 `drivers/video` units of
that list (`-Werror`, 4 KiB frame limit).

## Evidence

See the lane report `build/codex/fx-xddxinteg-report.md` (verification table with the
exact commands and exit codes) and the per-run logs `build/codex/xddxinteg-logs/`.

## Round 2 (2026-11-25): the integration merged into the unified server

`wt/beta-img53L` at 0de6c51da (92 commits over 536f21b54: fx-svga round 4 with
the VMware DDX on xddx, fx-legacydrm rounds 5-6, fx-r300, fx-gpuplat rounds 5-6,
fx-bootmap2, the audio and NIC ports) was merged into `wt/xddxinteg`; its two
later commits (7d6880dfc: an Italian catalogue line and a Mesa radeon glue
signature, no xddx or DDX file) in a second merge. Design text:
[xddx.md](../design/xddx.md) "The VMware DDX on the unified server" and
[r128-ddx-port.md](../design/r128-ddx-port.md) amendment.

### Sources (round 2)

- xorg-server 1.7.7 (archive above): `include/os.h:79-80,223-224` (`xstrdup`,
  `xnfstrdup` macros over `Xstrdup`/`XNFstrdup`), `hw/xfree86/ramdac/xf86HWCurs.c:90-105`
  (`RealizeCursorInterleave0` for a cursor without INTERLEAVE flags),
  `dix/main.c` (`CloseDownExtensions` before the screens' `CloseScreen`),
  `hw/xfree86/common/xf86PM.c` `suspend()`/`resume()` (LeaveVT/EnterVT for a
  driver without `PMEvent`), `include/scrnintstr.h` (`GetImageProcPtr`,
  `CopyWindowProcPtr`).
- xf86-video-r128 6.12.1 (pinned release in `third_party/xf86-video-r128-6.12.1`):
  `r128_driver.c:364-374` `R128WaitForVerticalSync` (declared `r128.h:518`),
  `R128LeaveVT`/`R128EnterVT` (CCE stop before `R128Restore`, CCE start after
  the mode); no `PMEvent` in the driver.
- newlib 4.5.0.20241231 (archive above, SHA-256 `33f12605...c852` re-checked):
  `newlib/libm/common/s_rint.c` (fdlibm 5.1 93/09/24, TWO52 method, Sun
  notice); xf86-video-sis 0.12.0 `upstream/src/*.c` calls `pow` (8), `sin` (4)
  and `cos` (3) and no other libm function.
- Windows 98 Resource Kit ch. 24 (`build/rskt/wrkc24_3.htm`): one display
  engine below every minidriver, as round 1 recorded; unchanged.

### Conflicts and resolutions

`git merge-tree --write-tree --name-only 6ee7c5478 0de6c51da`: 15 files.

| File | Resolution |
| --- | --- |
| `xddx/include/xddx_objects.h` (add/add) | fx-ddxintel's CPU pixmap/private header kept (the generated DIX/FB views include it); fx-svga's protocol header becomes `xddx_protocol.h` without the records the shared headers define (`DrawableRec`, the Render picture record, `REGION_EXTENTS`, `Rotation`, `DamageDamageRegion`, a `XF86ConfMonitorPtr` stub); `ExtensionEntry.devPrivates` is `PrivateRec *` as 1.7.7. `extnsionst.h`, `cursorstr.h`, `panoramiXproto.h` include it. |
| `xddx/include/randrstr.h`, `damage.h` (add/add) | The shared headers kept; `RRSendConfigNotify` added to `randrstr.h`. fx-svga's `xddx/include/xf86Parser.h` wrapper (not a conflict, but it shadowed the pristine 1.7.7 `xf86Parser.h` OpenChrome needs) removed. |
| `xddx/include/xddx_dix.h` | The forward-declared GC of fx-ddxmga; the 1.7.7 `GetImageProcPtr`/`CopyWindowProcPtr`; the MI region API of fx-ddxintel instead of the extent-only `REGION_*` macros; one `xf86BlockSIGIO` declaration. |
| `xddx/include/xddx.h` | Both hook lists (`xddx_driver_halt_on_fault`, ... and `xddx_wait_port`, `xddx_wait_keep`, `xddx_display_modes`); both appended `struct xddx` members (`cursor_x/y`, the extension registry). |
| `xddx/include/libc/string.h` | One declaration each. |
| `xddx/server.c` | Retained-failure lifecycle of round 1 plus `CloseDownExtensions` before `CloseScreen` and for a closed retained failure; UseHWCursor record freed before the screen's objects; interleave-0 (`NOT_INTERLEAVED`) is the shared path (xf86HWCurs.c), fx-svga's planar branch removed; `xddx_cursor_argb` reports checked-profile faults. |
| `xddx/xserver.c` | `xddx_outl` keeps the halt and `xddx_writes_allowed` gates and adds `xddx_wait_keep`; `fbScreenInit` keeps the pinned pixmap routines and adds `GetImage`/`CopyWindow`; `xf86XVListGenericAdaptors` clears its result; `ShadowFBInit2`; cursor-record destruction comment merged. Duplicates the auto-merge left: `strcmp`, `xf86XVFreeVideoAdaptorRec`, `xf86XVFillKeyHelperDrawable`, `xf86DuplicateMode`/`xf86ModesAdd` (the pinned `xf86Modes.c` of `monitor.c` stays), fx-ddxintel's `xnfstrdup` function (os.h macro over the one `xddx_strdup`). |
| `xddx/softfloat.c` (auto-merged) | fx-ddxr128's and fx-svga's identical `ciuki_sf_single_add/sub/mul/div`: one set. |
| `scripts/build_kernel.py` | Round 1's `cirrus/ddx.c`, `rage128/ddx.c` units plus `vmwaresvga/ddx.c`, `vmwaresvga/vmwgfx_owner.c`. |
| `config/native-layout-classes.json` | Union of both sides' `scripts/build_image.py` LICENSES hits. |
| `docs/design/xddx.md` | Both sections; the rename recorded. |
| `tests/host/cirrus_presenter_test.c`, `trident_driver_test.c` (modify/delete) | Kept deleted (round 1 replaced them; nothing references them). The integration's change was only fx-bootmap2's `boot_buffers_fixture.h` include. |
| `tests/host/test_mesa_mga.py` | Seven Matrox objects (round 1's `ddx`) plus the integration's DRI1 IRQ units: "Eleven canonical i686 ... objects". |
| `tests/host/mesa_r128_platform_test.c` | The integration's asynchronous-CCE and power scenario, with round 1's DDX reclaim counted at every point the 2D register set comes back (see below). |

### Capabilities carried over (integration fixes in the merge)

- **Rage 128 owner operations.** The integration gave the native Rage 128
  owner (`rage128/engine.c`) `power` and `panic_home` (fx-legacydrm round 5);
  it already had `wait_vblank` (fx-deskaccel) and `set_pause`. Round 1 made
  the DDX the owner (`rage128/ddx.c`), whose `accel_ops` had none of the four,
  so fbdev's power transaction would have answered `-EOPNOTSUPP` and the panic
  path would not stop the CCE. The DDX owner now has all four (design:
  r128-ddx-port.md amendment): `power` as xf86PM.c runs a driver without
  `PMEvent`, with the Mesa client kept across the pair; `wait_vblank` the
  driver's `R128WaitForVerticalSync` (`r128_port_wait_vblank`); `panic_home`
  the native register-only sequence (`r128_engine_panic_home`); `set_pause`
  for `r128_engine_idle_2d`.
- **Rage 128 DDX reclaim.** The Mesa owner's asynchronous release (A2) and its
  power resume restore the 2D register set like the synchronous submit, and
  now run round 1's `ddx_reclaim` after it.
- **Audit of the class.** Every DDX 2D owner's `accel_ops` against the
  native owner it replaced (base 536f21b54) and the integration: Matrox,
  Trident, Riva, mach64, tdfx, S3 ViRGE, SiS, i740, VMware keep every
  operation of their native owner. Cirrus's DDX owner has no `set_pause`; its
  only consumer was the native engine's own waits, which the DDX replaced
  (xddx bounds the DDX's waits; Cirrus has no 3D owner), so nothing is lost.

### One libm for every DDX (lead decision for round 2)

The directive's round-2 note settles round 1's decisions 1 and 4: rint and the
SiS libm move onto the single newlib import.

- `newlib/libm/common/s_rint.c` joins `third_party/newlib-xddx-math` byte for
  byte from the pinned archive (SHA-256
  `3633f5718162e03569b4d9e2ad9f14ae50101b86eb865f911b2353ccf5bc7a97`, recorded in
  SHA256SUMS and UPSTREAM.json). `xddx/math/rint.c` compiles it unchanged as
  `xddx_rint` (the name `xddx_dix.h` maps `rint` to) in the shared sources of
  every port; on the kernel target its TWO52 additions call the soft-float
  `__adddf3`/`__subdf3`. The soft-float `ciuki_sf_rint` is removed.
- SiS takes `pow`, `sin` and `cos` (the only libm calls of xf86-video-sis 0.12.0)
  from the same selection as Trident, now one helper (`xddx/build.py`
  `libm()`): `math/*.c` without `s_fabs.c`/`e_log.c`, `common/s_scalbn.c`,
  `xddx/math/pow.c`. The Tiny Math Library wrapper `xddx/math.c` is removed
  (`third_party/jsvendor` keeps its web-worker users).
- Every port's include list ends with `xddx/math/include` and `libm/common`;
  the `sys/types.h` shim defers to the system header in hosted host builds.
- Tests: the binary32 (OpenChrome), r128 soft-float and Intel log tests link
  the newlib `rint` and compare it with the host's `rint`/`nearbyint`; the DDC
  test's i386 build reaches the soft-float `rint` through
  `tests/host/xddx_rint_bits.c` (an integer-ABI wrapper compiled with the
  target objects' flags: those objects return a double in EDX:EAX).
- Kernel object sizes (`llvm-size`, kernel flags, combined port): SiS text
  646,381 -> 641,824 bytes; Trident 329,701 -> 329,624.

### Measurements

- VMware DDX arena peak on the unified server: 82,104 of 262,144 bytes (fx-svga
  round 3 on its own layer: 77,128).
- Rage 128 DDX model arena peak (64-bit host build): 251,072 of 262,144 bytes;
  the same model on 6ee7c5478 gives 250,816. The +256 bytes are
  `sizeof(struct xddx)` (18,336 -> 18,592), fx-svga's appended members.

### Verification (round 2)

Host evidence on d1dc07f30 (exact commands and exit codes: the lane report
`build/codex/fx-xddxinteg-report.md`, section "Round 2"; logs
`build/codex/xddxinteg-logs/r2d-*.log`).

- The round-1 list plus the round-2 inputs, 31 host suites: all exit 0
  (xddx, I2C, DDC, VESA, Savage, display driver model, Rage 128 DDX and
  driver, Trident x2, Cirrus x2, MGA x2, Riva x2, OpenChrome, Unichrome,
  Intel x2, mach64, S3 ViRGE, tdfx, SiS, VMware DDX, VMware SVGA, Mesa r128,
  Mesa r128 WGL, Mesa MGA, record scope, Gallium svga). Round 1's SiS i386 and
  display-driver-model failures are fixed by the integration.
- The Rage 128 DDX model also as the 32-bit soft-float build (`CIUKI_DDX_I386=1`):
  exit 0.
- Kernel i686 rules: 14 combined ports (frame limit 4 KiB, no FPU/SIMD, only
  the allowed undefined symbols; OpenChrome admission refused) and 133
  main-list video units plus `vm/biosvm.c`: no failure.
- `gen_api_reference.py --check` and `host_abi_tests.sh`: exit 0.
- `native_layout_inventory.py --check-classes`: 5 unclassified and 4 stale
  entries, all in files and class entries identical to `wt/beta-img53L`.
- `host_kernel_tests.sh`: stops at `test_play_observer.py`
  (`audioroute_ids.inc` is tracked by no commit of the integration); the
  steps that compile video/xddx/DDX/presenter code were run without stopping
  (see the report). Every step that compiles this lane's code passed: the DDX,
  Rage 128, Matrox, Savage, EDID, render3d target-object, fbdev and deskaccel
  steps, `v86_test`, the three `fwqueue` builds and the firmware-input IRQ
  replay over `vesa/ddx.c`. The failures there have inputs identical to the
  integration: `test_rage3d.py` (`tests/host/win32/gl/quake3.c` defines
  `gl_test_clock_pause` twice), `test_presenter_display.py` (its `\.flip\s*=`
  pattern matches `config.flip` in `radeon2d/mesa_owner.c`; window-present
  families without `vmwaresvga`/`linuxdrm`) and `irq_work_replay.py`'s net
  replay (`tests/host/net/net_test.c`).
- Loss checks in both directions over the true merge base 536f21b54: every
  missing line is a recorded deduplication.


## Round 3 (2026-11-25): fx-legacydrm round 6 beside the DDX 2D owners

`wt/beta-img53L` at 3efaf07f8 (11 commits over 7d6880dfc: fx-legacydrm round 6
with MGA/Mach64/i810 asynchronous DMA, fx-r300 rounds 7-8, fx-peimage round 2,
fx-cdfit, layout classes) was merged into `wt/xddxinteg`. Design text:
[mga-ddx-port.md](../design/mga-ddx-port.md) "The DDX beside the Mesa client's
retained DMA" and the amendment to [mesa-drm-port.md](../design/mesa-drm-port.md)
L.12.2.

### Sources (round 3)

- xf86-video-mga 2.0.1 (pinned release, `third_party/xf86-video-mga-2.0.1/upstream`):
  `src/mga_dri.c` 82-118 (`MGAWaitForIdleDMA`: `DRM_MGA_FLUSH` with
  `DRM_LOCK_QUIESCENT | DRM_LOCK_FLUSH`, `DRM_MGA_RESET` on timeout), 121-160
  (`MGAGetQuiescence`: the idle DMA, then MACCESS, PITCH, PLNWT, BCOL/FCOL,
  SRCORG, DSTORG, OPMODE, CXBNDRY, YTOP, YBOT and the cleared clipper flag),
  184-195 (`MGASwapContext`: `haveQuiescense = 0`, `MGA_MARK_SYNC`), 233-244
  (`MGADRISwapContext`, the DRI_3D_SYNC case); `src/mga_macros.h` 67-75
  (`CHECK_DMA_QUIESCENT` in front of every XAA entry, `mga_storm.c` 306, 390,
  489, 1061, 1090, 1195, 1209); `src/mga_dacG.c` 1945-1957
  (`MGAGLoadCursorImage`: CPU copy into the cursor VRAM), 1984-1998
  (`MGAGSetCursorPosition`: STATUS retrace bit, then the DAC's CURPOS bytes),
  2263-2273 (the G-series cursor callbacks). No cursor callback calls
  `CHECK_DMA_QUIESCENT` or the XAA Sync.
- xf86-video-mach64 6.9.7 (pinned release): `src/atimach64cursor.c` 37-124
  (colours, position and offset by `outr`, no FIFO wait), 126-295
  (`ATIMach64LoadCursorImage`: `ATIDRILock` and `ATIMach64Sync` before the
  copy, lines 139-145), 302-335 (hide/show: `out8(GEN_TEST_CNTL)` only).
- Linux v6.1.100 `drivers/gpu/drm/mga/mga_dma.c` 55-104 (`mga_do_wait_for_idle`),
  105-215 (flush and wrap), as listed by fx-legacydrm L.12.2.
- CiukiOS `drivers/fbdev.c` (integration 3efaf07f8): the accel request path
  refuses every request but the hardware cursor while a 3D claim is held,
  and passes cursor requests through a parked claim (`render3d_claim_parked`,
  fx-hlcursor, fx-gldemo2).

### Conflicts and resolutions

`git merge-tree --write-tree --name-only 0857bc37e 3efaf07f8`: 3 files.

| File | Resolution |
| --- | --- |
| `scripts/build_kernel.py` | Matrox: round 1's `ddx.c` and fx-legacydrm's `mesa_dma.c` (eight units). Trident: `ddx.c`, `driver.c` (the merged tree has no `trident/engine.c`: round 1 replaced it, the integration never changed it). The integration's `agp_kernel.c` and `KMS_OWNER_KERNEL_IMPORTS` additions merged without conflict. |
| `tests/host/test_mesa_mga.py` | Both object lists: `driver`, `engine`, `ddx`, `matrox3d`, `matrox3d_owner`, `mesa_drm`, `mesa_dma`, `mesa_owner`; "Twelve canonical i686 ... objects". |
| `tests/host/mesa_mga_owner_test.c` | fx-legacydrm round 6's retained-ring scenario, unchanged, with round 1's DDX return rewritten to the shared behaviour (below): round 1 asserted the DDX's return after the first CLEAR, because each request ended with the synchronous restore; with the retained ring that request parks, and the DDX's return comes at the release. |

Not conflicted but changed with the merge: `tests/host/test_matrox.py` (the
object-list assertion gains `mesa_dma.c`), `src/kernel/drivers/video/matrox/ddx.c`
(the cursor operations, below), `tests/host/mga_ddx_test.c` and
`mga_ddx_platform_test.c` (the running-DMA case), the two design documents.

Inherited from the integration and fixed here, because `test_matrox3d.py` failed on
3efaf07f8 itself (files byte-identical there). fx-legacydrm round 6 added
`park`/`resume` to `struct matrox3d_memory` and the park/resume calls to
`matrox3d_owner.c`, but not to two older fixtures:
- `tests/host/matrox3d_test.c` did not compile (`-Werror,-Wmissing-field-initializers`):
  it now names both members as NULL (the header's "both or neither": that render3d
  model has no Mesa ring).
- `tests/host/matrox3d_owner_test.c` did not link (`fbdev_render3d_park_screen`,
  `fbdev_render3d_park`, `fbdev_render3d_resume` undefined). It now has the three
  stubs, each asserting it is never called, because that fixture has no Mesa client.

### One engine, two owners: the MGA rule (unified behaviour)

- The xf86-video-mga DDX is the 2D owner; the Mesa client's retained primary
  DMA keeps fx-legacydrm's L.8.1 claim/park rules. The DDX's return
  (`ddx_restore` = `mga_port_restore`: `MGAStormSync`, `MGAStormEngineInit`) is
  the last step of `restore_state`, which every release of the ring
  (`matrox3d_mesa_ring_end`) runs after the primary DMA's idle proof, and with
  which the synchronous paths end too (the render3d `execute`, the synchronous
  `matrox3d_mesa_submit`, the PRESENT blit, the post-probe 2D check). This is
  upstream's order: `MGAGetQuiescence` waits for the DMA, then rewrites the 2D
  state. No return happens while the ring is retained or parked (fbdev
  refuses 2D under the claim, and the DDX's `restore` refuses while
  `dma_pending` is set). A failed idle proof is the owner's loss without a
  DDX return.
- The hardware cursor is the one DDX path that runs beside the running DMA.
  `matrox/ddx.c` ended every operation with a drawing-engine sync, cursor
  included; with the client's DMA queued that sync waited for the ring
  (`matrox_engine_dma_sync`) and quarantined the owner at its bound. It also
  cleared `dma_pending` and set `cpu_safe` while the ring was still retained,
  and it could run the polled soft-trap service outside the render3d
  reservation. The cursor operations now end with `cursor_result`: port faults
  still quarantine, but no engine sync follows, as upstream's callbacks have
  none.
- Shown before the fix: the new `mga_ddx_platform_test.c` case failed on the
  merged tree (`cursor_set` returned the DMA bound's error; log
  `build/codex/xddxinteg-logs/r3/mga_ddx_model_prefix.log`) and passes after it.

### Mach64, i810, Trident, Rage 128

- **Mach64.** The DDX (xf86-video-mach64, integrated before this lane) and
  fx-legacydrm's bus-master DMA already meet as upstream: the release runs
  `mach64_do_dma_idle` and then `m64_dri_restore` (`ATIMach64Sync`'s
  `NeedDRISync` branch). Cursor colours and position use `outr` only, hide and show `out8`.
  The cursor image load runs `ATIMach64Sync`, as upstream's
  `ATIMach64LoadCursorImage` does after `ATIDRILock`, i.e. it waits for the
  engine (a read-only idle wait) before the copy. This lane changes no Mach64
  file; its suites run below.
- **i810.** The production i810/i815 2D owner is still the native
  `i810/driver.c`. The Intel DDX (xf86-video-intel 2.21.15 legacy i810, fx-ddxintel)
  is not in the kernel build's recipe list (its report: "Native i810/intel2d
  owners remain in use"). Its paths do not meet fx-legacydrm's i810 ring, so
  nothing to unify.
- **Trident.** The object list keeps `ddx.c`, `driver.c` (above).
- **Rage 128.** The integration's round-6 changes to `rage128/mesa_platform.c`
  (the shown-page record) add no new write-back of the 2D register set; the
  release, the synchronous submit, the power resume and the bus-master reset
  keep round 2's `ddx_reclaim`.

### Class audit: cursor operations beside a parked 3D claim

fbdev passes the hardware cursor through every family's parked claim, so every
2D owner whose 3D client parks (L.8.1 table) was checked for an engine wait in
its cursor operations:

| 2D owner | Cursor operations | Result |
| --- | --- | --- |
| Matrox (DDX, this lane) | ended with `matrox_engine_sync` | fixed (`cursor_result`) |
| Rage 128 (DDX, round 1) | `control_result`: "Cursor/DPMS success does not prove engine idle" | no wait; the MGA fix follows it |
| Savage (DDX glue `s3savage/owner.c`) | `savage_ddx_cursor_*`, then `fail()` on error only | no wait |
| Mach64 (DDX) | move/show/colours: no wait; image: `ATIMach64Sync` (upstream's own wait before the copy) | as upstream |
| Radeon R100/R200 (native `radeon2d`, not a DDX) | `radeon_cursor_set` runs `radeon_engine_idle` before the upload (`radeon2d/cursor.c` 105) | same class, outside this lane: reported (lane report, decision 4) |

### Verification (round 3)

Host evidence on f731ed2a8, the merge commit (exact commands and exit codes:
the lane report `build/codex/fx-xddxinteg-report.md`, section "Round 3"; logs
`build/codex/xddxinteg-logs/r3a-*.log`, `r3-*.log`, `r3/`).

- The unified MGA owner scenario (`mesa_mga_owner_test.c`, ASan+UBSan, leak
  checks): exit 0, 6 DDX returns, each in upstream's order.
- The running-DMA cursor case (`test_mga_ddx.py MgaDdx.test_model`): exit 1 on
  the merged tree before the cursor fix (the new assertion), exit 0 after.
- Round 2's 31 suites plus `test_matrox3d`, `test_mesa_mga_wgl`,
  `test_mesa_mach64`, `test_mach64`, `test_mesa_lock`: 35 exit 0;
  `test_matrox3d` exit 1 on the inherited fixture breaks, exit 0 (7 tests)
  after the two fixture fixes.
- Rage 128 DDX model as the 32-bit soft-float build (`CIUKI_DDX_I386=1`): exit 0.
- Kernel i686 rules: 14 combined ports and 33 glue units (`ddx_i686_r2.py`:
  4 KiB frame limit, no FPU/SIMD, only the allowed undefined symbols,
  OpenChrome admission refused as required) and 135 main-list video units plus
  `vm/biosvm.c` (`mainlist_i686.py`; round 2's 133 plus `matrox/mesa_dma.c` and
  `linuxdrm/agp_kernel.c`): no failure.
- `gen_api_reference.py --check` and `host_abi_tests.sh`: exit 0.
- `native_layout_inventory.py --check-classes`: exit 1, 30 unclassified and 37
  stale entries, all in fx-cdfit's files (`config/cd-components.json`,
  `config/release-sources.json`, `scripts/setup_components.py`,
  `scripts/test/cd_media_tests.py`, `scripts/q3a_demo.py`,
  `assets/audio/soundfonts/README.md`, `apps/desktop/sf3_decode.h`). Those files
  and their class entries are byte-identical to 3efaf07f8. Round 2's 9 entries
  are fixed by the integration.
- Loss checks over the true merge base 7d6880dfc, both sides, and the lead's
  `lost-lines.py`: nothing reported. Every individually absent line in the
  touched files is a deliberate rewrite (the lane report lists them).
- `host_kernel_tests.sh` (the script is unchanged since round 2): exit 1 after
  73 s. Its `native-layout` group fails on the fx-cdfit entries above
  (`test_cli_reproducible_from_another_directory`), then it stops under
  `set -e` at the audio fixture: `audioroute_test.inc` includes
  `audioroute_ids.inc`, which no commit of 3efaf07f8 or of the integration head
  313939e87 tracks, as in round 2.
- The script's steps whose inputs this round changed, run separately
  (`tools/r3b.sh`): `test_render3d.py RenderTests.test_target_objects`,
  `test_display_driver_names`, `test_display_fallback`, `test_display_commands`,
  `test_accellost`, `test_dri1_irq` and `desktop/test_deskaccel` exit 0.
  `test_presenter_display` exit 1, only on `test_window_present_families`
  (`vmwaresvga`, `linuxdrm` missing from the test's family list; the test is
  identical to 3efaf07f8). Round 2's second failure there (`config.flip`) is
  fixed by the integration.

## Round 4 (2026-11-25): CIRRUS.CKM is the X.Org Cirrus DDX

`wt/beta-img53L` at 9372c8d2f (fx-kmod K1, fx-nv30 round 10, fx-cdfit, the SF3
decoder fix and the Wine manifest hashes over 3efaf07f8) was merged into
`wt/xddxinteg` as 4d9e83990. The lead's round-4 directive settles round 3's
decision 1 by the accepted kernel-module contract (KM1, KM17): the DDX port
lives inside its family module, so `CIRRUS.CKM` is built from the
xf86-video-cirrus 1.5.3 DDX instead of the native `cirrus/engine.c`. Design
text: [kernel-modules.md](../design/kernel-modules.md) section 11,
[cirrus-ddx-port.md](../design/cirrus-ddx-port.md) "Loadable module
CIRRUS.CKM", [xddx.md](../design/xddx.md) "A DDX port inside a loadable module".

### Sources (round 4)

- xf86-video-cirrus 1.5.3 (pinned release, `third_party/xf86-video-cirrus-1.5.3/upstream`):
  `src/lg_driver.c` 492-499 (the GD5465 decodes the frame buffer in BAR 0 and
  its registers in BAR 1, the other Laguna chips the reverse), 512-515 (the
  frame buffer base from that BAR); `src/cir_pcirename.h` 162-165 (the Laguna
  IDs 0x00d0, 0x00d4, 0x00d5, 0x00d6).
- `docs/design/kernel-modules.md` KM1 (scope: DDX port in the family module),
  KM2 (sections, relocations, one global), KM3 (descriptor, `init`/`exit`
  rules, the `driver_data` analogue), KM4 (markers, the reviewed mutable data
  list), KM7/KM8 (manifest, stubs and `owns()` before the load), KM9 step 11
  and 15.1 (declarations, behavioural verify), KM10.4-10.7 (unbind, release,
  hand-back, retained references), KM14 (build), KM17 (sizes, boot-map gate).
- Linux v6.12 `include/linux/mod_devicetable.h` (`struct pci_device_id`,
  `driver_data`) for the per-record datum; `drivers/video/fbdev/cirrusfb.c`
  (the module's ID table) as K1 cited it.
- CiukiOS `core/vmm.c` (the MMIO region 0xF8000000-0xFF800000 and its bump
  allocator) and `core/display.c` `apply` (desktop modes through the video
  BIOS only).

### Conflicts and resolutions

`git merge-tree --write-tree --name-only 0ec7c29e9 9372c8d2f`: 2 files.

| File | Resolution |
| --- | --- |
| `tests/host/cirrus_driver_test.c` | Round 1's DDX owner test (the integration's hunks were against the native test) with fx-kmod's stub flow: a manifest fake with module.c's thirteen IDs and their framebuffer BARs, `kmod_enter`/`kmod_leave`, and the stub committed to the real provider before `start`. New scenarios: `stub_bar` (a Laguna GD5464 nominated through BAR 1; the frame in the wrong BAR nominates nothing), `module_exit` (windows given back once, only after the stop settled; the next load reserves again); `hang` asserts the failed stop is not transient. |
| `tests/host/cirrus_presenter_test.c` (modify/delete) | Kept deleted: it is the native engine's presenter test (round 1 replaced the engine). The integration's change in it was the K1 marker-worker load through a fake loader, which `kmod_display_test.c` covers for the display class. |

Auto-merged but not buildable as merged, fixed in the merge: `scripts/build_kernel.py`
`MODULES` named the deleted `cirrus/engine.c`, and `cirrus/ddx.c` plus the
port object would have stayed in `VMM.ELF` while `driver.c` moved to the
module.

### What changed (one module, the DDX inside)

- **Recipe.** `MODULES` CIRRUS.CKM = `cirrus/driver.c`, `cirrus/ddx.c`,
  `cirrus/module.c` and `recipes: drivers/video/cirrus/build.py`.
  `module_port_object` builds the recipe exactly as the kernel loop builds a
  built-in port; the kernel loop skips module recipes (`MODULE_RECIPES`).
- **Manifest.** `module.c` declares the DDX provider: id `cirrus`, name
  `Cirrus Logic GD54xx (X.Org DDX)`, `accel.cfg`, provider BAR 0, no 3D mask,
  the thirteen IDs of `matches[]` in order. The three Laguna records
  (`CKM_PCI_ID_BAR`) name BAR 1. That byte is the first reserved byte of
  `ckm_meta_device`/`kmod_manifest_device` (sizes and manifest version
  unchanged; 0 = the provider's BAR). The build accepts it on display PCI
  records only (at most BAR 5). The registry stub's `owns()` reads it, and the
  display class `verify` (KM9 step 15.1) refuses a load whose
  `framebuffer_bar_for` disagrees (`meta field=framebuffer_bar`).
- **Exports.** 17 imports the native module did not have: `__divdi3`,
  `memcmp`, `memmove`, `strlen` (already exported), and the newly marked
  `pci_count`, `pci_get`, `udelay`, `kpreempt_point`, `vmm_reserve_mmio`,
  `vmm_replace_mmio`, `vmm_replace_framebuffer`, `vmm_revoke_mmio`,
  `vmm_cache_alias_ok`, `vmm_release_mmio`, `dos_video_hardware_mode`,
  `dos_video_firmware_mode`, and `g_boot` (reviewed mutable data, read only).
- **Unload.** `vmm_release_mmio` returns a reserved window (the top one to the
  bump pointer, the others to a 32-entry reuse table); `cirrus_module_exit`
  releases the three windows once no alias is live.
- **Hand-back.** No code change: the ladder sets desktop modes through the
  video BIOS, the DDX `stop` (LeaveVT, alias revocation, claim release)
  settles with 0, `-EIO` or `-ETIMEDOUT`, and the DDX has no `display_reset`,
  as the native provider had none.
- **Inherited fix.** `test_kmod_build.py`
  `test_update_agent_applies_ckm_at_restart` wrote into its output folder
  before any test had created it; it failed on a clean tree (it passed on
  trees where an earlier run had left the folder).

### Measurements (round 4)

| Item | Value |
| --- | --- |
| `CIRRUS.CKM` (this source state) | 324,800 bytes; RO 252,056 bytes / 62 pages; RW 7,808 bytes / 2 pages; 53 imports; 6,103 relocations; band guard 62/1,024 |
| Native `CIRRUS.CKM` (K1 record) | 20,800 bytes; 3 + 1 pages; 39 imports; 411 relocations |
| Private xddx server copy inside the Cirrus port | about 196.7 KB of the port's 238.7 KB of objects (`xserver`, `monitor`, `server`, `ddc`, `softfloat`, `vgaHW`, regions, ...) |
| Private kernel link of 9372c8d2f (integration head alone, `build_kernel.py --out`) | passes: `__kernel_end` physical 0x00c61000, boot-map headroom 2,711,552 bytes |
| Private kernel link of the merged tree (`build_kernel.py --out`) | compiles and links (`--no-undefined`, the KM14 weak-reference and scanner checks, the module stage), then **fails the boot-map guard**: `__kernel_end` physical 0x00dfe000, headroom 1,019,904 bytes, required 2,097,152; the `.kmod_manifest` read-back after the guard was not reached |

The 1,691,648 bytes of growth over the integration come from this lane's
rounds 1-3, not from round 4 (which takes the 237,881-byte Cirrus port out
of the image). Linked contributions, measured per object between the two
private builds: the four new built-in DDX ports, trident 337,944, matrox
315,190, rage128 247,997 and riva128 230,147 bytes (1,131,278 together); and
the unified server inside the five ports the integration already linked,
tdfx +120,936, vmwaresvga +120,886, mach64 +120,872, s3virge +120,770 and
sis +111,171 bytes, because every port now carries the shared services one of
the drivers needs. Round 2's one libm removed `sisddx_math.o` (15,293) and
round 1 `trident_engine.o` (3,309). The kernel build has no section garbage
collection, so each port links its whole private server.

Rounds 1-3 never ran a full kernel link (their evidence was the i686 object
compiles); this is the first measurement of the integrated image size.

### Verification (round 4)

Host evidence on 4d9e83990 (the merge) and 98119d0e7 (the inherited fixture
fixes). Exact commands and exit codes: the lane report
`build/codex/fx-xddxinteg-report.md`, section "Round 4"; logs
`build/codex/xddxinteg-logs/r4a-*.log`, `r4-*.log` and `r4/`.

- fx-kmod K1 suites with the DDX inside the module: `host_kmod_tests.sh`
  24 groups, 0 failed (load, unload, hand-back, registry stubs, Device
  Manager, attempt store, build); `test_kmod_build.py` 69 tests OK, including
  the loader's own check/imports/place/validate on the real module.c's
  `CIRRUS.CKM` (`RealModuleStage`) and on the fixture stage
  (`LoaderAgreement`), and the per-device BAR records;
  `test_kmod_exports.py` 37 tests OK (the 53 imports exported, `g_boot`
  reviewed).
- `kmod_display_test.c`: the per-device BAR (stub nomination, verify field
  `framebuffer_bar`) and the CIRRUS.CKM declarations against the DDX
  `driver.c` pass. `cirrus_driver_test.c` (`test_cirrus.py`): 14 scenarios
  including `stub_bar`, `module_exit` and the non-transient `hang` stop.
  `mtrr_test.c` (production `vmm.c`): window release, reuse, the ignored
  invalid/repeated releases and 32 load/unload cycles without growth.
  `ledger_test` (normal, strict), `kernel_pde_test`: exit 0.
- Round 3's 36 suites plus `test_kmod_exports`, `test_kmod_build`,
  `test_display_driver_names`, `test_display_fallback`,
  `test_display_commands`, `test_accellost`, `test_dri1_irq`,
  `test_presenter_display` (44, one at a time): 39 exit 0 at first. Four failed
  on the merge commit and fail identically on 9372c8d2f
  (`test_riva128`, `test_unichrome`, `test_mach64_ddx`, `record_scope_test`:
  fx-kmod K1's `char[32]` reason copy, its file-scope `recorded` in
  `registry.c`, and `probes/kmod_probe.c` missing from the probe ownership
  list); they pass after 98119d0e7 (fixtures only). `test_presenter_display`
  fails only on `test_window_present_families` (`vmwaresvga`, `linuxdrm`),
  as in round 3, with the test identical to the integration.
- Kernel i686 rules: `ddx_i686_r2.py` (14 ports, 4 KiB frame limit, no
  FPU/SIMD, only allowed undefined symbols) and `mainlist_i686.py`: exit 0.
  The private kernel link compiled every kernel unit and module unit with the
  canonical rules (above).
- `gen_api_reference.py --check`, `host_abi_tests.sh`: exit 0 (no
  `abi.h` or public SDK header changed).
- `native_layout_inventory.py --check-classes`: exit 1, 83 unclassified and
  40 stale entries; the same command on 9372c8d2f (an extraction with its own
  index) gives the same 83/40. Inherited (fx-cdfit, fx-nv30).
- `host_kernel_tests.sh`: exit 1 after 75 s: `bootmap2` PASS, `native-layout`
  FAIL (inherited, above), then the stop under `set -e` at
  `audioroute_ids.inc`, which neither 9372c8d2f nor 3c16a9508 tracks, as in
  rounds 2 and 3.
- Loss checks over the true merge base 3efaf07f8, both sides: the
  integration side reports only the intended rewrites (`cirrus/module.c`'s
  native declarations, the native `cirrus_driver_test.c` hunks, the deleted
  native presenter test); the round-3 side reports nothing. The lead's
  `lost-lines.py HEAD 9372c8d2f`: nothing.

### Integration head moved during the round

At the end of the round `wt/beta-img53L` is 3c16a9508 (fx-i915 rounds 1-9
merged after 9372c8d2f). `git merge-tree --write-tree --name-only
98119d0e7 3c16a9508` reports no textual conflict. It is not merged here: the
directive names the head with fx-kmod K1, fx-nv30 round 10 and fx-cdfit, and
the boot-map result above decides how the integration proceeds.


## Round 5 (2026-11-25): one X server for every port, collected port objects

Round 4 (16c60162f) failed the boot-map guard because every DDX port linked
its own complete server copy. The lead's round-5 directive: (B) one shared X
server linked once, every DDX port linking against it; (C) the port objects
compiled with `-ffunction-sections`/`-fdata-sections` and collected with
`--gc-sections` where the kernel build's checks still hold; the kmod
contract additions accepted, `g_boot` through a read-only accessor; merge
`wt/beta-img53L` again. Design: [xddx.md](../design/xddx.md) "One X server
for every native port", [kernel-modules.md](../design/kernel-modules.md)
section 12.

### Merge

`wt/beta-img53L` at 3c16a9508 (fx-i915 rounds 8-9 over 9372c8d2f) merged
as 7fa5fdd75 without a textual conflict (`git merge-tree --name-only`
reports none). Auto-merged: `scripts/build_kernel.py` (`stage_i915`,
`I915_LINK = True`), `scripts/test/host_kernel_tests.sh`,
`tests/host/test_display_driver_model.py`, `config/native-layout-classes.json`.

### Sources (round 5)

- xorg-server 1.7.7 release archive, downloaded again from x.org into
  `build/downloads/xorg-server-1.7.7-r5/` (SHA-256 54c4d32b...926ff, equal to
  the recorded hash): `hw/xfree86/loader/dlloader.c` 105-145 (`DLFindSymbol`,
  `DLLoadModule`: each driver module `dlopen`ed into the one server process,
  names resolved against the server), `loadmod.c` 933, `loader.c` 160;
  `include/xorg-server.h.in` 47, 52-53; `include/cursor.h` 57-60;
  `configure.ac` 593, 1002, 1062.
- ld.lld `-r --gc-sections`: [D84131](https://reviews.llvm.org/D84131),
  [MaskRay, "Relocatable linking"](https://maskray.me/blog/2022-11-21-relocatable-linking)
  (roots with `--entry`/`-u`), the lld test
  [relocatable-gc.s](https://src.rcs.uwaterloo.ca/xref/llvm-project/lld/test/ELF/relocatable-gc.s);
  checked on the pinned LLD 23.1.4 with a fixture (now in `test_xddx.py`).
- Windows 98 Resource Kit chapter 24, `wrkc24_3.htm`: the DIB engine, one
  universal display driver used by every display minidriver.
- `docs/design/kernel-modules.md` KM1 ("Shared layers"), KM4 (markers,
  reviewed data, accessors preferred), KM17.

### Findings that shaped the change

- **Server sources are port-independent.** Each port's preprocessed server
  units were identical across the ten native recipes, except the VMware
  port's, which passes `-DRENDER=1 -DPANORAMIX=1` (xorg-server.h's default
  configuration) to every source of its object. So the server compiles once
  without any driver directory.
- **21 link-time hooks.** Ports replaced weak server defaults with their own
  global definitions (Cirrus 5, MGA 6, Rage 128 5, RIVA 4, Trident 3, SiS 3,
  3dfx 2, VMware 3, Intel 6; ViRGE and Mach64 none). With one server such a
  definition would apply to every port, so the hooks became `struct
  xddx_hooks`, registered in each port's descriptor; the server's functions
  dispatch to the running port's member and keep their defaults.
- **Configuration.** Compiling every server unit in both configurations
  shows code differences only in `XAACreateInfoRec` and
  `xf86CreateCursorInfoRec` (allocation sizes of `XAAInfoRec` and
  `xf86CursorInfoRec`, whose layouts change with `RENDER`) and the ARGB
  cursor path. The server is built with `RENDER`/`PANORAMIX`, allocates the
  larger records and reads no member that moves, so ports with and without
  the macros share it; a test pins this. Of the drivers, only SiS
  (`sis310_accel.c`, `sis_cursor.c`, `sis_opt.c`), MGA (`mga_storm.c`), i810
  (`i810_cursor.c`) and VMware compile differently with `RENDER`; SiS and MGA
  then need `mipict.h` and Render helpers the server does not have.
- **GC scope.** On the merged objects, `--gc-sections` on the whole kernel
  link removes 89 sections of 82 non-port objects plus one port section (14,017 bytes of text in all):
  ACPICA debug units, BearSSL helpers, `ndis_resident.o`'s and
  `fs/security_path.c`'s text, constant pools, `.modinfo`. That is outside
  the directive (port objects) and unreviewed, so the collection runs inside
  the ports' own relocatable link (`link_ports`, `-r --gc-sections -u
  <export>...`) and the canonical kernel link is unchanged.

### What changed

- `xddx/build.py`: `server_sources`, `driver_sources`, `uses_server`,
  `server_flags` (`SERVER_DEFINES`, `SECTION_FLAGS`), `server_includes`,
  `link_ports` (per-port localisation and the refusal of a port defining a
  server symbol, one relocatable link, `-r --gc-sections` rooted at the
  exports, sections merged by kind, undefined symbols checked).
- `scripts/build_kernel.py`: `xddx_server_objects` (once per output
  directory), `ddx_port_objects`, `xddx_family`; the kernel loop links the
  nine native ports and the server as `xddx_ports.o`, VESA and Savage alone;
  `module_port_object` links `CIRRUS.CKM`'s port with the same server
  objects (KM1). The VMware DDX recipe joins the loop's recipe list.
- `xddx.h`: `struct xddx_hooks`, `XDDX_HOOK`, the descriptor's trailing
  `hooks`; server dispatchers in `xserver.c`, `server.c`, `i2c.c`, `ddc.c`,
  `native_ddc.c`; the nine port glue files register their hooks (RIVA's
  failed-start path calls its own `driver_abort_start`).
- `bootinfo_get` (`kernel.h`, `core/main.c`); `cirrus/driver.c` uses it;
  `g_boot` is no longer a module export.
- `EXPORTS` constants added to the VESA, Savage and RIVA 128 recipes (the
  others had them).
- Tests: `test_xddx.py` `SharedServerTests` (kernel bundle and module port
  through the build script's own functions; GC fixture; refusal fixture;
  server configuration; hooks dispatch), `tests/host/xddx_hooks_test.c`,
  `test_vmwaresvga.py` (the VMware DDX in the one bundle),
  `test_kmod_exports.py` (`bootinfo_get`, no `g_boot`),
  `cirrus_driver_test.c` (the accessor).

### Measurements (round 5)

Private kernel links (`scripts/build_kernel.py --out`, no image): base =
the merge 7fa5fdd75 before the round-5 changes; round 5 = the committed
tree 076cf8700 (build ID `076cf8700c61`, not dirty). The links were removed
after measuring; `build/codex/xddxinteg-logs/r5/sizes.txt` and the two
build logs keep the figures.

| Item | Base (7fa5fdd75) | Round 5 |
| --- | --- | --- |
| `__kernel_end` (physical) | 0x00e5b000 | 0x00cdb000 |
| Boot-map headroom (2,097,152 required) | 638,976: **fails** | 2,211,840: **passes** (114,688 to spare) |
| `VMM.ELF` text / data / bss | 12,729,827 / 80,716 / 1,187,840 | 11,200,578 / 71,948 / 1,155,072 |
| Nine native ports (ViRGE, Mach64, 3dfx, SiS, Rage 128, Trident, MGA, RIVA, VMware) | nine objects, each with its server: 2,764,535 / 29,636 / 41,745 | `xddx_ports.o`: 1,177,651 / 20,824 / 7,148 |
| Same objects, one server, no GC (B alone) | | 1,202,998 / 20,956 / 7,135 |
| VESA port object | 63,884 / 76 / 7,233 | 45,815 / 76 / 7,233 |
| Savage port object | 124,928 / 0 / 4 | 124,931 / 0 / 4 |
| `CIRRUS.CKM` | 324,800 bytes, RO 62 p, 6,103 relocs (round 4) | 244,508 bytes, RO 183,364 B / 45 p, RW 7,513 B / 2 p, 53 imports, 4,913 relocs |

B (one server) saves 1,561,537 bytes of text; C (collection) another
25,347 in the bundle and 18,069 in VESA (most of its private soft-float).
fx-i915's linked module, new in this merge, costs 380,928 bytes of headroom
(round 4's merged tree: 1,019,904).

### Verification (round 5)

Host evidence on 076cf8700 (and, for the first chain, the same tree before
the commit). Exact commands and exit codes: the lane report
`build/codex/fx-xddxinteg-report.md`, section "Round 5"; logs
`build/codex/xddxinteg-logs/r5/`, `r5a-*.log`, `r5b-*.log`; chains
`tools/final_r5.sh`, `tools/final_r5b.sh`.

- **Private kernel link of 076cf8700:** compiles, links (`--no-undefined`,
  the KM14 weak-reference and scanner checks, the module stage), **passes
  the boot-map guard** (headroom 2,211,840), the FPU/SIMD audit and the
  `.kmod_manifest` read-back (644 bytes, 1 module).
- `test_xddx.py` (now 7 tests, `SharedServerTests` included): exit 0.
  The bundle built by the build script's own functions exports only the
  nine ports' prefixes, defines each server name once, leaves undefined only
  `ALLOWED_UNDEFINED`, has four merged sections and no FPU/SIMD; the GC and
  refusal fixtures; the 40 server units differ between the two
  configurations only in the five allowed functions; `xddx_hooks_test.c`
  (21 members dispatched, defaults, one run at a time across ports).
- Round 4's 44 suites plus `test_kernel_boot_statics` and `test_bootmap2`
  (46, one at a time, `nice -n 19`): 41 exit 0 in the first chain. Of the
  five failures, four were this round's and are fixed in 076cf8700, rerun
  exit 0: `test_s3virge_ddx`, `test_mach64_ddx` (their strict host builds
  flag the positional descriptor without `hooks`: explicit NULL added),
  `test_display_driver_model` (the build script's literal
  `drivers/video/xddx/build.py` read as a port recipe: now `XDDX_BUILD`),
  `test_kmod_build` (62 RO pages expected: now 45, plus the accessor
  assertions). `test_presenter_display` fails only on
  `test_window_present_families` (`intel2d`, `linuxdrm`, `vmwaresvga`),
  inherited: those families' `drm_driver` tables are on the integration head
  3c16a9508, the test is identical to it, and no file of this round has such
  a table (round 4: `linuxdrm`, `vmwaresvga`; fx-i915 adds `intel2d`).
- `test_render3d.py RenderTests.test_target_objects` compiles the files
  of `git diff --name-only`: on the uncommitted tree it compiled the xddx
  units with the generic kernel flags (exit 1); on 076cf8700 exit 0.
- Kernel i686 rules: `ddx_i686_r2.py` (14 recipes, 4 KiB frames, no
  FPU/SIMD, only allowed undefined symbols) and `mainlist_i686.py`: exit 0;
  `test_r128_ddx.py R128Ddx.test_model_i386`, `test_deskaccel.py`: exit 0.
- `host_kmod_tests.sh`: exit 0 (24 groups). `test_kmod_exports.py`: exit 0
  (`bootinfo_get` exported as code, `g_boot` not exported).
- `gen_api_reference.py --check`, `host_abi_tests.sh`: exit 0 (no `abi.h`
  or public SDK header changed).
- `native_layout_inventory.py --check-classes --summary`: exit 1, 83
  unclassified, 40 stale: the same as round 4 and as 9372c8d2f (inherited).
- `host_kernel_tests.sh`: exit 1 after 74 s: `bootmap2` PASS,
  `native-layout` FAIL (inherited, above), then the stop under `set -e` at
  `audioroute_ids.inc`, untracked on the integration too, as in rounds 2-4.
- Loss check: `lost-lines.py HEAD wt/beta-img53L` against the same check on
  the merge 7fa5fdd75 differs only in `xserver.c`: the six weak hook
  defaults and their comment, rewritten as dispatchers (intended). The other
  entries are the same on 7fa5fdd75 (rounds 1-4's recorded rewrites).
