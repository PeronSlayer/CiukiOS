# fx-hostred2b: host test reds and over-bound modules (GL, 3D, Win32, Half-Life, filesystem)

Directive `fx-hostred2b`, worktree `wt/hostred2b`, base `80c719bea` (`wt/rcmerge`). The findings came from the
parallel host sweep of lane fx-hostpar (on `3bfd7eaea`); every unit was re-checked on this base first.
Per unit: the cause, the class (stale test, product regression, environment), the fix and the evidence.
No product code was changed; every fix below is in a test, its fixture or its recipe.

## Red units

### 1. `test_glcost`: two stale recipe dependencies

- Cause 1: fx-d3dtests (`0ae72e49e`) turned the glfast board-module hooks of `tests/host/mesa_glfast.inc` into
  `static glfast_module_load/symbol/free` and made the new `tests/host/mesa_wgl_d3dtests.inc` call them as its
  fallback. Those three functions sit inside `#ifndef GLFAST_BENCH_ONLY`, and the glcost (and glfast) benchmarks
  build `mesa_wgl_test.c` with `-DGLFAST_BENCH_ONLY`: `glfast_module_load` undeclared.
  Fix: the bench-only branch defines the three hooks as "no module" (load returns 0), which is what the bench
  builds had before `0ae72e49e`: opengl32's `gl_test_module_*` were weak and left undefined there, so
  `sdk/win32/opengl32/module.c` `load()` returned 0.
- Cause 2 (seen once cause 1 was fixed): fx-chromerec part 2 (`cd5056034`) made `display_present_session_end`
  (`src/kernel/core/display_present.c:897`) call `registry_valid`. The presenter fixture
  (`display_present_test.c -DMESA_PRESENT_FIXTURE`) is compiled with `-ffunction-sections`, and every test recipe
  that links it (`test_glfast.py`, `test_mesa_wgl.py`, `test_mesa_x86asm.py`) links with `-Wl,--gc-sections`;
  `glcost_bench.py` did not, so the unused function kept an undefined `registry_valid`. Fix: `-Wl,--gc-sections`
  in `glcost_bench.py`, and in the two manual benchmarks with the same link (`glfast_bench.py`,
  `q3mesa_bench.py`; no host test runs them).
- Class: stale test recipe. Evidence: with `git show HEAD:tests/host/mesa_glfast.inc` the bench fixture fails
  `clang -fsyntax-only -DGLFAST_BENCH_ONLY` (`call to undeclared function 'glfast_module_load'`); with the fix it
  compiles; without `--gc-sections` the link fails (`undefined reference to registry_valid`); the non-bench
  build used by `test_glfast`/`test_mesa_wgl` still compiles with `-Werror`.

### 2. `test_hlmenu6_r12`, `test_hlmenu6_r13`, `test_hlmenu6m`, `test_hlmenu9`, `win32.test_hlpaint`

- Cause: fx-gtatexenv (`9ee924de2`) added `static bool texenv_applied()` to
  `src/kernel/proc/win32/diagnostics.c` directly before `texture_record`. The tests copy the production paint
  functions as text, from `w32_paint_blocked(` up to `static void texture_record(`, so the copy gained the helper
  without its caller: `-Wunused-function` under `-Werror`.
- Fix: one cut, `tests/host/test_hlmenu6_r13.py` `paint_functions()`, used by `page_source()` (r13, hlmenu6m,
  hlmenu9, hlpaint) and by r12's own extraction: the range ends at the first of `static bool texenv_applied(` and
  `static void texture_record(` (earlier revisions, read with `git show`, have only the second).
- Second cause found in r12 and r13 once they compiled: the USER fixture (`user32_test.c` `run()`) creates its
  server state with `mkdtemp("build/host/win32/user32/state-XXXXXX")`, relative to the working directory, and
  neither module creates that directory. In serial discovery `test_hlmenu6` (sorted earlier) creates it; run
  alone, in a fresh tree or as one sweep unit, both revisions abort at `mkdtemp`, and the base's expected
  rejection is then satisfied by that abort, not by the check it names. Fix: both `setUpClass` create the
  directory, as `test_user32.run_fixture` and `test_hlmenu6` already do. Evidence: with
  `build/host/win32/user32` removed first, `test_hlmenu6_r12` passes (4 tests, 163 s) and `test_hlmenu6_r13`
  (3 tests, 139 s); with the folder removed and its creation suppressed (`pathlib.Path.mkdir` patched for that
  path only, i.e. the module as before), r13 fails 7 subtests, each at `user32_test.c:9692: mkdtemp(dir)`.
