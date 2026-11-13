# fx-q3lease: CDS carrier admission

Research and implementation started 2026-11-13 (local date checked with
`date --iso-8601=seconds`). Host evidence only; hardware validation belongs
to the lead.

## Sources and decision

- [Microsoft ChangeDisplaySettingsA](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-changedisplaysettingsa):
  CDS_FULLSCREEN requests a temporary mode; CDS_TEST validates without
  changing it; a null mode with zero flags restores the default. Use modes
  reported by EnumDisplaySettings. Colour bits describe the display, not Z.
- [Microsoft Extended Window Styles](https://learn.microsoft.com/en-us/windows/win32/winmsg/extended-window-styles):
  WS_EX_TOOLWINDOW excludes a window from the taskbar. It does not require
  adding a caption to a captionless popup.
- [id Software, win_glimp.c](https://github.com/id-Software/Quake-III-Arena/blob/master/code/win32/win_glimp.c):
  GLW_SetMode tries CDS_FULLSCREEN before creating its fullscreen drawable,
  then tries enumerated alternatives and restores on failure.
- [S3 Savage4 Registers, RE046-B, April 1999](https://vgamuseum.info/images/doc/s3/savage4_registers.pdf),
  section 10, printed pp. 203–204: MM485D8 bit 31 selects 16/24-bit Z
  independently of MM485DC's destination pixel format (DPF).
  Preserve RGB565 colour with a separately qualified D24S8 attachment.
- [Mesa Savage driver, savage_xmesa.c](https://chromium.googlesource.com/chromium/deps/mesa/+/3a0db227ffe90888ad760c61a63226988c974e00/src/mesa/drivers/dri/savage/savage_xmesa.c):
  colour (`cpp`) and depth (`zpp`) are distinct storage properties. Its GLX
  screen defaults choose D16 for 16-bit colour; that default is not a hardware
  prohibition on independently specified colour and Z formats.
- Windows 98 Resource Kit, local read-only `build/rskt/wrkc24_3.htm`,
  “Configuring Display Resolution and Colors”: supported drivers can change
  resolution and colour depth dynamically. The media remains private.

Repository comparison: `u32_style()` in `sdk/win32/user32/desktop.c` emits
`DESK_V3_POPUP | DESK_V3_NOTASK | DESK_V3_FRAME_EXACT` for the captionless
WS_POPUP/WS_EX_TOOLWINDOW window created by ChangeDisplaySettings. The
desktop's `lease_request()` previously admitted only the older
`DESK_V3_TOOL` representation for action 2. That local style check returns
EINVAL before `d->v3_lease()` calls the driver. In the supplied private
hardware evidence focus equals requester, all busy gates are clear and
there is no holder. Both 16 bpp and action 2 pass protocol validation.
The hardware log was read in place; no private log is included here.

Decision: admit both encodings of an unowned tool carrier. Keep the owner,
focus, busy, PID, tuple and one-handoff checks. Preserve the advertised mode
list, renderer qualification and independent colour/depth selection.

The new mixed-format packet test also exposed a separate renderer refusal:
`savage3d.c:validate()` explicitly requires D16 whenever the target is
RGB565. This is unrelated to the CDS EINVAL but prevents the advertised
RGB565/D24S8 pair from using hardware (AUTO can silently use scalar drawing).
The S3 registers cited above select destination colour and Z depth
independently; the existing `draw_state()` already programs both fields
independently. Remove that D16-only condition while retaining the independent
RGB565 and D24S8 qualification checks, resource typing and extent checks.
Prove the pair with a hardware-required context, including clear, draw and
canonical 32-bit colour readback (GPU RGB565 storage remains packed).

## Verification and hardware follow-up

Host results (all tests sequential under `nice -n 19`):

- `python3 -B -m unittest tests.host.desktop.test_v3.DesktopV3Tests.test_production_presenter_adapter`:
  the new replay fails with EINVAL on the original carrier check and passes
  with the fix, including first frame/restoration and invalid style/owner/focus.
- `python3 -B tests/host/test_render3d.py`: 33/34 pass before the pairing
  fix; the new mixed-format case exposes the D16-only restriction. A corrected
  hardware-required fixture independently fails on the original pairing rule.
- Final renderer rerun: `python3 -B tests/host/test_render3d.py` with
  `RenderTests.test_q3_savage RenderTests.test_backend RenderTests.test_optional_formats
  RenderTests.test_scanout RenderTests.test_owner RenderTests.test_service
  RenderTests.test_target_objects`: all seven pass. Includes GPU RGB565/D24S8
  clear/draw/readback/stencil, both qualification refusals before writes,
  production CDS/owner transactions, and 15 i686 objects / 127 unique external
  definitions with stack and no-FP/SIMD checks. The full 34 tests were not
  repeated after this focused fix.
- `python3 -B -m unittest tests.host.win32.user32.test_user32`: four tests
  pass, including USER, WGL, PE layout and PE census. All 21 enumerated modes
  pass test/entry/restoration. The icon parser's functional checks pass,
  then LeakSanitizer fails because sandbox thread inspection is unavailable.
  Its leak detection was left enabled, as the repository runner specifies.
- `python3 -B tests/host/test_presenter_display.py`: all nine pass.
- `git diff --check`: passes. No ABI/public SDK header or vendored code changed.

Exact command prefixes, durations, logs and the remaining LeakSanitizer
retry are recorded in `build/codex/fx-q3lease-report.md`.

The lead must verify CDS-ready at
640x480x16, a successful lease grant and first rendered frame, menu entry,
GPU RGB565/D24S8 drawing, Alt-Tab/restoration and exit on the Savage hardware.
Host tests cannot prove
physical mode programming or Quake III reaching its menu.
