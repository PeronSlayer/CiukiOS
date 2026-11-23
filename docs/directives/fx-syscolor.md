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

## Lead decisions on round 1 (2026-11-22 20:15) — round 2, last

Round 1 committed (d94b29bb4) and merged (8c5c2ada1, clean).
1. No-desktop fallback table: use the published Windows 98 "Windows Standard" values (hot-track, both caption gradients,
   3D light 192), re-pin the affected dialog goldens after checking each changed frame by eye (only these colours may
   differ), list them in the report.
2. Caption metrics: the skin default keeps the Windows values (SM_CYCAPTION 21 ...). When the user customises the title
   bar size in Appearance, Win32 gets the customised size as Windows does (SM_CYCAPTION = size + border); revert the
   v3_test.c expectation accordingly and test both cases.
3. Dark scheme stand-in (High Contrast Black): accepted.
4. Close the Win16 gaps: WM_SETTINGCHANGE with a section string reaches Win16 programs (thunk the string as Windows 98's
   16-bit USER does), and Win16 USER exports SetSysColors and GetSysColorBrush (Win95/98 16-bit USER has both: find
   the ordinals) wired to the same source.
5. Wine comctl32/comdlg32 frames: build the PE side with the integration SDK
   (CIUKI_SDK=/home/peronslayer/Desktop/CiukiOS-wt-beta-img53L/build/tools/ciuki-sdk) or the wine build commands of
   docs/validation/fx-winerecord.md; frames of the open-file dialog and a comctl32 list/tree/tab dialog under the same
   four schemes, reviewed by eye. Do not re-record config/wine-upper.json unless the Wine DLL bytes change (if they do,
   follow the fx-winerecord procedure and say so).
6. classic.c `u32_band_dc` over the 4 KiB frame limit (also on HEAD): fix it (move the large buffer off the stack).
7. Rerun user32/gdi32/win16/desktop/appearance/dialog-frame suites and l10n; report.

## Lead decisions on round 2 (2026-11-22 21:50) — round 3, last

Round 2 committed (e5f7e10d8) and merged (3e52eafea, clean).
1. SM_CYCAPTION = caption-button height + 1 for every scheme: confirmed.
2. Key the customised caption height on the title size actually differing from the skin's (a colour-only appearance
   keeps 21).
3. SM_CYMENU +1 and system metrics 51-53: fix them now against Wine sysparams.c and Windows' documented values, with
   tests (re-pin only frames whose menus really move, reviewed by eye).
4. Pin the Wine dialog frames by hash as the other goldens (after review).
5. The list box's partly visible last item drawing over the inner border: fix it (clip to the client area as Windows).
6. Clean the worktree's build/ of the Wine/core DLL builds and Open Watcom tools you added, once the suites pass.
7. Rerun user32/dialogs/gdi32/Win16/desktop appearance/v3/Wine frames; report.

## Lead decisions on round 3 (2026-11-22 22:40) — round 4 (small)

Round 3 committed (merge into the integration after the running canonical build). Decision 1 (title size + frame
border as the key): confirmed. Decision 3 (client area 1 px lower under a 19 px menu bar): accepted, as Windows/Wine.
1. SM_CYSIZE (metric 31): the caption height as Windows/Wine; re-pin the status-bar frames after review.
2. GetMenuBarInfo: report the bar including the 1 px line, as Wine.
3. Rebuild the core and Wine DLL set the Wine frames test needs (builtins.py, wine_upper.py cached-build; restore
   config/wine-upper.json if only core hashes change), rerun it, then delete the builds again.
4. Rerun user32/dialogs/Win16/Wine frames; report.

## Lead decision on round 4 (2026-11-22 23:20) — round 5 (one item)

GetMenuBarInfo: follow Windows as Wine's conformance test records it (item rectangle = the first item's top and
bottom, without the top line; the full-bar case for idItem 0 as that test expects), even where Wine itself still fails
the check. Update the tests; rerun user32 and dialogs; report.
