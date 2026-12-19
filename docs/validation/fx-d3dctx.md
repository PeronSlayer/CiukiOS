# fx-d3dctx: acc-d3dsav Direct3D 7 cases and the WineD3D capability context

Written 2026-12-19. Base 6ee6fa421, QEMU evidence from image
a2a28c938ca2fdfd (suite acc-d3dsav, 19 Dec 01:12).

## Sources and decisions

- Wine 9.0 `dlls/wined3d/adapter_gl.c`, `wined3d_caps_gl_ctx_create`
  (vendored, `third_party/wine9-d3d/dlls/wined3d/adapter_gl.c` 310-380; the
  CiukiOS platform patch replaces `wglCreateContext` with the private
  `opengl32!gl_caps_context`): a hidden `WS_OVERLAPPEDWINDOW` window, its DC,
  a pixel format of the display depth, a context, `wglMakeCurrent`. A failure
  logs "Failed to make caps GL context current", and `wined3d_adapter_gl_init`
  then fails the adapter.
- Microsoft, [wglMakeCurrent](https://learn.microsoft.com/en-us/windows/win32/api/wingdi/nf-wingdi-wglmakecurrent):
  the DC "must refer to a drawing surface supported by OpenGL", "on the same
  device" with "the same pixel format" as the context; on failure the
  function returns FALSE. Window visibility is not a condition. CiukiOS's
  front end imposes none either. On QEMU, `wglCreateContext` succeeded on
  the same DC a moment earlier (`[gl] wgl phase=create reason=ready`).
  `wglMakeCurrent` writes no `make-current` record, and only one failure
  path in `context.c` writes none: `gl_mesa_bind` (`mesa.c`, capability
  branch), which returns -1 when no Mesa family driver answers the
  capability probe. That is the "GL provider refused" path that DirectDraw
  and Direct3D 8/9 fall back from by design (fx-d3dsav lead decision 2,
  2026-11-22).
- Design record `docs/design/direct3d-savage-qualification.md` section 19.2
  (fx-d3dquery): "A process-use diagnostic may remain; it must not decide
  object layout."

## Cause

- `acc-d3dsav-d3d8` (run 0e2e0c31, pass) logs the same sequence as the failing
  D3D7 runs: `wgl phase=create reason=ready`, `wined3d_caps_gl_ctx_create
  message=Failed_to_make_caps_GL_context_current`,
  `wined3d_adapter_gl_init`, then `direct3d8:no-hal-gl-refused` and
  `RESULT pass path=fallback api=8`. The capability context failure is the
  expected QEMU behaviour (no nominated Mesa driver), not a regression of
  the 18 December merges (fx-hlreturn, fx-gtad3d). The capability bind
  takes no display lease and does not read window visibility or the
  PLACE_MODE hold. fx-gtad3d's `tests/host/mesa_caps_extent.h` binds the
  1018x741 capability window of every family that has a capability
  context.
- `acc-d3dsav-d3d7` (run a12a86a4), `-2d` (56a480b5) and `-retarget` (0d5bfb73)
  reach the designed fallback too. The program logs `RESULT pass
  path=fallback api=7` (a12a86a4 serial.log line 1281). The cases fail at
  their first selection step, which waits 60 s for `[win32] load
  check=direct3d:requested module=ddraw.dll`.
- fx-d3dquery round 2 (9fefc6aa5, 2026-11-27) removed that record together
  with the QueryInterface handover. The provider-choice record that the
  next step waits for (`direct3d:wined3d-gl` or
  `direct3d:authored-fallback-gl-refused`, written by Wine's DirectDraw in
  `ddraw_ciuki_authored`) is not reached by a public authored root either:
  the root now opens the private provider lazily (`provider.c
  dd_provider_open`). `tests/suites/acc-d3dsav.json` was last changed on
  2026-11-24 (04c56bac7). The three D3D7 cases have therefore timed out
  at that step on every image since 9fefc6aa5. `docs/validation/fx-d3d89.md`
  (round 4) noted the same stale records in the H1 test. fx-triwin32
  (0b5b82e10) removed them from H1 but not from the acceptance suite. Its
  host replay (`tests/host/test_acceptance.py` `D3dsavSuiteTests`) fed the
  records that no longer exist, so it passed.

## Change

- `sdk/win32/ddraw/direct3d.c` `dd_direct3d_query`: `direct3d:requested`
  (module ddraw.dll), once per process, at the first successful
  `QueryInterface(IID_IDirect3D*)`. No allocation, no provider lookup, no
  change of the returned interface.
- `sdk/win32/ddraw/provider.c` `dd_provider_open`: the provider choice at the
  first open of a root's provider: `direct3d:wined3d-gl` (accepted),
  `direct3d:authored-fallback-gl-refused` (the provider's DDERR_UNSUPPORTED)
  or `direct3d:authored-fallback-no-provider` (no wineddraw.dll entry or a
  table of another version). A later open that decides differently
  (another root, or the same root on another display) is recorded again, at
  most 8 lines per process. Busy, lost and out-of-memory opens decide
  nothing and write nothing.
- `tests/suites/acc-d3dsav.json`: the `provider-choice` steps of the three
  D3D7 cases expect the record from `module=ddraw.dll`. The notes say where
  each record comes from.
- `apps/hwreport/log_schema.inc` regenerated (`scripts/gen_log_schema.py`):
  the code-literal lexicon gains `direct3d:requested` and
  `direct3d:wined3d-gl` (16430 to 16432 literals). The two fallback names
  are longer than the 32-byte word limit (`scrub.c` `n<=32`, generator
  `LEXICON_WORD`), so "Collect logs for CiukiOS" filters their `check=`
  value as it already would for Wine's own record of the same name. The
  serial log the acceptance runner reads is not filtered. In a tester log
  the fallback still shows as `direct3d:create-device-no-hal`.
- No change in opengl32, USER, GDI or the Wine platform patch.

## Verification

Commands, exit codes and logs are in the lane report
(`build/codex/d3dctx-report.md`). The new DirectDraw case
`tests/host/win32/ddraw/engine.c direct3d-records` replays d3dsav.c run7's
calls on the QEMU path (requested at QI, refused at EnumDevices, refused
again after SetCooperativeLevel, CreateDevice DDERR_OUTOFMEMORY), then the
accepted path, a choice that changes within a process, a missing provider
and a transient open failure. With the base DirectDraw sources it fails at
its first record check (`engine.c:3603`); with the change it passes. The
acceptance replay `test_a12a86a4_failure_reproduced_without_the_process_records`
replays the base records of run a12a86a4 and reproduces the QEMU failure:
`step direct3d-request: timeout after 60 s`.

Host gates passed on the changed tree: the d3dsav acceptance replay (11),
Direct3D 8/9 provider (9), d3dsav (every class; the H1 real-loader class
is skipped without the core builtin store), fx-hlreturn (66), Voodoo
Direct3D (26 checks), Mesa WGL (36 checks, including the Savage capability
window at 32 bpp), the log schema check and fx-testerlogs (27). DirectDraw
passes 43 of 44 tests. The failing
`test_native_adapter_on_production_user_seam` (`g5b_clipboard_test.h:85`,
RegisterClipboardFormatW case folding) fails the same way with the base
DirectDraw sources and test engine.
