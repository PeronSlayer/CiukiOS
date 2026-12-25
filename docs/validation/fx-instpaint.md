# fx-instpaint: installer painting

Directive: `docs/directives/fx-instpaint.md` (in git history). Research and implementation started
2026-11-13. Host evidence only; the lead owns image and hardware validation.

## Sources and decision

- [Microsoft, Clipping Regions](https://learn.microsoft.com/en-us/windows/win32/gdi/clipping-regions):
  a BeginPaint DC clips drawing to the update region. Drawing outside that clip
  cannot require a desktop repaint.
- [Microsoft, Invalidating the Client Area](https://learn.microsoft.com/en-us/windows/win32/gdi/invalidating-the-client-area):
  invalidation accumulates until painting; UpdateWindow remains synchronous.
- [Microsoft, EndPaint](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-endpaint):
  EndPaint releases the acquired DC. Keep USER's existing release/publication rules.
- Wine **10.0**, [dlls/win32u/dibdrv/graphics.c, brush_rect](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/win32u/dibdrv/graphics.c):
  intersect the drawing rectangle with the clip before dispatching brush rectangles.
- Wine **10.0**, [dlls/win32u/dibdrv/primitives.c](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/win32u/dibdrv/primitives.c):
  format-specific solid rectangle loops operate on clipped rows, avoiding repeated
  brush/color work per pixel. Follow that sequence in the existing original GDI;
  no source is vendored.
- Cross-check: Linux **v6.12**, [drivers/video/fbdev/core/sysfillrect.c, sys_fillrect](https://github.com/torvalds/linux/blob/v6.12/drivers/video/fbdev/core/sysfillrect.c):
  resolve the fill pattern once, then traverse rows using the framebuffer pitch.
  Its packed-pixel boundary handling also preserves bits outside the fill. No
  Linux code is copied into GDI.
- Windows 98 Resource Kit, chapter 28, **Core System Components**, local
  read-only `build/rskt/wrkc28_8.htm` in the lead checkout, lines 12–89:
  USER manages windows, GDI owns drawing, and display drivers provide accelerated
  primitives. This change stays in GDI's RAM surfaces; the desktop retains its
  existing accelerated display path.

Repository comparison: `gdi_fill` traverses the requested surface rectangle,
repeating brush lookup, point clipping and color conversion for every pixel.
`gdi_damage` publishes requested bounds clipped only to the surface, even when
application/visible/shape regions restrict drawing to a tiny part of it.
USER fills through PatBlt, so the solid PATCOPY route must share the fill fix.

Decision: intersect drawing damage with all three DC regions without allocation;
traverse clipped solid rectangles and encode their color once. Preserve drawing
bounds accumulation and full-surface palette repaint semantics, generic raster
operations, USER message ordering, DC lifetime and desktop presentation pacing.

## Evidence and verification

The new regression fails against unchanged GDI in two independent checks:
damage reaches outside the effective clip, and a 48×32 fill with only 91 visible
pixels performs 1,536 point tests and 91 color conversions. The fixed fill
publishes only those 91 pixels in six disjoint rectangles, with no point tests
and one color conversion. Both checks cover FillRect, solid PatBlt and DC_BRUSH,
1/4/8/16/24/32-bit surfaces, top-down/bottom-up rows, odd pitches, empty clips,
application/visible/shape intersection, and allocation refusal. Additional checks
cover clipped BitBlt, unchanged drawing bounds and whole-surface palette updates.
There are no new screenshot or timing pass/fail thresholds.

Host diagnostic (ASan/UBSan, 100 solid PATCOPY fills of a 640×480 RAM surface):
unchanged code averaged 126.554 ms/fill, or 5.353 ms with a 10×10 clip;
the fixed code averaged 0.447 ms/fill, or 0.001555 ms with that clip.
These are host measurements, not hardware installer latency predictions.

| Final check | Result |
| --- | --- |
| `nice -n 19 python3 -B -m unittest tests.host.win32.test_gdi32` | 24 pass, ASan/UBSan |
| `nice -n 19 python3 -B -m unittest tests.host.win32.dialogs.test_dialogs` | 36 pass, ASan/UBSan |
| `nice -n 19 python3 -B -m unittest tests.host.win32.user32.test_user32` | 4 pass; unchanged standalone icon parser fails at LeakSanitizer's host restriction after its functional PASS output |
| `nice -n 19 python3 -B -m unittest -v tests.host.win32.wine.test_w32a_controls` | 7 metadata checks pass; runtime method skipped because upstream PE programs are absent; **0/31 runtime units verified** |
| Fresh i386 adapter with the repository H1 confinement preflight | SIGSYS (-31) before main; PE execution unavailable on this host |

The USER runtime and GL fixtures both complete, with a maximum accumulated
transport history of 2,307 records. Their capture array grows from 2,048 to 4,096
records because clipped updates produce multiple disjoint damage rectangles;
this array retains many scenarios, not pending messages. No production channel
limit or test assertion is removed. Existing sanitizer settings are retained.

The final report at `build/codex/fx-instpaint-report.md` records private-log line
references, exact commands/results and hardware checks. No private log is copied
into tracked files. The strict 31-unit runtime gate and the leak-enabled icon
parser must pass on a permitted, prepared host before integration. No QEMU or
image build is part of this task. No public SDK/kernel ABI header changes and
no vendored code are involved.
