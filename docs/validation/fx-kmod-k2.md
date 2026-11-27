# fx-kmod K2 — every graphics family a module (implementation record)

Directive `docs/directives/fx-kmod.md`, section "Implementation K2"
(2026-11-25 22:58). Contract `docs/design/kernel-modules.md` (rounds 1-3,
accepted) and its K2 amendment, section 13. Host evidence only: no QEMU, no
image build (directive rules). The QEMU checks for the lead are in
`build/codex/kmod-report.md` ("Implementation K2").

K2 ran in three lanes in one worktree, each owning disjoint files (briefs:
`build/codex/kmod-k2-lanes.md`): **build** (the K2 implementer: build,
exports, manifest, registry table, every-bus Device Manager control),
**families** (the 16 `module.c` descriptors, each family's `exit`, the
per-family lifecycle tests; `build/codex/kmod-k2-lane-families.md`) and
**unbind** (provider operations replacing weak references, retained-pointer
rows of the 3D service, DRM, DRI1, the shared X server and the Linux DRM
layer; `build/codex/kmod-k2-lane-unbind.md`). This file records the build
lane and the integration.

## 1. Where each build-lane item lives

| Item | Implementation |
| --- | --- |
| The module list (17 modules, sources, DDX recipes, prebuilt family objects) | `scripts/build_kernel.py` `MODULES`, `build_family_objects`, `build_modules` (three phases: objects and imports, export table, descriptors and links) |
| The Linux DRM layer built once, before the modules, linked into `VMM.ELF` | `build_kernel.py` `build_linuxdrm_library` |
| Library exports of the X server and the Linux DRM layer (section 13.2) | `scripts/kmod_exports.py` `library_exports`, `interface_basis`, `LIBRARY_REVIEWED_DATA`, `LIBRARY_RETAINS`; `build_kernel.py` `library_specs` |
| The kernel's one X server, linked after every kernel object | `xddx/build.py` `link_server`, `server_globals`; `build_kernel.py` (`server_keep`) |
| A weak kernel reference never loses a kernel definition | `build_kernel.py` `check_weak_resolved`, `kernel_undefined` |
| The display table all stubs; capacity and overflow | `src/kernel/drivers/video/registry.c` (`entries[]`, `DISPLAY_STUB_*`, `make_stub`); `build_kernel.py` `check_display_stub_capacity` |
| Accessors for the 64-bit data (`ktime_ticks`, `ktime_tsc_per_ms`, `cpu_tsc_available`) | `include/ciuki/kernel.h`, `timing.h`, `core/sync.c`; `kmod_exports.py` `REVIEWED_DATA` |
| One module may repeat a display ID | `scripts/kmod_build.py` `parse_meta`, `check_cross_module` |
| Provider `.class`/`.meta` checked at link time | `kmod_build.py` `check_descriptor` |
| `CKM_ATTEMPT_FILE_BYTES` 36 | `include/ciuki/kmod.h`; `kmod_build.py` `ATTEMPT_FILE_BYTES`, `PROVIDER_FMT`, `LEAF_RE` |
| The module FPU/SIMD audit with the kernel's allowances, on the unstripped link | `build_kernel.py` `module_audit`; `kmod_build.py` `link_module` |
| `RADEON_KMS_LINK` retired (KM14 step 3); `NOUVEAU61_LINK`/`I915_LINK` per module | `build_kernel.py` |
| Disable and driver override on every bus | `core/devices.c` `profile_governed`, `devices_control_target`; `core/kmod_request.c` `device_lookup`; `core/kmod.c` `unbind_class`, `kmod_request_execute`; `include/ciuki/kmod.h` `KMOD_DEVICE_CLASS`, `KMOD_DEVICE_OTHER`; the `abi.h` comment of call 106 |
| Every built module through the real loader | `tests/host/kmod_modules_test.c`, `tests/host/test_kmod_built_modules.py` |

## 2. Decisions taken by the build lane, with their evidence

See contract section 13 for the decisions themselves. Evidence:

1. **Library exports are versioned by interface content.** Measured: the
   clang JSON AST of `drm_gem.c` alone is 53 MB; the type graph over the
   whole-module headers would not fit the build's 3 GiB cap.
