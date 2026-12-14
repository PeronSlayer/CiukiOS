# DemoShield display DC compatibility

## Research and implementation decision

The original DemoShield player prepares its canvas with
`CreateDC("DISPLAY", NULL, NULL, NULL)`, then `CreateCompatibleBitmap` and
`CreateCompatibleDC`. Its `WinSupClass` procedure paints with
`BeginPaint`/`EndPaint`; the scene engine also uses `BitBlt` and
`StretchDIBits`. The timeline samples `WINMM!timeGetTime` and pumps
`PeekMessage(PM_REMOVE)` between updates. DS32 installs a thread keyboard
hook; it does not supply the GDI implementation.

[Microsoft CreateDC](https://learn.microsoft.com/en-us/windows/win32/api/wingdi/nf-wingdi-createdca)
defines DISPLAY with a NULL device as the primary display.
[CreateCompatibleBitmap](https://learn.microsoft.com/en-us/windows/win32/api/wingdi/nf-wingdi-createcompatiblebitmap)
requires its bitmap to use the reference device's format; a newly created
memory DC instead has a monochrome default bitmap.
[Wine 10.0 NtGdiOpenDCW](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/win32u/dc.c#L654)
opens the display driver independently of application window surfaces, and
[NtGdiCreateCompatibleBitmap](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/win32u/bitmap.c#L51)
distinguishes device DCs from memory DCs. These are implementation references,
not evidence that the proprietary player has run on Windows in this lane.
The owner's Windows 98 Resource Kit, chapter 24, `wrkc24_3.htm`, Table 24.2,
documents both indexed and direct-colour display modes. An 8-bit image does
not justify forcing the desktop into a 256-colour mode.

Repository comparison: `gdi32/objects.c` requires a valid `desktop` DIB in
`CreateDCA`. Only host fixtures call `w32_gdi_set_desktop`; production USER
uses borrowed window surfaces and `w32_gdi_display_dc`. Consequently the
player's DISPLAY call fails before its compatible canvas can be created.
The existing state test installed that DIB before calling CreateDC and
masked the failure.

Decision: when no explicit desktop DIB exists, use the same display DC as
`GetDC(NULL)` for CreateDC A/W. Preserve the explicit borrowed-surface path
used by host fixtures. Compatible bitmaps must still use display depth,
while compatible memory DCs keep their monochrome default. No window,
timer, language, palette notification or application-specific workaround
is warranted by this failure. This does not add access to the compositor's
screen pixels; screen capture remains a separate limitation.

## Other suspected causes

[PeekMessage](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-peekmessagea)
retrieves paint and timer messages when applicable;
[WM_PAINT](https://learn.microsoft.com/en-us/windows/win32/gdi/wm-paint)
is generated for an invalid window. USER already invalidates shown windows
and synthesizes these messages. `timeGetTime` already delegates to
`GetTickCount`, which reads the shared clock or the counter transport.
The imports alone do not prove any timer is installed.

[GetPrivateProfileString](https://learn.microsoft.com/en-us/windows/win32/api/winbase/nf-winbase-getprivateprofilestringa)
returns the caller's default when the key/file is absent. Windows does not
invent missing DemoShield language files: CreateFile reports absence, and
the player's own fallback decides which presentation to load. Static
analysis and the hardware trace show the player proceeds to create/show
its main presentation after its unsuccessful language-file probes.
No Italian language pack or INI values are fabricated by this fix.
[CreateFile OPEN_EXISTING](https://learn.microsoft.com/en-us/windows/win32/api/fileapi/nf-fileapi-createfilea)
reports `ERROR_FILE_NOT_FOUND` for an absent file;
[timeGetTime](https://learn.microsoft.com/en-us/windows/win32/api/timeapi/nf-timeapi-timegettime)
returns elapsed milliseconds without installing a callback timer.

## Integrated review corrections (fx-u13demoshield)

The shared helper originally returned a memory DC. Review confirmed that
its object type, selectable bitmap and 1x1 clipping leaked that placeholder
into display semantics. [SelectObject](https://learn.microsoft.com/en-us/windows/win32/api/wingdi/nf-wingdi-selectobject)
permits bitmap selection only in memory DCs;
[GetClipBox](https://learn.microsoft.com/en-us/windows/win32/api/wingdi/nf-wingdi-getclipbox)
reports visible bounds in logical coordinates. Wine's `NtGdiOpenDCW`
allocates a device DC and sets its visible rectangle to desktop dimensions.
Decision: use a device DC with separate logical screen bounds, retaining
the small backing target until composed-screen access is implemented.
Drawing is still bounded by the backing DIB; no screen-sized allocation is
needed. This applies to CreateDC A/W, the existing CreateIC aliases and
USER's GetDC(NULL) helper. It does not implement full information-context
drawing restrictions ([CreateIC](https://learn.microsoft.com/en-us/windows/win32/api/wingdi/nf-wingdi-createica)).

Depth alone cannot describe 16-bit compatible bitmaps. USER's existing
display inventory marks the current X1R5G5B5 mode; otherwise its 16-bit
surface is RGB565. Decision: a private USER-to-GDI format query carries
dimensions, depth and RGB masks together. Compatible bitmaps copy those
masks, including through a memory DC with a selected compatible bitmap.
Keep the public three-value display-capabilities query unchanged. The
Resource Kit table above distinguishes 15-bit and 16-bit color counts;
Microsoft's compatible-bitmap contract requires matching the actual format.

The H1 observation interval must not depend on repaint inactivity. Add an
optional elapsed-time default-action schedule to the adapter; DemoShield
uses it to send one Alt+F4 after eight seconds from adapter startup, with
the existing watchdog still bounding a hung player. Other installer cases
retain their idle-based schedule. Continuous presentations must neither
delay the close nor substitute for the scene-pixel and normal-exit checks.

Regression coverage now includes `OBJ_DC`, rejection of bitmap selection,
screen-sized clipping (intersection, exclusion, SaveDC/RestoreDC, point
visibility and RTL coordinates), CreateIC A/W, the USER screen-DC helper,
and the real USER GetDC(NULL) bridge. Separate RGB555/RGB565 cases use
intermediate green and inspect packed bytes, including compatible bitmaps
made from an already-selected bitmap and a subsequent display-mask switch.
Zero-size compatible bitmaps retain their 1x1 monochrome format. Existing
indexed DIB conversion/blit and allocation-failure coverage remains.

An authored native fake-clock test drives the adapter's timing predicate
with continuous activity through the watchdog interval, verifies a single
close at eight seconds, preserves idle scheduling for other callers, and
crosses the 32-bit clock wrap. The optional original-player H1 case retains
its scene/frame, successful DISPLAY, locale-fallback and normal-exit
assertions and also requires exactly one timed close. H1 execution and
LeakSanitizer remain outside-sandbox lead gates; the report supplies exact
commands and distinguishes them from native host results.

Sandbox verification: all 33 GDI cases, five USER behavior/layout cases,
three kernel32 checks, six authored fixture/TEB checks and three fullscreen/
desktop integration checks passed. The existing PE census assertions also
passed against the freshly built, hash-verified production DLL store, including
the new private format export. The unmodified store-building census stopped
in its unrelated i386 Open Watcom Win16 fixture under sandbox SIGSYS; its
full command, LeakSanitizer and the two skipped original-player H1 cases
remain explicit lead reruns. This is host/static API evidence, not proof
that the proprietary menu has rendered. Exact commands, failures and the
artifact-reuse boundary are in `build/codex/u13demoshield-report.md`.

## Validation boundary

The authored GDI regression exercises DISPLAY DC creation without an
installed desktop DIB, compatible canvas creation and exact DIB/blit
pixels, display formats, Unicode/device-name entry points and allocation
failure cleanup. It is an API regression, not proprietary runtime evidence.
The optional installer H1 case records original-player frames and API
arguments/results in an external private scratch directory. The lead must
run it outside the sandbox with the production DLLs of the integrated tree
before claiming the original menu is fixed. Exact commands and results are
in `build/codex/demoshield-report.md`.
