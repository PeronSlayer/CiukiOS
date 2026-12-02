# Win32 self-test corrections (fx-stwin32)

## Sources and implementation decisions

- [Microsoft CreateCompatibleDC](https://learn.microsoft.com/en-us/windows/win32/api/wingdi/nf-wingdi-createcompatibledc),
  [CreateDIBitmap](https://learn.microsoft.com/en-us/windows/win32/api/wingdi/nf-wingdi-createdibitmap) and
  [LoadImage](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-loadimagea): a fresh memory DC
  selects a monochrome bitmap; a DDB takes its reference DC's depth. USER's ordinary bitmap loader must use
  the screen DC. Keep LR_CREATEDIBSECTION and explicit monochrome handling separate.
- [Wine 10.0 EDIT](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/user32/edit.c), EDIT_WM_Char:
  classic EDIT ignores SOH (Ctrl+A), and handles Ctrl+C/X/V/Z. Ciuki's added Select All branch changes the
  selection anchor, so the existing Shift+Home collapses it and Copy publishes nothing. Restore the classic
  behavior; retain the exact clipboard witness and exercise its entire key sequence through production USER.
  [Microsoft clipboard formats](https://learn.microsoft.com/en-us/windows/win32/dataxchg/clipboard-formats)
  documents text synthesis, which is already performed by the shared store. The observed empty clipboard
  is upstream of conversion, not an OpenClipboard refusal.
- [Microsoft IsDialogMessage](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-isdialogmessagea)
  performs dialog keyboard translation/dispatch. Menu and Quit witnesses must observe the actual menu/dialog
  operations, rather than assume the focused child is the frame or that every confirmation is a new top-level.
  [Wine 10.0 MDI](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/user32/mdi.c) sends SC_KEYMENU with
  VK_SPACE from an MDI child's Alt+Hyphen; the fixture now observes WM_INITMENUPOPUP's system-menu flag on
  the actual owner. The named `minus` key uses keypad minus (scan 74, '-' on both supported layouts), since
  the old US scan 12 produces an apostrophe in Italian. The frame menu can open from a child's command;
  observing only the frame's SC_KEYMENU missed it.
- [Microsoft dialog keyboard interface](https://learn.microsoft.com/en-us/windows/win32/dlgbox/dlgbox-programming-considerations)
  sends IDOK/default-button on Enter. The Half-Life trial has a localised Quit mnemonic; the driver previously
  assumed Q. The launcher dialog's IDOK is Quit (see the existing executable-resource analysis in
  [fx-hlacc3](fx-hlacc3.md)). Address the shown launcher and use Enter, then confirm the newly opened dialog.
  Keep the existing timeout, process-exit requirement and failing cleanup fallback.
- Windows 98 Resource Kit, local read-only `build/rskt/wrkc27_2.htm`, Hardware Resources, and
  `wrkc27_3.htm`, Checking for Resource Conflicts: Conflicts/Sharing distinguishes ISA conflicts and shared PCI
  resources. Duplicate logical views of the same controller lease are not independently contending hardware.
  Unknown-size BARs cannot establish an overlapping interval. Preserve actual known-range and DMA conflicts.
- The launch boundary is the actual program argument parser: WordPad needs the same private print-root option
  as the other print witnesses; NetSurf's private profile option must be accepted in the native build as well
  as the host build. [NetSurf's upstream framebuffer frontend](https://github.com/netsurf-browser/netsurf/blob/master/frontends/framebuffer/gui.c)
  owns the remaining CLI options; consume the port's private options before handing it argv.
  DOS Box must permit the authored properties-only PIF witness without its waited-exec mode. Resource Kit
  `wrkc25_3.htm`, Changing PIF Files, describes editing an application's PIF through Properties separately
  from running it. The exception requires both private areatest mode and Properties; shell/parameter prompts
  and ordinary PIF execution still require the existing waited launch.
- The console presenter is owned by the desktop but represents console processes. Publish its represented
  process identity in window enumeration; do not identify an unrelated desktop window as the launched console.
  [Microsoft console creation](https://learn.microsoft.com/en-us/windows/console/creation-of-a-console)
  describes the new console window and input/output buffers associated with a console process. This change
  concerns CiukiOS's private enumeration, not the Win32 HWND owner or any NTVDM behavior.
  A raw fault witness must paint before the driver can observe it as ready; keep its actual UD2 and crash checks.

Hardware closure and all sandbox-excluded reruns are recorded in `build/codex/stwin32-report.md`.