2. **The X server keeps global what the kernel itself references.** The
   first K2 build linked the server before the kernel's objects were
   compiled and kept only the module imports: `xddx_references` (the unload
   scan's entry, defined in `xserver.c`, weak in `fbdev.c`) would have been
   localized and dropped, and the scan would have skipped the server's rows
   in silence. The link now runs after every kernel object, and
   `check_weak_resolved` fails the build on that class of loss.
3. **The stub table was 3 records from full.** The 17 modules declare 509
   PCI records against a capacity of 512; an overflow dropped a family's
   stub without a log line. Capacity 1,024, a log line, and a build check.
4. **`.meta` was 0 for every second provider** of `INTEL.CKM`, `S3.CKM`
   and `SIS.CKM` in the first K2 build: the link-time check counted the
   providers but not their fields, and the real loader refused them at
   step 11 (`reason=provider`). The families lane fixed the descriptors; the
   link now checks `.class` and `.meta`, and the host test runs the real
   loader over every built module.
5. **Every-bus control.** The Windows 98 Device Manager offers "Disable in
   this hardware profile" for every listed device (Resource Kit
   `wrkc24_3.htm`). The kernel's boot admission already honoured
   `HWPROF.CFG` for COM (`0x70000+i`), LPT (`0x71000+i`), the game port
   (`0x72000+i`), ATAPI units (`0x40100+`), the SB16 (`0x50001`), USB
   devices (`0x60000+`) and the accelerator record (`0x30010`); K2 lets the
   control request persist those settings and act at once where a module
   holds the device.
6. **A video lease gives its MMIO window back.** `video_release`
   (`drivers/video/native.c`, the leases of the i740, i810 and Matrox DDX
   glue) returned the registry claim but kept the window that `video_map`
   reserved, so each start reserved another one. It now returns the window
   with a released lease (`vmm_release_mmio`); a lease that cannot be
   released is quarantined and keeps its window (KM10.4). The families lane
   wrote the change; the build lane accepted it because it sits in a module
   import that every image carries.
7. **Export census of the K2 build.** 982 exports: 255 marked kernel
   declarations (K1: 59), 384 X server names and 343 Linux DRM layer names
   (library exports, section 13.2); 958 code and 24 data (the reviewed
   lists). Eleven are RETAINS registrations; the K2 rows of 10.7.1 are
   `render3d_init` (`render3d:none`), `dri1_kernel_bind`, `dri1_irq_install`,
   `linuxdrm_ciuki_register` and `xddx_open`, beside K1's `hangdiag`,
   `irq_chain_add`, `ktimer_arm`, `kwork_queue`, `gameport_admit_borrowed`
   and `task_create_kernel`. `kmod_build.py` refuses a module that imports a
   registration without its release (KM14 step 4).

## 3. Sizes and the boot map (KM17)

Before: the integration head `0aa299384` (fx-xddxinteg round 5,
`docs/validation/fx-xddxinteg.md` "Round 5" table). After:
`python3 -B scripts/build_kernel.py --out build/host/kmod/k2b` on this
working tree (2026-11-26, build ID `0aa299384959-dirty`), exit 0.

| Measurement | Before K2 | After K2 |
| --- | ---: | ---: |
| `__kernel_end` (physical) | `0x00cdb000` | `0x009ae000` (-3,330,048) |
| Boot-map headroom (2,097,152 required) | 2,211,840 (114,688 spare) | **5,541,888** (3,444,736 spare) |
| `VMM.ELF` text (with rodata) / data / bss, `llvm-size` | 11,200,578 / 71,948 / 1,155,072 | 7,981,310 / 33,992 / 1,077,248 |
| `.text` / `.rodata` / `.kmod_manifest` | — | 6,542,902 / 1,420,088 / 18,320 |
| Modules in the manifest | 1 (`CIRRUS.CKM`) | 17 (22 providers, 509 PCI records) |
| Exports / schemas | 59 / 3 (K1) | 982 / 3 (`exports_version=d06a8df4`, `layout_version=ec15e6bd`) |
| Band guard (largest RO run / band) | 3 / 1,024 pages (K1) | 129 / 1,024 pages (`SIS.CKM`) |

The modules (`build/host/kmod/k2b/modules`; the SHA-256 prefixes belong to
this source state):

