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
