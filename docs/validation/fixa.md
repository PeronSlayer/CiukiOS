# fx-fixa: upd13d integration defects, group A

Date: 2026-12-03. Directive: `docs/directives/fx-fixa.md`. Tree: `wt/upd13d` at `47c7b73cf`.
Host evidence only (no QEMU, no image build).

## 1. render3d owner test: USER display fixtures after the resident primary

`tests/host/render3d_cds_bridge.c` includes the production `sdk/win32/user32/display.c` and supplies the few
USER services it calls (window table, lock, wire, `GetForegroundWindow`...). fx-hlaccel added to `display.c`:

- `now_ms=%u` in `display_record` (`u32_ticks`);
- `release_window` -> `resident_windows_drop` -> `resident_window_drop`, which names `u32_gdi`,
  `u32_gdi_resident_surface` and `u32_free`.

Both are reachable from `ChangeDisplaySettingsA` and the lease calls the fixture drives, so `--gc-sections` keeps
them and the link of `build/host/render3d/owner` failed on the four names. The dependency in `display.c` is right
(the lease release must return resident window surfaces first); the fixture was missing the services.

Decision: the fixture supplies them, as it supplies every other USER service, instead of linking `runtime.c` and
`gdi_bridge.c` (they would bring the whole window manager and collide with the fixture's own window table):

- `u32_ticks`: a fixture clock;
- `u32_gdi`: NULL, the state of USER before `u32_set_gdi` (runtime.c). `display.c` tests it before the resident
  primary or a resident window surface is created, so no surface becomes resident here;
- `u32_gdi_resident_surface`, `u32_free`: assert that they are not reached (`u32_free` accepts NULL).

Class: the second fixture that includes `display.c`, `tests/host/win32/user32/gl_lease_patterns_test.c`
(`tests.host.win32.user32.test_gl_lease_patterns`, not in the sweep), lacked `u32_ticks`,
`u32_gdi_resident_surface` and `u32_free` in the same way and received the same three definitions.

### 1b. Same class: the GDI lock test and the cache-epoch test

Two more host fixtures were written against code fx-hlaccel changed:

- `tests.host.win32.test_kernel32` `test_lock_wake_without_waiters` extracts the body of `gdi_lock`/`gdi_unlock`
  from `sdk/win32/gdi32/objects.c` into `lock_wake_test.c`. `gdi_unlock` now calls `gdi_resident_end_call`
  (`gdi32/resident.c`: the resident surfaces' CPU snapshot ends with the outermost GDI call) before it releases
  the lock, and the extract did not compile. The test now models that boundary and checks it: called once per
  outermost unlock, with the lock still held by the caller (100000 uncontended pairs plus every contended entry).
- `tests.host.test_render3d` `test_cache_epoch` (`savage3d_backend_test.c` `cache_epoch3d`) took and released the
  presenter to make `fbdev_batch_video_target` see the offscreen rows. On upd13c `presenter_unlock` asked the
  owner for the rows at every unlock; fx-hlaccel made it publish only rows an operation proved while it held the
  presenter (`fbdev.c` `presenter_unlock`: "Querying the owner here can lazily claim a new heap after a failed
  handoff or a stale request, outside that request's admission checks"). The test modelled the old contract. It
  now does what a client does, the `CIUKI_ACCEL_OFFSCREEN` query (`fbdev_accel_request`), and asserts both sides:
  `-EAGAIN` before the query, the rows `(end << 16) | first` from it, a target after it. Product unchanged.

## 2. nouveau WGL kernel fixture: one counter, two names

The add-in board query (`CIUKI_DRM_VOODOO_TOKEN`) is answered by the transport model
(`tests/host/drm_transport_model.h`) on the add-in route and counted apart from the CONTROL copies. Two lanes
added that counter independently: fx-integfix10 (`704724430`) as `addin_refused`, fx-gpuhist round 23
(`e71b29704`) as `addin_probes`. The merge kept the model of round 23 (`addin_probes`, also read by
`mesa_i915_wgl_kernel_test.c`) and the nouveau test of integfix10 (the same source is built by
`tests.host.test_mesa_ref_wire` `test_nouveau_kernel_port`). Both count the same event (every board-token
request the model answers with ENODEV or EINVAL), so the test now reads `addin_probes`; its assertion
(`board_probes == drm_model.addin_probes`: every board query was refused on the add-in route, none reached the
nv2d driver's CONTROL count) is unchanged.

## 3. `msvcrt.dll!_copysignf` imported by the Gallium modules

Sources:

- Wine 10.0 `dlls/msvcrt/msvcrt.spec` line 373: `@ cdecl -arch=!i386 _copysignf(float float) copysignf`
  (<https://gitlab.winehq.org/wine/wine/-/blob/wine-10.0/dlls/msvcrt/msvcrt.spec>; the pinned copy is
  `tests/host/win32/wine_specs/dlls/msvcrt/msvcrt.spec`, SHA-256 `d332ca49...`). The 32-bit msvcrt.dll does not
  export `_copysignf`; `_copysign` (line 372) is exported on every architecture.
- Wine 10.0 `include/msvcrt/math.h` (vendored `third_party/wine/mesa-headers/math.h:222-254`): `copysignf(x,y)`
  is the macro `_copysignf(x,y)`; `_copysignf` is an inline wrapper of `_copysign` only when
  `defined(__i386__) && _MSVCR_VER < 120`, otherwise an imported CRT function (msvcr120.dll exports it,
  `msvcr120.spec:1077`).
- Wine 10.0 `libs/musl/src/math/copysignf.c`
  (<https://gitlab.winehq.org/wine/wine/-/blob/wine-10.0/libs/musl/src/math/copysignf.c>): the implementation
  Wine links where the export exists.

Cause: the module profile compiles Mesa 21.3.9 with `_MSVCR_VER 120` (`sdk/gallium/compat/pe/pe_config.h`, needed
for the C99 classification macros), so `nir_constant_expressions.c` (`fquantize2f16`, `nir_opcodes.py:307,917`)
calls an external `_copysignf`. `profiles.link_pe` turns an undefined C name into a msvcrt.dll import when
`sdk/mesa/compat-pe/msvcrt-exports.json` lists it, and that list (fx-mesasavage, `6fa102859`) had been taken from
the spec without its `-arch` flags: 34 of its 1212 names are not exported by the 32-bit DLL. The import has been
in every Gallium PE module since fx-gpuplat round 4; the closure guard saw it when the GPU consolidation merge
(`105a41241`, fx-gpumerge) staged `CIUKIGL-{SOFTPIPE,SVGA,I915,NV30,R300}.DLL` in the image.

Decision (the directive's second branch: Wine's 32-bit msvcrt has no such export, so the import is avoided):

- `sdk/mesa/compat-pe/msvcrt-exports.json` lists only the entries of the i386 build (1178 names; removed:
  `__C_specific_handler __jump_unwind _chgsignf _copysignf _finitef _fpclassf _isnanf _local_unwind _logbf
  _nextafterf _scalbf _setjmpex acosf asinf atan2f atanf ceilf cosf coshf expf fabsf floorf fmodf frexpf log10f
  logf modff powf setjmp sinf sinhf sqrtf tanf tanhf`). A module that needs one of them now fails its link with
  an undefined symbol instead of producing a DLL that cannot load.
- `sdk/gallium/platform/pe_math.c` defines `_copysignf` (the musl definition Wine uses), next to the other C99
  functions the 32-bit msvcrt.dll lacks.

Checks:

- every staged GL and Glide DLL of the upd13d build (10 `CIUKIGL-*`, 2 `CIUKIGL-VOODOO*`, 6 `GLIDE*`) was
  compared with the export table of the built `msvcrt.dll` (1290 names): `_copysignf` in the five Gallium
  modules is the only import outside it, so no other module depends on a removed name;
- the ten GL modules rebuilt in this worktree (`scripts/win32/glmodules.py`) with the filtered list: all link;
  the import closure tool (`scripts/win32/import_closure.py`) over the upd13d image's system DLLs and the
  rebuilt modules reports no unresolved import in them (the image's own five old copies stay reported until the
  image is rebuilt);
- the softpipe module relinked from the objects of an earlier build: with the filtered list and the old
  platform unit the link stops at `undefined symbol: __copysignf` (only that); with the new `pe_math.o` it
  links, 79 msvcrt.dll imports, all exported by the built msvcrt.dll;
- regression tests: `tests.host.win32.test_w32exports.ModuleCrtAllowList` (the list against the pinned spec
  with `-arch` honoured; fails on the old list with the 34 names) and `_copysignf` against glibc in
  `tests/host/gallium_pe_math_test.c` (run by `tests.host.test_gallium_profiles`).

The list is an input of the GL module and Voodoo DLL caches (`scripts/win32/glmodules.py`,
`scripts/win32/voodoo.py`): the next `make apps` rebuilds them.

## Results

See `build/codex/fixa-report.md` for the commands and the numbers of this run.
