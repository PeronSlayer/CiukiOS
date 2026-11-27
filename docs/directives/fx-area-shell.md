# fx-area-shell — total review of the desktop and shell; perfect (owner 2026-11-19 12:55, area 1 of fx-areas)

Owner: "DO A TOTAL REVIEW OF THE DESKTOP AND SHELL, APPLY THE CORRECT ICONS, CLEAN UP WHAT IS NOT NEEDED, IT MUST BE
PERFECT". Part of docs/directives/fx-areas.md (read it). Icons and Start-menu structure are owned by fx-iconaudit
(running in parallel); desktop acceleration by fx-deskaccel. This lane owns everything else of the shell.

Scope, every item used as a Windows 98 user uses it, with real data, at 1024x768 and 800x600, EN and IT, both themes:
desktop (icons, arrangement, selection, rename, drag and drop, context menus, Properties, wallpaper, Active Desktop
equivalents), taskbar (buttons, grouping, context menus, Show Desktop, Quick Launch), tray (clock, volume, network,
battery, language, notifications), Start menu behaviour (keyboard, drag to reorder, Recent Documents, Run, Find,
Help, Log Off, Shut Down), Explorer/Files (views, sorting, details columns, address bar, folder tree, copy/move/
delete with progress and conflicts, Recycle Bin, Properties, Open With, file types, thumbnails, shortcuts .lnk/.pif,
Send To, network neighbourhood), common dialogs (Open/Save/Browse/Print/Font/Color), window management (move,
resize, minimise/maximise/restore, Alt+Tab, Alt+F4, snapping if designed, cascading), keyboard shortcuts (Win key,
Win+E/R/D/M, F2, F5, Ctrl+C/V/X/Z, Del, Shift+Del), notifications and error dialogs.
Clean-up: remove every leftover that a user should not see (test/demo/developer entries outside the Developer
folder, placeholder strings, raw identifiers, debug text, English-only strings in the Italian UI, duplicated
functions, inconsistent spacing/fonts/colours with docs/design/ciukios-design-language.md).
Deliver: a per-feature table before/after in docs/validation/fx-area-shell.md, real-data frame goldens (viewed one by
one), fixes for everything, the self-test checks for fx-area-selftest; report build/codex/fx-area-shell-report.md.