- Class: stale test (text extraction) and environment order dependence.
- Third cause, `test_hlmenu9.test_round6_native_accounting` (seen once the paint page compiled): fx-gtaload
  (`b69b50cd6`) made `src/kernel/proc/win32/syscall.c` call `w32_cpu_call` (lines 228 and 283, process-wide CPU
  attribution), and `tests/host/proc/hlmenu9_native_test.c` links that unit without the CPU-call service: `undefined reference to
  w32_cpu_call`. Fix: the test stubs it as a no-op, as `tests/host/win32/syscall_latency_test.c:11` does for
  the same unit. The fixture never sets `process->w32`, and the production function
  (`src/kernel/proc/win32/cpu_window.inc:43`) returns at once without it, so the no-op is the production
  behaviour here; the test checks the latency classification (`slow_records`, background flags), not the
  CPU window. Class: stale test. After: the test
  passes (9.7 s); the module's groups pass (`hlmenu9-a` 433 s, `hlmenu9-b` 316 s).

### 3. `test_hlmenu5`: `lease-input-base.c` incomplete `struct w32_process`

- Cause: fx-cursorshm (`62cb1b433`) added `test_cursor_page` to `tests/host/lease_input_test.c`; it declares
  `struct w32_process` itself but gets the type only through `#include <ciuki/w32_objects.h>` of the
  production `lease_input.c` it includes. `test_hlmenu5.test_kernel_geometry_input` links the same test file
  with the `lease_input.c` of `0855ce06a` (its negative control), which predates that include.
- Fix: `lease_input_test.c` includes `<ciuki/w32_objects.h>` itself, after the production unit (guarded header;
  no change for the current tree).
- Class: stale test.

### 4. `test_glmodules_image`: `CIUKIGL-TRIDENT.DLL` imports `kernel32.dll`

- Decision from the module's sources: the product is right, the expectation is stale. Mesa 6.5.3's Trident
  driver (`third_party/mesa-6.5.3-historical/upstream/src/mesa/drivers/dri/trident/trident_lock.h`) defines
  `UNLOCK_HARDWARE` as `DRM_UNLOCK`, whose slow path calls `drmUnlock`. CiukiOS's shared libdrm personality,
  `sdk/mesa/dri_platform.c`, retries a transient refusal of that unlock after a 1 ms pause since fx-chromerec
  Part 7 (`a3b2588ea`: "drmUnlock retries transient refusals"), as Linux's blocking `DRM_IOCTL_LOCK` waits
  (v6.1.100 `drm_lock.c`); on PE the pause is `usleep` in `sdk/mesa/pe_runtime.c`, i.e. `kernel32!Sleep`
  (recland Part 2, `50ed606da`, records it: "PE: pe_runtime.c usleep is kernel32 Sleep(1)").
- Evidence: the Trident module built alone (`sdk/mesa-historical/target.py build_module(out, 'trident')`)
  imports exactly `kernel32.dll: Sleep`; its link map keeps `_gpuhist_trident_drmUnlock` (platform.o, i.e.
  `dri_platform.c`) and `_gpuhist_trident_usleep` (runtime.o) and imports `__imp__Sleep@4`. The ViRGE module
  (no `drmUnlock` path) still imports only msvcrt.
- Fix: the test expects `['kernel32.dll', 'msvcrt.dll']` for Trident and, stricter than before, exactly
  `['Sleep']` from kernel32 (no threads, no TLS); riva128 and s3v keep msvcrt only.

### 5. `test_mesa_radeon_kms_wgl`: `argparse` at import

- Cause: the script (`97e3330a9`) parsed `sys.argv` at import; under `unittest discover` the argv is
  discovery's, so the import exited 2 (a failed import, in serial discovery too).
- Fix: the body is `main(argv)`, the command line unchanged for `scripts/test/host_kernel_tests.sh` (native
  tier, then `--i386`); under discovery one test runs the native tier, as the sibling WGL modules
  (`test_mesa_radeon_wgl.py`, `test_mesa_r128_wgl.py`) run theirs at import.
