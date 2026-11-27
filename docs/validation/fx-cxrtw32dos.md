# Runtime checks for DOS, keyboard and window inventory rows

Directive: `docs/directives/fx-cxrtw32dos.md`. Host implementation evidence only;
runtime qualification belongs to the lead and must name the tested image hash.

Research and implementation decisions (2026-11-23):

- Windows 98 Resource Kit, Appendix G, `wrkappg_1.htm`, `wrkappg_2.htm`
  and `wrkappg_4.htm`, read from the owner's read-only extraction:
  Alt+Esc changes the active window; Alt+Space opens its window menu;
  Alt+F4 closes it; Ctrl+Tab and Ctrl+Shift+Tab change property pages.
  Test the resulting state or data, rather than counting injected keys.
- Microsoft [Window Features](https://learn.microsoft.com/en-us/windows/win32/winmsg/window-features)
  and [WM_SYSCOMMAND](https://learn.microsoft.com/en-us/windows/win32/menurc/wm-syscommand):
  minimise, maximise, restore, move and size are distinct operations.
  Extend the existing `ui` kind with observations of the desktop's actual
  window state and rectangle, and require a process exit for cooperative close.
- Microsoft [Using the clipboard](https://learn.microsoft.com/en-us/windows/win32/dataxchg/using-the-clipboard):
  several formats and delayed rendering belong to the shared clipboard.
  A text-only check cannot prove all formats, and overwriting an owner's
  delayed or owner-display clipboard cannot be undone by saving only text.
- Resource Kit Ch. 25, `wrkc25_5.htm`, describes Windows 98 DOS applications
  as independent virtual machines and distinguishes exclusive MS-DOS mode.
  Do not replace that distinction with NTVDM assumptions, change memory
  limits, or restart the installed trial machine in this test.
- [LIM EMS 4.0](https://www.phatcode.net/res/218/files/limems40.txt),
  [XMS 3.0](https://www.phatcode.net/res/219/files/xms30.txt) and
  [DPMI 0.9](https://github.com/OpenRakis/Spice86/wiki/DPMI-0.9-Specs)
  define allocation, mapping and release. An authored COM fixture can
  exercise small allocations without changing memory limits or user files;
  its E9h record uses the existing guest-record log transport.
- AREATEST INPUT is deliberately keys-only (`apps/desktop/areatest_desk.c`).
  Pointer dragging, hit targets, tooltip hovers and trusted Ctrl+Alt+Del
  cannot be proved with file-copy shortcuts or synthetic untrusted keys.
  Such rows retain explicit gaps, never a PASS from an unrelated launch.

The completed check list, exact host commands and results are recorded in
`build/codex/cxrtw32dos-report.md`.

Implementation: 13 checks cover 13 previously unchecked target rows; the
other 35 placeholders have concrete fixture/input/safety reasons. Manifest
validation passes with 351 rows, 185 checks and zero problems after
reconciling six pre-existing duplicate XF inventory rows. The seven-test
Win32 fixture suite, production desktop launcher/AREATEST replay, Files
Properties suite, opcode/command uniqueness and target syntax checks pass.
The area, runner and ABI aggregate gates are blocked by LeakSanitizer's
ptrace restriction in the implementer sandbox; leak detection was retained.
The ABI oracle reaches PASS for 4898 contract checks before that failure.
No runtime or image qualification is claimed.