| Module | File bytes | SHA-256 (16) | RO run | RW run | Imports | Relocations |
| --- | ---: | --- | ---: | ---: | ---: | ---: |
| `CHIPSHQV.CKM` | 31,524 | `1cad834be5d9aa12` | 20,028 B / 5 p | 324 B / 1 p | 53 | 548 |
| `CIRRUS.CKM` | 103,236 | `f6882ea251f54877` | 60,496 B / 15 p | 2,397 B / 1 p | 171 | 2,430 |
| `INTEL.CKM` | 661,892 | `acd77146b73c3530` | 480,328 B / 118 p | 19,100 B / 5 p | 339 | 13,433 |
| `MACH64.CKM` | 361,028 | `c80c54bcf04fb7c9` | 256,272 B / 63 p | 5,132 B / 2 p | 259 | 7,630 |
| `MATROX.CKM` | 371,316 | `f485416e7b4389da` | 281,552 B / 69 p | 3,520 B / 1 p | 318 | 6,366 |
| `NEOMAGIC.CKM` | 30,644 | `b06e0fa6371ef990` | 18,040 B / 5 p | 624 B / 1 p | 47 | 596 |
| `NVIDIA.CKM` | 346,160 | `43ab06ce1f2d92dc` | 218,784 B / 54 p | 2,796 B / 1 p | 73 | 6,707 |
| `RADEON.CKM` | 706,436 | `8985713a675b76a9` | 460,640 B / 113 p | 52,804 B / 13 p | 303 | 15,870 |
| `RAGE128.CKM` | 208,644 | `03f9e8d689c7f751` | 133,148 B / 33 p | 6,268 B / 2 p | 266 | 3,684 |
| `RIVA128.CKM` | 92,964 | `2e5ad882bd0e64e9` | 57,308 B / 14 p | 1,615 B / 1 p | 178 | 1,868 |
| `S3.CKM` | 144,732 | `d4cf9a76bddbe646` | 89,316 B / 22 p | 4,184 B / 2 p | 228 | 3,024 |
| `SAVAGE.CKM` | 490,312 | `2427e337864cb00e` | 402,888 B / 99 p | 39,312 B / 10 p | 145 | 7,533 |
| `SIS.CKM` | 708,628 | `3a9dcba77dd77275` | 528,320 B / 129 p | 10,701 B / 3 p | 290 | 16,277 |
| `TDFX.CKM` | 184,828 | `83a79f2468bb88eb` | 121,176 B / 30 p | 8,313 B / 3 p | 240 | 3,615 |
| `TRIDENT.CKM` | 217,024 | `0aaf26248529f7a8` | 144,088 B / 36 p | 4,852 B / 2 p | 242 | 4,852 |
| `UNICHROM.CKM` | 127,032 | `f3aec07d233f86eb` | 96,132 B / 24 p | 3,896 B / 1 p | 90 | 2,306 |
| `VMSVGA.CKM` | 444,056 | `ad30313d7433c47d` | 310,928 B / 76 p | 8,456 B / 3 p | 384 | 9,040 |
| **All 17** | 5,230,456 | | 3,679,444 B / 905 p | 174,294 B / 52 p | 3,626 | 105,779 |

What this means for memory: the families left the boot map (3,330,048
bytes of `__kernel_end`), and a machine now holds only the module of the
adapter it has. A Savage IX/MX machine keeps `SAVAGE.CKM` (109 pages,
446,464 bytes in the module band); a machine whose adapter has no module
keeps none. All 17 loaded at once would take 957 pages (3,919,872 bytes),
which never happens: one display binding per adapter (KM8). The image's
`/System/Modules` grows by the 16 new files (5,127,220 bytes; KM15 packs
whatever `build/f0/modules` holds, and KM16 keeps them in the first update
part with `VMM.ELF`).

## 4. Verification

The exact commands and exit codes are in `build/codex/kmod-report.md`,
"Implementation K2", "Verification"; the lanes' own runs are in their
reports. Summary of the integrated tree (every host test one at a time
under `flock build/host/kmod.lock nice -n 19`):

| Tier | Result on the final tree |
| --- | --- |
| Compile, i686 apps (`ciuki-cc`, 4 KiB frames, `-Werror`) | 42 of 43 with the generic paths; `apps/setup/app.c` needs Setup's own include paths (`apps/setup/build_setup.py`) and passes with them, as does `rescue.c` |
| Compile, kernel (`scripts/test/kernel_unit_cc.py`, kernel CFLAGS) | 81 of 81 touched units, and `xddx/xserver.c` with the server recipe's flags |
| ABI layout, API reference, log schema | `abi layout: PASS (5083 target/native contract checks)`; `gen_api_reference.py --check` and `gen_log_schema.py --check` current |
| Kernel build (`build_kernel.py --out build/host/kmod/k2b`) | exit 0; the section 3 figures |
| The real loader over every built module (`test_kmod_built_modules.py`) | 17 of 17 loaded, 22 providers, 509 IDs, 3,626 imports, 132 meta mutations refused, 425 checks, 0 failures |
| `scripts/test/host_kmod_tests.sh` (K1 groups, the three K2 lane sections) | `SUMMARY kmod: groups=70 failed=0` on the final tree (`build/host/kmod/k2j`) |
| Family, DDX, X server and render3d suites | every suite that compiles a file K2 changed passes, except the pre-existing failures below |
| Exit releases with the real code | `sis3d`, `tdfx3d`, `radeon3d`, the mach64 and nv2d Mesa platforms, `i8103d` and the Savage platform (a growing lease) now run in their fixtures: kept while live, each window once after the settled stop, then nothing; `i740`/`i810` already ran through `INTEL.CKM`'s exit. `s3virge` and Savage 3D: audited by reading |
| Mesa, Gallium and H1 3D suites | 14 of 14 |
| WGL replays (drm.c, drm.h, dri1_irq.h with each family's DRM port) | 12 of 12 (mga, r128, radeon, unichrome, i810, mach64, sis, tdfx, savage, nouveau, nouveau kernel, i915 kernel) |
| Kernel-wide suites that compile K2's headers (boot statics, latency, stalls, mount fixtures, desktop gate, ...) | 15 of 15 through `unittest discover`, plus the security gate and runner contract |

Ten failures were K2's and are fixed: seven fixture or generated-file
updates found by the first integrated pass, a production defect in
MATROX.CKM's exit (the release guard named the display class's borrowed
framebuffer claim, so every unload after a DOS full-screen mode kept four
MMIO windows and every reload reserved four more), a host log sink for
the 3D service unbind's `klog`, and a recipe skip in `test_render3d.py`
for the X server's units. The report lists each with its cause. The
Matrox defect's class audit then read every window reservation of the
families: four sites (`s3savage/platform.c` `platform_alias`,
`s3savage/savage3d_owner.c` `heap_wc_map`, `s3savage/owner.c`
`offscreen_map`, `vmwaresvga/driver.c` `gallium_begin`) reserved a larger
window on growth and dropped the smaller one, which no exit could then
return; each now gives the smaller window back first
(`docs/validation/fx-kmod-k2-families.md`, "Integration, second part").
Seven fixtures now run the real exit releases that only fakes covered.