- Class: stale test (module shape).

### 6. `win32.test_registry_hive`: `RegLoadKeyA` of a hive with a REG_LINK value

- Cause: fx-ndis round 9 (`d49e166ca`) added `test_numeric_import_refuses_malformed_types` with REG_LINK (6)
  among the refused types, when `apps/w32srv/registry.c` `wr_put` refused it ("REG_LINK needs unsupported link
  creation/resolution semantics"). Two days later fx-ndis round 15 (`88af6f4df`) made `wr_put` store REG_LINK
  as data, "as Windows stores it in a key not created with REG_OPTION_CREATE_LINK", and left this case.
- Windows behaviour: Wine 10.0 `dlls/advapi32/tests/registry.c` `test_symlinks` (lines 2646-2654, "REG_LINK can
  be created in non-link keys"): `RegSetValueExA(key, "SymbolicLinkValue", 0, REG_LINK, ...)` on an ordinary
  key succeeds and `RegQueryValueExA` returns it as data. Microsoft's
  [Registry value types](https://learn.microsoft.com/en-us/windows/win32/sysinfo/registry-value-types)
  describes REG_LINK as the target path of a link created with `REG_OPTION_CREATE_LINK` and does not restrict
  the type to such keys; [RegLoadKeyA](https://learn.microsoft.com/en-us/windows/win32/api/winreg/nf-winreg-regloadkeya)
  names no value-type validation of the hive ("must be a local file that was created with the RegSaveKey
  function"; a nonzero Winerror.h code on failure). Windows 98's registry has no link keys
  (Resource Kit chapter 31, table 31.3, lists no link type). So a CREG hive holding a REG_LINK value is not
  malformed: the product is right.
- Fix: the refused-type cases keep 5 (wrong width), 11 (wrong width) and 65536 (out of range); REG_LINK
  becomes a positive case in the same test: the hive loads under HKU and the value reads back with type 6 and
  its bytes.
- Class: stale test.

### 7. `win32.test_hlreturn`

The `fake.c:67 fake_send: Assertion desk_parse(...)` and `v3_test.c:5121` lines of the fx-hostpar log are the
expected output of the module's negative controls (printed after "base rejected"); every case passed until the
900 s bound. Only the bound applies (below).

## Modules over the 900 s unit bound

Measured on `80c719bea`, alone, `nice -n 19`, one test at a time in the module's discovery order (a run
stopped at 900 s resumed at the test in flight; a test killed by itself would have been reported as over the
bound). Times are each test's wall time, without `setUpClass`. Another lane's host tests and a second runner
of this lane shared the workstation throughout, as in the sweep.

| Module | Tests | Sum of tests (s) | Longest tests (s) | Why it is long |
| --- | --- | --- | --- | --- |
| `test_render3d` | (10 parts) | 5,885 (the ten part groups) | parts 557-630 | fx-followups7: 3D service sweeps; it already had parts |
| `win32.d3d9.test_d3dsav` | 22 | 1,666 + class fixtures | `CooperativeLevelTests` 407, `DirectDrawFirstTests` 274, `CpuPathTests` 273, `ParkedTests` 271, `RetargetTests` 270, `WindowedCapsTests` 170 | each per-family class builds the d3d9 runner for nine families (`build.build_runner` per family) and runs them |
| `test_radeon3d` | 11 | 1,644 | `fullsize_r200_xga` 359, `fullsize_r100` 344, `fullsize_r200` 338, `fullsize_r100_xga` 331, `h1` 226 | four sanitized full-size reference renders and the H1 run |
| `win16.test_inst16` | 20 | 1,281 | `is3_acrobat_reader_16_installs_on_windows_3x` 355, `is3_acrobat_reader_16_own_gate` 140, `wise16_popdemo` 132 | original Windows 3.x installers run to completion |
| `test_intel_ddx` | 9 | about 1,250 | `gtt_provider` over 900 alone; `inventory` 36 | see below |
| `win32.test_hlreturn` | 66 | 996 + about 77 fixture | `round7_desktop` 178, `round6_desktop` 170 | each round builds its base revision (about 70 s) for its negative control |
| `test_ntfs_rw` | 56 | 980 | `power_cut_during_spill_sparse_fill_and_aliases` 343, `power_cut_at_every_write_request` 133 | power-cut replays at every write request, checked by ntfs-3g |
| `test_modeseam` | 9 | 956 | `mode_families` 337, `round3_chain` 276, `desktop_sequences` 166, `user32_sequences` 139 | per-family presenter builds and chain replays |
| `test_hlmenu9` | 12 | 780 | `round5_review` 167, `round4_review` 154 | review rounds against their base revisions; 823 s in the 2026-12-23 sweep |
| `test_hlmenu5` | 7 | 729 | `round2_user` 203, `desktop_boot164` 168, `round2_pointer_owner` 168 | 852 s in the 2026-12-23 sweep, within 6 % of the bound |

The one single test over the bound, `test_intel_ddx.IntelDdx.test_gtt_provider`: killed at 900 s during the
sixth of its eight allocation sweeps. Its time line from the build folder: the Intel DDX, AGP provider and
i810 DRM objects took 16 s; the sanitized Mesa 7.11.2 i810 library (`build/host/mesa-i810-sanitize`, cold)
158 s; the four 32 MiB sweeps 460 s (115 s each); the 64 MiB sweeps about 130 s each. One sweep brings the
AGP provider up about 350 times and binds, unbinds and frees about 2,400 allocations under ASan (13,035 log
lines per sweep). The test already reads `CIUKI_INTEL_GTT_APERTURES` and `CIUKI_INTEL_GTT_CHIPS` ("two
sequential 32/64 shards cover the same default cases"), so the fix is a partition of the existing chip
variable over `gtt_chips()`; no case is dropped and the test's assertions are unchanged. A partition by
aperture was tried first: `intel-ddx-gtt-32` took 452 s and ran exactly the four 32 MiB sweeps (its log:
`Intel DDX allocation sweep: 32 MiB, chip 7121/7123/7125/1132`), but `intel-ddx-gtt-64` took 765 s (about
190 s per 64 MiB sweep beside another runner), too close to the bound; one chip at both apertures per group
leaves two sweeps per group.

The groups and their measured times are in `docs/design/test-architecture.md` ("More suite groups: modules
over the unit bound") and in `measured_seconds` of `tests/host/suite_groups.json`.

## With fx-hostpar merged

The sweep was merged into `wt/rcmerge` (`0b3181154`) while this lane ran. A copy of `wt/rcmerge` (`git
archive` of `scripts`, `tests/host`, `config`, `Makefile`) with this lane's 15 changed test files on top
stops at once: `host_sweep: chain gallium-core: module:win32.d3d9.test_d3dsav matches no unit`. The merge
needs three edits, in `build/codex/hostred2b/hostpar-merge.patch` (applies to `0b3181154`):

1. `tests/host/host_sweep.json`: chains `gallium-core` and `win16-apps` name
   `group:tests.host.win32.d3d9.test_d3dsav/*` and `group:tests.host.win16.test_inst16/*`; the ten
   module-unit estimates of grouped modules go (the groups' estimates come from `suite_groups.json`).
2. `scripts/test/host_kernel_tests.sh`: the render3d `--part` loop runs only when `suite_groups_external` is 0,
   as the kernel-loader groups loop does; otherwise the sweep would run the ten parts twice, once inside the
   script and once as groups, in the same `build/host/render3d`.
3. `tests/host/test_host_sweep.py`: a `sweep_unit` line of a grouped module (`test_intel_ddx.py`,
   `test_radeon3d.py`) is a duplicate of its groups; a group may wait for the script through an ordinary
   chain that holds the script (`gallium-core`, which the d3dsav groups share), never through
   `modules_run_by`; the render3d guard is asserted like the kernel-loader one; the `test_render3d` and
   `test_mesa_radeon_kms_wgl` allowlist reasons say what the script now runs; `test_chain_configuration`'s
   examples name existing units (`module:test_bootmap3` for a module the script runs; the groups
   `test_hlmenu5/hlmenu5-desktop` and `test_render3d/render3d-part-1` for units that do not wait for it).

On that copy with the patch: `host_sweep.py --list` exit 0 (56 groups) and `python3 -B -m unittest
tests.host.test_host_sweep` exit 0 (34 tests). Without the patch: `--list` exit 1 (the message above); without the chain-example edit, 33 of the 34 pass
and `test_chain_configuration` fails (`'module:test_render3d' not found`).
