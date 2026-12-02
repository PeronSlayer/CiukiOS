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
