# fx-cdx: common dialogs and controls

Research checked on 2026-11-23 before implementation. Host evidence only.

## Sources and implementation decision

- Microsoft's [Print Dialog Box](https://learn.microsoft.com/en-us/windows/win32/dlgbox/print-dialog-box)
  requires the installed device in WIN.INI `[Devices]`, with default-printer information returned by
  `PD_RETURNDEFAULT`. [Page Setup Dialog Box](https://learn.microsoft.com/en-us/windows/win32/dlgbox/page-setup-dialog-box)
  initializes from the current default printer and returns DEVMODE/DEVNAMES for the selected device.
- [EnumPrinters](https://learn.microsoft.com/en-us/windows/win32/printdocs/enumprinters) enumerates
  installed printers; the pinned [Wine 10.0 print dialog implementation](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/comdlg32/printdlg.c)
  fills its printer combo through EnumPrintersA/W (level 2) and selects the current GetDefaultPrinter.
  Its [printdlg tests](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/comdlg32/tests/printdlg.c)
  also inspect the WIN.INI printer entries. The pinned archive's corresponding source was inspected locally.
- Windows 98 Resource Kit, local read-only `build/rskt/wrkc11_1.htm`, "Printing Support in
  Windows 98": per-printer properties, shared installed-printer information and background spool processing.
  CiukiOS's native libprint and Win32 GDI already share `CP_ROOT/printers`, including fx-netprint ports.

Found in `sdk/win32/gdi32/printing.c`: every config load reads the shared record, but WIN.INI sync
is disabled after the first call in a process. Native Printers or a different process can change
that record afterwards. Decision: reconcile the legacy profile on every successful config load,
write only changed entries, remove only this driver's stale entries, and clear this driver's stale
default when the shared configuration has no default. Do not remove another driver's profile data.
No public ABI change is required.

## Recorded allowances audited

The exact matchers in `tests/host/win32/wine/test_w32a_controls.py` remain unchanged:

- Four assertions in `v6util.h`, lines 105, 110, 114, 121, per affected comctl32 unit:
  [CreateActCtxA](https://learn.microsoft.com/en-us/windows/win32/api/winbase/nf-winbase-createactctxa)
  is an XP API. Windows 98 does not provide comctl32 v6 activation contexts.
- `status.c` lines 660, 662, 664, 666, 668, 670, 672, 715, 717, 719, 721, 723, 725, 727:
  mirrored hit-test coordinates. Microsoft's [Window Features](https://learn.microsoft.com/en-us/windows/win32/winmsg/window-features)
  describes Arabic/Hebrew window mirroring; [SetLayout](https://learn.microsoft.com/en-us/windows/win32/api/wingdi/nf-wingdi-setlayout)
  describes mirrored DCs. This remains a recorded personality limitation, not newly proven Windows behavior.
- `propsheet.c:1296`, `editor.c:9228`, `txtsrv.c:846`: successes within Wine todo blocks.
  The pinned source expects respectively no theme texture without v6, missing RichEdit50 classes without
  msftedit, and Windows text width. These successes are the expected Windows answers, so changing USER/GDI
  to make them fail would introduce defects. The lead's round-6 decision retains them.

Historical round-5 deferrals (child z-order, WM_NCPAINT, AVI playback, captionless popups) were subsequently
implemented in round 6 or later integration work; their current status must follow fresh tests.

Historical-count clarification: the round-7 per-unit table has 19 comctl32 units with four
activation-context assertions each (76), plus the three todo successes, totaling 79. Its prose
separates 72 from propsheet's four; mirrored status assertions contributed zero in that run.
These are historical totals, not results of the current preflight-blocked gate.

## Implementation and verification

The regression in `tests/host/win32/gdi32/printing_test.c` fails on the original GDI implementation
at the stale PostScript `[Devices]` entry after native record replacement. With the fix it verifies
the newly named network printer/port/default, stale-key removal, unchanged-value write suppression,
empty enumeration and preservation of a foreign-driver default. The empty enumeration also returns
before arithmetic on a null output pointer. The complete functional printing fixture reaches both
its new fx-cdx PASS marker and its final G31 cleanup marker; LSAN then fails at shutdown.

| Command | Result |
| --- | --- |
| `nice -n 19 python3 scripts/win32/builtins.py` | Current core PEs built; qualified upper PEs were staged by hash from the directive's read-only integration output, with no audit differences. After the fix GDI32 was rebuilt at its existing base; manifest/export checks, nonoverlapping PE ranges and the no-FPU/SIMD audit pass. |
| `nice -n 19 python3 scripts/win32/wine_upper.py conformance-build build/win32/upper` | Fresh upstream programs built from the verified archive and canonical patches. |
| `nice -n 19 python3 -m unittest -v tests.host.win32.wine.test_w32a_controls` | Before and after: 7 helper checks pass, production-PE check skipped at SIGSYS before PE startup. All 31 units, including printdlg, unavailable. |
| `nice -n 19 python3 -m unittest tests.host.win32.user32.test_user32 tests.host.win32.dialogs.test_dialogs` | Before and after: 47 checks, 44 pass. USER desktop-thread layout and icon-parser checks fail at LSAN shutdown; dialogs syscolor scheme dump has the same LSAN error, independently confirmed. No new functional failure. |
| `nice -n 19 python3 -m unittest tests.host.win32.test_printing` | Before: 16 snapshot LSAN errors and the new stale-profile assertion failure. After: all 17 subprocesses stop at LSAN shutdown, with no functional assertion failure; line-buffered execution confirms the new regression and final cleanup PASS markers. |
| `nice -n 19 python3 -m unittest -v tests.host.win32.wine.test_installer_ui tests.host.win32.wine.test_filedlg` | Fixture import closure passes; three runtime checks blocked at the same pre-PE SIGSYS check. |
| `nice -n 19 python3 -m unittest -v tests.host.test_printing tests.host.desktop.test_printing tests.host.net.test_netprint.NetprintTests.test_cases` | 6 tests; 11 subprocess LSAN shutdown blocks (8 failures including six network subcases, 3 errors). Native Printers/Print/Page Setup functional PASS markers precede LSAN; no leak-check success claimed. |
| `git diff --check` | Pass. |

The sanitizer and PE confinement settings were unchanged. No public ABI/header, vendored source or
panic path changed. No QEMU or image build was run. The inventory rows remain partial: actual
full-provider Print Setup/Page Setup printer selection and runtime printing still need the lead's
permitted-host/guest evidence. Existing Windows 98 personality decisions were retained.

Full command transcripts, every allowance and a before/after table for all 31 units are in
`build/codex/cdx-report.md` (also `build/codex/fx-cdx-report.md`). Temporary Wine source and objects
were removed after verification; fresh test PEs and text evidence remain for the lead.