Pre-existing failures, not caused by K2 (the report gives the cause of
each): `test_rage3d.py` (a duplicate definition in
`tests/host/win32/gl/quake3.c`), `test_render3d.py test_registry` (nv2d's
`family_backend` since fx-nv30 round 8), `test_presenter_display.py`
(three `drm_driver` tables the test's list predates), `test_boot_modes.py`
(the console's early history), `test_folder_ids.py` (a literal in
`apps/hwreport/collect.c`), `test_devices.py` (the `control-effects` pin,
also on the integration head per `fx-savagefam.md`, and an untracked
generated audio include), `test_storage_throughput.py` (the harness lacks
`bootlog_diagnostic`), `test_testerlogs.py` (a dotted-quad log value, and
Cirrus, intel2d gen3 and Trident IDs the hardware ledger does not list),
and `scripts/hwledger.py check` with `test_hwledger.py` (the same three
ledger errors, which HEAD's own sources reproduce).

## 5. Deviations from the contract

- **Library exports are versioned by interface content** (13.2), coarser
  than KM4's per-symbol type graph; any change of an X or Linux header or
  flag re-versions every name of that library.
- **NVIDIA.CKM releases pinned claims in `exit`** (families lane deviation
  1): nv2d keeps its register and VRAM-tail claims across stops (a mode
  change reuses them), so `exit` releases them, not the stop (KM10.4 step 4).
- **Savage keeps its 4 KiB shadow status page across reloads** (families
  lane deviation 2) when 3D clients ran with the shadow on; freeing it needs
  the stop to program the shadow off first.
- **Probe-worker exit requests come from every settled 3D stop** (unbind
  lane deviation 1): a mode change or recovery before the first desktop
  frame can lose that boot's background 3D qualification (logged
  `reason=stopped`).
- **The probe-worker join is split** (unbind deviation 2): the display class
  waits (at most 1 s) until no task references the module; the zombie is
  reaped by the module's `exit` (`<owner>_probe_join`, called first in every
  family `exit`).
- **Savage's deferred 3D retry keeps its 10 s sleep** (unbind deviation 6):
  an unbind in that window finds the worker asleep in module text; the scan
  refuses (`kind=stack`), the module stays loaded with no binding, and a
  later unload succeeds.
- **Selective startup loads no display module** (KM11, `CBI_F_SKIP_SHIFT`),
  as Safe Mode; `accel=0` and a Basic/None graphics setting load the module
  load-only (modes and status, no activation; KM8).

## 6. Remaining gaps

- No QEMU or hardware evidence (directive rules); the checks for the lead
  are in the report.
- The hand-back to VESA is the display class's (fbdev.c), tested with the
  production class code in `kmod_display_handback_test.c` and, for Savage,
  through the production `display_ops_query`; the other families' lifecycle
  cases model the class query in the shared fixture.
- The Linux DRM layer library's own registries (registered DRM devices,
  shrinkers, the layer's timers and work) are not scanned directly; their
  kernel primitives are (ktimer, kwork, IRQ chain, tasks), and a module that
  registers through the layer unregisters in its own teardown.
- The i915, vmwgfx, radeon KMS and nouveau ports' per-device state is
  released by their own teardown through the Linux DRM layer and the 3D
  service unbind; no family `exit` audits it separately.
