# fx-syscolor — Win32 and Win16 programs follow the active CiukiOS appearance scheme (2026-11-22 18:20)

Model claude-opus-5-5, effort high. Worktree ~/Desktop/CiukiDEV/CiukiOS-wt-syscolor (branch wt/syscolor, integration head).
No commits, no git commands that change the index or history, no QEMU, no image builds (the lead runs them).

## Problem

The desktop and native programs draw with the CiukiOS design language (Ciuki Blue and the other schemes of
apps/desktop/theme.c, classic_schemes_data.h, Display Properties > Appearance), but Win32 programs still get the
standard Windows colours from GetSysColor/GetSysColorBrush (sdk/win32/user32: classic.c, childframe.c, propsheet.c and
the pinned Wine comctl32/comdlg32/shell32 that call them), so their title bars, menus, buttons, selection and 3D
borders do not match the desktop. Owner decision 2026-11-15: own visual design (Ciuki Blue), Windows 98 only for
behaviour; total UI polish before the beta.

## Work

1. Research how Windows 98 delivers the scheme to programs (the 29+ COLOR_* indices including COLOR_GRADIENTACTIVECAPTION
   / GRADIENTINACTIVECAPTION / HOTLIGHT, system metrics of the scheme: caption/menu/scrollbar sizes and fonts through
   SystemParametersInfo SPI_GETNONCLIENTMETRICS / SPI_GETICONTITLELOGFONT, WM_SYSCOLORCHANGE / WM_SETTINGCHANGE broadcast
   when the user changes the scheme, HKCU\Control Panel\Colors and Desktop\WindowMetrics) and how Wine implements it
   (user32 sysparams.c). Record links in docs/validation/fx-syscolor.md.
2. Map every CiukiOS scheme (all themes, light and dark, high-contrast included) to the full COLOR_* table and the
   non-client metrics/fonts, from one source shared with the desktop (no second copy of the colours). Win32 GetSysColor,
   GetSysColorBrush (stock brushes that stay valid), SetSysColors, GetSystemMetrics and SPI_GET* return the active
   scheme; a scheme change at run time broadcasts WM_SYSCOLORCHANGE and WM_SETTINGCHANGE to every top-level window of
   Win32 programs and Win16 programs (the Win16 USER thunk) so open programs repaint, as Windows does. The registry keys
   reflect the active scheme.
3. Check that the Win32 non-client drawing (captions with gradient, menus, scroll bars, buttons, 3D edges, common
   controls, common dialogs, property sheets) uses these values everywhere and matches the native look of the same
   scheme. Golden frames for a representative set (Notepad-class window, a dialog with every common control, a
   property sheet, an open-file dialog) in at least Ciuki Blue, one dark scheme and high contrast, reviewed by eye.
4. Host suites: win32 user32/comctl32/comdlg32/gdi, win16 user, desktop theme, l10n, native-layout classification of
   new files. Report build/codex/fx-syscolor-report.md.
