# fx-area-shell — desktop and shell review (area 1 of fx-areas)

- **Date:** 2026-11-19 (checked with `date` before writing).
- **Tree:** worktree `wt/areashell`, base `5daef784a`; host evidence only (no QEMU, no image build in this lane).
- **Directive:** `docs/directives/fx-area-shell.md` (in git history) within `docs/directives/fx-areas.md`. Icons and the Start-menu
  structure belong to fx-iconaudit and acceleration to fx-deskaccel; neither was touched here.
- **Statuses:** the inventory rows stay **done (host)** (or missing/partial where they were); done (runtime) is set by
  the lead from the fx-area-selftest evidence.

## Method

1. Rendered the shell's real screens with the production renderer (`tests/host/desktop/compositor_capture.c`, shipped
   Tango store and approved portrait, `-DCAPTURE_ICONS`) at 1024x768 and 800x600, English and Italian (compiled
   catalogs), plus the Files/Explorer, Recycle Bin, Find, Properties, About and shell-dialog frames of the existing
   host suites, both themes (Ciuki Blue, Windows Standard/Platinum, High Contrast where the suite has it). Every frame
   was viewed; every re-pinned frame was also compared pixel by pixel with base `5daef784a`'s own output of the same
   harness, and the changed boxes were viewed (only the regions named below changed).
2. Swept the shell catalogs and sources for the clean-up classes of the directive: developer wording, placeholder
   glyphs, English left in the Italian UI, inconsistent menu text.
3. Compared with Windows 98 (Resource Kit App. G "Shortcuts for Objects, Folders, and Windows Explorer",
   `build/rskt/wrkappg_1.htm`: F2 Rename, Ctrl+Z Undo, Shift+F10 pop-up menu) and Microsoft's API documentation:
   - About Menus, <https://learn.microsoft.com/en-us/windows/win32/menurc/about-menus>: "The shortcut text appears to
     the right of the menu item name, after a backslash and tab character (\t)" (example `&Close\tAlt+F4`).
   - About Dialog Boxes, <https://learn.microsoft.com/en-us/windows/win32/dlgbox/about-dialog-boxes>: modal dialogs
     use WS_POPUP, WS_SYSMENU, WS_CAPTION, DS_MODALFRAME; in a dialog's window menu "the system automatically disables
     all items in the menu except Move and Close".
   - Window Styles, <https://learn.microsoft.com/en-us/windows/win32/winmsg/window-styles>: WS_MINIMIZEBOX "The window
     has a minimize button" (a style dialog templates do not carry).
   - GetTimeFormatEx, <https://learn.microsoft.com/en-us/windows/desktop/api/datetimeapi/nf-datetimeapi-gettimeformatex>:
     TIME_NOSECONDS "Do not use seconds"; "the function removes the separators following the minutes and/or seconds
     members" — the form Explorer's Details view uses.

## Defects found and fixed (whole class each)

| # | Class | Before | After | Where |
| --- | --- | --- | --- | --- |
| 1 | Menu shortcut text | three shell menu items padded the shortcut with spaces ("&Close    Alt+F4", "&Full screen    Alt+Enter", "Undo    Ctrl+Z", "Rena&me    F2"); no column | the shell menu draws text after `\t` in a shortcut column (layout and paint, all states); labels use `\t` | `apps/desktop/shell.c` `menu_shortcut`, `layout`, `draw_menu` |
| 2 | Desktop background menu (DT-6) | lower-case "Arrange icons", "Line up"; New between Refresh and Paste; no separators; Show Desktop Icons at top level | Windows 98 order and groups; title case; "Undo Copy/Move/Delete/Rename" from the shared Undo log (same verbs as Files); Show Desktop Icons in Arrange Icons | `shell.c` SH_MENU_DESKTOP/SH_MENU_ARRANGE; `folder.c/.h` undo_verb |
| 3 | Shell dialog boxes | Run, Shut Down, About, message boxes, Not Responding, shortcut properties and wizard, game data, shutdown progress had a Minimise button and could be minimised (caption button, taskbar click, window menu, Minimize All) | Close only; never minimised; Minimize greyed in their window menu | `compositor.c` `desk_dialog_window`, `title_box`, `frame_style`; `client.c` `desk_minimize`, `desk_minimizable`; `shell.c` SH_MENU_TASK |
| 4 | Placeholder glyphs | Run's history button showed the letter "v"; the taskbar pager drew "^"/"v" as text | drawn arrows (`du_triangle`) | `shell.c` |
| 5 | Developer wording in user text | "Wallpaper/Media/Shell/Settings/Profile settings/AutoPlay/Shell metadata worker unavailable", "launch channel", "call 73" (power), "Close failed (errno %d)", "Windows program (PID %u)", "session broker", Files "Cannot start the (file/disk) worker" | what failed for the user ("The wallpaper cannot be shown", "Your settings cannot be saved", ...), what to do (power button), strerror text; the shutdown list names a windowless Win32 program by its kernel module name (Windows 98 Close Program does the same), else "Windows program" | `desktop.c`, `client.c`, `shell.c`, `customize_runtime.inc`, `storage_reads.inc`, `win32_storage.inc`, `apps/files/*` |
| 6 | Details times | Details "Modified", Recycle Bin "Date Deleted" and the Web view panel showed seconds ("10/11/26 06:29:40") | short date and time without seconds from the user's Regional Settings picture (seconds field and its separator removed, TIME_NOSECONDS); Properties keep seconds | `apps/files/app.c` `list_time_text` |
| 7 | Italian clipping and English in the Italian UI | volume popup "Disattiva au"; "No audio" + an unmarked English "device"; Font dialog script "Thai" | popup width from its label; one translated text; "Tailandese" | `shell.c`, `apps/libdeskui/po/it.po` |
| 8 | Text consistency | File Types column header "Extension:" (colon); Windows Installer refusal without a full stop | "Extension"; full stop | `folder_options.inc`, `client.c` |
| 9 | Host harness break (pre-existing at `5daef784a`) | since fx-aboutui, desktop.c calls `ciuki_devices` with no prototype on the host (the kernel's `<ciuki/devices.h>` shadows the SDK's): `test_desktop.test_shell_launcher`, `AppCaseReplayTests` and `test_memory_footprint` did not compile | host prototype plus a weak ENODEV definition in desktop.c (`#ifndef __i386__`); harness stub removed | `desktop.c`, `shell_launch_test.c` |

## Per-row table (sections 4–12 of the inventory)

"Not individually re-audited" means the row was not walked step by step in this pass; its host suite is green on
this tree and its screens, where the frames above show them, were viewed.

| ID | Feature | Status (inventory) | Before (this pass) | After | Host evidence on this tree |
| --- | --- | --- | --- | --- | --- |
| WM-1 | Create, show and hide windows; focus and activation follow a click;... | done (host) | not individually re-audited in this pass | unchanged | window_model (5 presenters), taskbar, occlusion, owned_dialogs, desktop |
| WM-2 | Z-order, with stale pixels repainted correctly on every change | done (host) | not individually re-audited in this pass | unchanged | window_model (5 presenters), taskbar, occlusion, owned_dialogs, desktop |
| WM-3 | Always-on-top (topmost) windows | done (host) | not individually re-audited in this pass | unchanged | window_model (5 presenters), taskbar, occlusion, owned_dialogs, desktop |
| WM-4 | Modal dialogs block their owner; owned windows stay above their owner | done (host) | not individually re-audited in this pass | unchanged | window_model (5 presenters), taskbar, occlusion, owned_dialogs, desktop |
| WM-5 | New windows cascade from the previous one | done (host) | not individually re-audited in this pass | unchanged | window_model (5 presenters), taskbar, occlusion, owned_dialogs, desktop |
| WM-6 | Move by dragging the caption, with full window contents ("Show wind... | done (host) | not individually re-audited in this pass | unchanged | window_model (5 presenters), taskbar, occlusion, owned_dialogs, desktop |
| WM-7 | Resize from eight borders and corners with resize cursors, honourin... | done (host) | not individually re-audited in this pass | unchanged | window_model (5 presenters), taskbar, occlusion, owned_dialogs, desktop |
| WM-8 | Maximise and restore (button and caption double-click) filling the ... | done (host) | not individually re-audited in this pass | unchanged | window_model (5 presenters), taskbar, occlusion, owned_dialogs, desktop |
| WM-9 | Minimise to the taskbar; click the button to restore; click the act... | done (host) | Run, Shut Down, About, message boxes, Not Responding, shortcut properties and wizard had a Minimise button; a taskbar click or Minimize All minimised them | Close only; never minimised; Minimize greyed in their window menu (MS About Dialog Boxes); programs unchanged | window_model (5 presenters), taskbar, occlusion, owned_dialogs, desktop |
| WM-10 | Close button with a cooperative close (WM_CLOSE) | done (host) | not individually re-audited in this pass | unchanged | window_model (5 presenters), taskbar, occlusion, owned_dialogs, desktop |
| WM-11 | Window menu (Alt+Space or a caption icon click): Restore, Move, Siz... | done (host) | "Close    Alt+F4", "Full screen    Alt+Enter" padded with spaces, shortcut not in a column | shortcut column from "\t" (MS About Menus); window-menu frames re-pinned | window_model (5 presenters), taskbar, occlusion, owned_dialogs, desktop |
| WM-12 | Taskbar context menu: Cascade Windows, Tile Windows Horizontally, T... | done (host) | not individually re-audited in this pass | unchanged | window_model (5 presenters), taskbar, occlusion, owned_dialogs, desktop |
| WM-13 | Show Desktop (Quick Launch button, Win+D) / minimise all | done (host) | not individually re-audited in this pass | unchanged | window_model (5 presenters), taskbar, occlusion, owned_dialogs, desktop |
| WM-14 | Minimise and restore animation (zoom rectangles) | done (host) | not individually re-audited in this pass | unchanged | window_model (5 presenters), taskbar, occlusion, owned_dialogs, desktop |
| WM-15 | MDI (multiple document windows inside a frame, Ctrl+F4, Ctrl+F6) | done (host) | not individually re-audited in this pass | unchanged | window_model (5 presenters), taskbar, occlusion, owned_dialogs, desktop |
| WM-16 | Hung-program detection ("Not responding"), end a hung task | done (host) | not individually re-audited in this pass | unchanged | window_model (5 presenters), taskbar, occlusion, owned_dialogs, desktop |
| WM-17 | Taskbar button flashes when a background window asks for attention | done (host) | not individually re-audited in this pass | unchanged | window_model (5 presenters), taskbar, occlusion, owned_dialogs, desktop |
| WM-18 | Full-screen programs (DOS Alt+Enter, DirectDraw exclusive) and swit... | done (host) | not individually re-audited in this pass | unchanged | window_model (5 presenters), taskbar, occlusion, owned_dialogs, desktop |
| WM-19 | Multiple monitors (Windows 98 supports up to nine displays) | missing | not individually re-audited in this pass | unchanged | window_model (5 presenters), taskbar, occlusion, owned_dialogs, desktop |
| WM-20 | Cursors: arrow, I-beam, hourglass, AppStarting, resize, move, hand,... | done (host) | not individually re-audited in this pass | unchanged | window_model (5 presenters), taskbar, occlusion, owned_dialogs, desktop |
| WM-21 | Pointer schemes (large, inverted, animated cursors) chosen in Mouse... | done (host) | not individually re-audited in this pass | unchanged | window_model (5 presenters), taskbar, occlusion, owned_dialogs, desktop |
| WM-22 | Window opening is fast: the frame appears promptly after a click, w... | done (host) | not individually re-audited in this pass | unchanged | window_model (5 presenters), taskbar, occlusion, owned_dialogs, desktop |
| KB-1 | Alt+Tab / Alt+Shift+Tab: switcher with icons | done (host) | not individually re-audited in this pass | unchanged | taskbar (G4 keys), desktop shell launcher |
| KB-2 | Alt+Esc: next window | done (host) | not individually re-audited in this pass | unchanged | taskbar (G4 keys), desktop shell launcher |
| KB-3 | Alt+F4: close the window; with nothing focused, the Shut Down dialog | done (host) | not individually re-audited in this pass | unchanged | taskbar (G4 keys), desktop shell launcher |
| KB-4 | Ctrl+Esc and the Windows key: Start menu | done (host) | not individually re-audited in this pass | unchanged | taskbar (G4 keys), desktop shell launcher |
| KB-5 | Alt+Space: window menu; Alt+Hyphen: MDI child menu | done (host) | not individually re-audited in this pass | unchanged | taskbar (G4 keys), desktop shell launcher |
| KB-6 | Alt+Enter: properties of the selected object; full screen in a DOS ... | done (host) | not individually re-audited in this pass | unchanged | taskbar (G4 keys), desktop shell launcher |
| KB-7 | F10 / Alt: menu bar mode; Alt+letter: menu; Shift+letter or letter:... | done (host) | not individually re-audited in this pass | unchanged | taskbar (G4 keys), desktop shell launcher |
| KB-8 | Shift+F10 and the Application key: context menu for the selection | done (host) | not individually re-audited in this pass | unchanged | taskbar (G4 keys), desktop shell launcher |
| KB-9 | Alt+F6: next window of the same program; Ctrl+F4 / Ctrl+F6: MDI | done (host) | not individually re-audited in this pass | unchanged | taskbar (G4 keys), desktop shell launcher |
| KB-10 | Print Screen: screen to clipboard; Alt+Print Screen: active window ... | done (host) | not individually re-audited in this pass | unchanged | taskbar (G4 keys), desktop shell launcher |
| KB-11 | F1: Help; Shift+F1: What's This? | done (host) | not individually re-audited in this pass | unchanged | taskbar (G4 keys), desktop shell launcher |
| KB-12 | Win+E Explorer, Win+F Find, Win+Ctrl+F Find Computer, Win+R Run, Wi... | done (host) | not individually re-audited in this pass | unchanged | taskbar (G4 keys), desktop shell launcher |
| KB-13 | Alt+M with focus on the taskbar or desktop: minimise all; Ctrl+Esc,... | done (host) | not individually re-audited in this pass | unchanged | taskbar (G4 keys), desktop shell launcher |
| KB-14 | Ctrl+Alt+Del: reserved for the system (Close Program) | done (host) | not individually re-audited in this pass | unchanged | taskbar (G4 keys), desktop shell launcher |
| KB-15 | Shift while inserting a CD: bypass AutoPlay | done (host) | not individually re-audited in this pass | unchanged | taskbar (G4 keys), desktop shell launcher |
| KB-16 | Ctrl+Tab / Ctrl+Shift+Tab: next or previous tab in a property sheet | done (host) | not individually re-audited in this pass | unchanged | taskbar (G4 keys), desktop shell launcher |
| KB-17 | Accessibility hotkeys: Shift×5 StickyKeys, right Shift 8 s FilterKe... | done (host) | not individually re-audited in this pass | unchanged | taskbar (G4 keys), desktop shell launcher |
| DT-1 | System icons: My Computer, My Documents, Recycle Bin, Network Neigh... | done (host) | not individually re-audited in this pass | unchanged | desktop_folder, desktop, area_shell |
| DT-2 | Files and folders stored on the desktop | done (host) | not individually re-audited in this pass | unchanged | desktop_folder, desktop, area_shell |
| DT-3 | Icon drag to any position; Arrange Icons by Name, Type, Size, Date;... | done (host) | not individually re-audited in this pass | unchanged | desktop_folder, desktop, area_shell |
| DT-4 | Rubber-band selection, Ctrl/Shift multi-select, Ctrl+A on the desktop | done (host) | not individually re-audited in this pass | unchanged | desktop_folder, desktop, area_shell |
| DT-5 | Keyboard on the desktop: arrows, Enter, F2, Del, Shift+Del, Ctrl+X/... | done (host) | not individually re-audited in this pass | unchanged | desktop_folder, desktop, area_shell |
| DT-6 | Desktop context menu: Arrange Icons ▸, Line Up Icons, Refresh, Past... | done (host) | "Arrange icons", "Line up" (lower case), New between Refresh and Paste, no groups, "Undo    Ctrl+Z", Show Desktop Icons in the top menu | Windows 98 order and separators, title case, "Undo Delete/Move/Copy/Rename" from the shared Undo stack, Show Desktop Icons in Arrange Icons | desktop_folder, desktop, area_shell |
| DT-7 | Icon context menu: Open (bold default), Explore, Open With, Send To... | done (host) | icon menu "Rena&me    F2" padded | "Rename" with F2 in the shortcut column | desktop_folder, desktop, area_shell |
| DT-8 | Rename an icon in place | done (host) | not individually re-audited in this pass | unchanged | desktop_folder, desktop, area_shell |
| DT-9 | Wallpaper: picture centred, tiled or stretched; patterns; Browse | done (host) | not individually re-audited in this pass | unchanged | desktop_folder, desktop, area_shell |
| DT-10 | Active Desktop (HTML desktop, web items, channel bar) | missing | not individually re-audited in this pass | unchanged | desktop_folder, desktop, area_shell |
| DT-11 | Drag and drop between the desktop, windows, folders and the Recycle... | done (host) | not individually re-audited in this pass | unchanged | desktop_folder, desktop, area_shell |
| SM-1 | Top level: Windows Update, Programs, Favorites, Documents, Settings... | done (host) | not individually re-audited in this pass | unchanged | start_orb, taskbar, l10n desktop lane |
| SM-2 | Programs: a tree of folders built from the Start Menu folder, with ... | done (host) | not individually re-audited in this pass | unchanged | start_orb, taskbar, l10n desktop lane |
| SM-3 | Start menu customisation: drag items into the menu, Taskbar & Start... | done (host) | not individually re-audited in this pass | unchanged | start_orb, taskbar, l10n desktop lane |
| SM-4 | Documents: the 15 most recent documents, cleared from the properties | done (host) | not individually re-audited in this pass | unchanged | start_orb, taskbar, l10n desktop lane |
| SM-5 | Settings: Control Panel, Printers, Taskbar & Start Menu, Folder Opt... | done (host) | not individually re-audited in this pass | unchanged | start_orb, taskbar, l10n desktop lane |
| SM-6 | Find ▸ Files or Folders, Computer, On the Internet, People | done (host) | not individually re-audited in this pass | unchanged | start_orb, taskbar, l10n desktop lane |
| SM-7 | Help opens Windows Help | done (host) | not individually re-audited in this pass | unchanged | start_orb, taskbar, l10n desktop lane |
| SM-8 | Run dialog: command line with history drop-down, Browse; accepts pr... | done (host) | Run history drop-down button drawn as the letter "v"; Minimise on Run | drawn arrow; Close only | start_orb, taskbar, l10n desktop lane |
| SM-9 | Keyboard: arrows, Enter, Esc, and underlined letters in menus | done (host) | not individually re-audited in this pass | unchanged | start_orb, taskbar, l10n desktop lane |
| TB-1 | One button per top-level window, with icon and title; the active on... | done (host) | taskbar pager arrows drawn as "^" and "v" text | drawn arrows | taskbar, tray_popup, notify, bars, area_shell |
| TB-2 | Taskbar Properties: Always on top, Auto hide, Show small icons in S... | done (host) | not individually re-audited in this pass | unchanged | taskbar, tray_popup, notify, bars, area_shell |
| TB-3 | Move the taskbar to any screen edge and resize it | done (host) | not individually re-audited in this pass | unchanged | taskbar, tray_popup, notify, bars, area_shell |
| TB-4 | Toolbars: Quick Launch (with Show Desktop), Address, Links, Desktop... | done (host) | not individually re-audited in this pass | unchanged | taskbar, tray_popup, notify, bars, area_shell |
| TB-5 | Notification area: programs add icons with tooltips and menus (Shel... | done (host) | not individually re-audited in this pass | unchanged | taskbar, tray_popup, notify, bars, area_shell |
| TB-6 | Clock: time in the tray, date in the tooltip, double-click opens Da... | done (host) | not individually re-audited in this pass | unchanged | taskbar, tray_popup, notify, bars, area_shell |
| TB-7 | Volume icon: click for a master slider and mute; double-click for V... | done (host) | Italian "Disattiva audio" clipped to "Disattiva au"; "No audio" + English "device" literal | popup as wide as the label; one translated "No audio device" text | taskbar, tray_popup, notify, bars, area_shell |
| TB-8 | Battery meter in the tray with tooltip (percent, time left), a clic... | done (host) | not individually re-audited in this pass | unchanged | taskbar, tray_popup, notify, bars, area_shell |
| TB-9 | Network and removable-media icons | done (host) | not individually re-audited in this pass | unchanged | taskbar, tray_popup, notify, bars, area_shell |
| TB-10 | Balloon notifications from programs | done (host) | not individually re-audited in this pass | unchanged | taskbar, tray_popup, notify, bars, area_shell |
| TB-11 | Keyboard-language indicator in the tray (when more than one layout ... | done (host) | not individually re-audited in this pass | unchanged | taskbar, tray_popup, notify, bars, area_shell |
| FM-1 | Views: Large Icons, Small Icons, List, Details, Thumbnails, as Web ... | done (host) | not individually re-audited in this pass | unchanged | deskui (44 tests), recycle, file_operations, findnet |
| FM-2 | Details columns Name, Size, Type, Modified (Attributes optional); c... | done (host) | Modified column 10/11/26 06:29:40 (seconds), Explorer 98 shows no seconds | short date + time without seconds (TIME_NOSECONDS); Properties keep seconds | deskui (44 tests), recycle, file_operations, findnet |
| FM-3 | Arrange Icons by Name, Type, Size, Date; Auto Arrange; Line Up Icons | done (host) | not individually re-audited in this pass | unchanged | deskui (44 tests), recycle, file_operations, findnet |
| FM-4 | Address bar with drop-down history and autocomplete | done (host) | not individually re-audited in this pass | unchanged | deskui (44 tests), recycle, file_operations, findnet |
| FM-5 | Explorer two-pane view (folder tree) with F6 to switch panes, keypa... | done (host) | not individually re-audited in this pass | unchanged | deskui (44 tests), recycle, file_operations, findnet |
| FM-6 | Back, Forward, Up (Backspace), with history lists on Back and Forward | done (host) | not individually re-audited in this pass | unchanged | deskui (44 tests), recycle, file_operations, findnet |
| FM-7 | My Computer: drives with icons, type, total size and free space; Co... | done (host) | not individually re-audited in this pass | unchanged | deskui (44 tests), recycle, file_operations, findnet |
| FM-8 | Status bar: object count, selection size, free disk space | done (host) | not individually re-audited in this pass | unchanged | deskui (44 tests), recycle, file_operations, findnet |
| FM-9 | Toolbar: Back, Forward, Up, Cut, Copy, Paste, Undo, Delete, Propert... | done (host) | not individually re-audited in this pass | unchanged | deskui (44 tests), recycle, file_operations, findnet |
| FM-10 | Menus: File, Edit, View, Go, Favorites, Tools, Help; View ▸ Toolbar... | done (host) | not individually re-audited in this pass | unchanged | deskui (44 tests), recycle, file_operations, findnet |
| FM-11 | New ▸ Folder, Shortcut and registered document types | done (host) | not individually re-audited in this pass | unchanged | deskui (44 tests), recycle, file_operations, findnet |
| FM-12 | Rename in place (F2, slow second click), with a warning when the ex... | done (host) | not individually re-audited in this pass | unchanged | deskui (44 tests), recycle, file_operations, findnet |
| FM-13 | Delete to the Recycle Bin with confirmation; Shift+Delete deletes a... | done (host) | not individually re-audited in this pass | unchanged | deskui (44 tests), recycle, file_operations, findnet |
| FM-14 | Cut, Copy, Paste files (Ctrl+X/C/V), shared with the desktop; cut i... | done (host) | not individually re-audited in this pass | unchanged | deskui (44 tests), recycle, file_operations, findnet |
| FM-15 | Paste Shortcut, Create Shortcut | done (host) | not individually re-audited in this pass | unchanged | deskui (44 tests), recycle, file_operations, findnet |
| FM-16 | Copy To / Move To with a folder browser | done (host) | not individually re-audited in this pass | unchanged | deskui (44 tests), recycle, file_operations, findnet |
| FM-17 | Undo (Ctrl+Z): undo the last rename, move, copy or delete | done (host) | not individually re-audited in this pass | unchanged | deskui (44 tests), recycle, file_operations, findnet |
| FM-18 | Select All (Ctrl+A), Invert Selection, Ctrl/Shift-click, Shift+arro... | done (host) | not individually re-audited in this pass | unchanged | deskui (44 tests), recycle, file_operations, findnet |
| FM-19 | Rubber-band (marquee) selection | done (host) | not individually re-audited in this pass | unchanged | deskui (44 tests), recycle, file_operations, findnet |
| FM-20 | Copy progress dialog: animation, file names, time remaining, Cancel | done (host) | not individually re-audited in this pass | unchanged | deskui (44 tests), recycle, file_operations, findnet |
| FM-21 | Confirm File Replace (Yes, Yes to All, No, Cancel, with sizes and d... | done (host) | not individually re-audited in this pass | unchanged | deskui (44 tests), recycle, file_operations, findnet |
| FM-22 | Long file names with 8.3 aliases; "MS-DOS name" shown in Properties | done (host) | not individually re-audited in this pass | unchanged | deskui (44 tests), recycle, file_operations, findnet |
| FM-23 | Recycle Bin: deleted items keep their original location; Restore, E... | done (host) | Date Deleted with seconds | without seconds | deskui (44 tests), recycle, file_operations, findnet |
| FM-24 | File attributes Read-only, Hidden, Archive, System: shown and set i... | done (host) | not individually re-audited in this pass | unchanged | deskui (44 tests), recycle, file_operations, findnet |
| FM-25 | File Types (Folder Options): registered types with icon, actions (o... | done (host) | File Types column header "Extension:" with a colon | "Extension" | deskui (44 tests), recycle, file_operations, findnet |
| FM-26 | Open With dialog, with "Always use this program" | done (host) | not individually re-audited in this pass | unchanged | deskui (44 tests), recycle, file_operations, findnet |
| FM-27 | Double-click opens the document in its program, or runs a program (... | done (host) | not individually re-audited in this pass | unchanged | deskui (44 tests), recycle, file_operations, findnet |
| FM-28 | Properties sheet: General tab (type, location, size, size on disk, ... | done (host) | not individually re-audited in this pass | unchanged | deskui (44 tests), recycle, file_operations, findnet |
| FM-29 | Drive properties: used/free pie, capacity, label edit; Tools tab (C... | done (host) | not individually re-audited in this pass | unchanged | deskui (44 tests), recycle, file_operations, findnet |
| FM-30 | Find: Files or Folders (named, containing text, look in with subfol... | done (host) | not individually re-audited in this pass | unchanged | deskui (44 tests), recycle, file_operations, findnet |
| FM-31 | Send To ▸ Floppy, Desktop (as shortcut), My Documents, Mail Recipie... | done (host) | not individually re-audited in this pass | unchanged | deskui (44 tests), recycle, file_operations, findnet |
| FM-32 | Quick View (preview a file without opening its program) | done (host) | not individually re-audited in this pass | unchanged | deskui (44 tests), recycle, file_operations, findnet |
| FM-33 | Format a floppy or removable disk (capacity, Quick/Full/Copy system... | done (host) | not individually re-audited in this pass | unchanged | deskui (44 tests), recycle, file_operations, findnet |
| FM-34 | Copy Disk (floppy to floppy) | done (host) | not individually re-audited in this pass | unchanged | deskui (44 tests), recycle, file_operations, findnet |
| FM-35 | Eject or safely remove removable media | done (host) | not individually re-audited in this pass | unchanged | deskui (44 tests), recycle, file_operations, findnet |
| FM-36 | Map Network Drive / Disconnect; Sharing tab | done (host) | not individually re-audited in this pass | unchanged | deskui (44 tests), recycle, file_operations, findnet |
| FM-37 | Favorites menu and folder | done (host) | not individually re-audited in this pass | unchanged | deskui (44 tests), recycle, file_operations, findnet |
| FM-38 | Shift+click on Close closes the folder and all its parents; Ctrl+do... | done (host) | not individually re-audited in this pass | unchanged | deskui (44 tests), recycle, file_operations, findnet |
| DD-1 | Drag between Files windows, the desktop and folders | done (host) | not individually re-audited in this pass | unchanged | desktop_folder, deskui fm1, window_model fx-19 states |
| DD-2 | Default action: copy to another drive, move on the same drive; Ctrl... | done (host) | not individually re-audited in this pass | unchanged | desktop_folder, deskui fm1, window_model fx-19 states |
| DD-3 | Right-drag shows a menu: Move Here, Copy Here, Create Shortcut(s) H... | done (host) | not individually re-audited in this pass | unchanged | desktop_folder, deskui fm1, window_model fx-19 states |
| DD-4 | Drag image, cursor feedback (+ for copy, arrow for link, no-drop), ... | done (host) | not individually re-audited in this pass | unchanged | desktop_folder, deskui fm1, window_model fx-19 states |
| DD-5 | Drop files onto programs (Notepad, Paint, media player, DOS window)... | done (host) | not individually re-audited in this pass | unchanged | desktop_folder, deskui fm1, window_model fx-19 states |
| DD-6 | Drop onto the Recycle Bin, onto a printer, onto a taskbar button (t... | done (host) | not individually re-audited in this pass | unchanged | desktop_folder, deskui fm1, window_model fx-19 states |
| DD-7 | A move whose source cannot be deleted keeps both copies and says so | done (host) | not individually re-audited in this pass | unchanged | desktop_folder, deskui fm1, window_model fx-19 states |
| CB-1 | One system clipboard shared by every program, with several formats ... | done (host) | not individually re-audited in this pass | unchanged | system_clipboard, interaction |
| CB-2 | Cut, Copy and Paste in every text field | done (host) | not individually re-audited in this pass | unchanged | system_clipboard, interaction |
| CB-3 | Text between native and Win32 programs | done (host) | not individually re-audited in this pass | unchanged | system_clipboard, interaction |
| CB-4 | Win32 formats CF_TEXT, CF_OEMTEXT, CF_UNICODETEXT, CF_LOCALE, CF_BI... | done (host) | not individually re-audited in this pass | unchanged | system_clipboard, interaction |
| CB-5 | Copy and paste in DOS windows (toolbar Mark, Copy, Paste; QuickEdit) | done (host) | not individually re-audited in this pass | unchanged | system_clipboard, interaction |
| CB-6 | Bitmaps between Paint and other programs | done (host) | not individually re-audited in this pass | unchanged | system_clipboard, interaction |
| CB-7 | Print Screen and Alt+Print Screen put a bitmap on the clipboard | done (host) | not individually re-audited in this pass | unchanged | system_clipboard, interaction |
| CB-8 | Clipboard Viewer accessory (view and save the clipboard as `.clp`) | done (host) | not individually re-audited in this pass | unchanged | system_clipboard, interaction |
| CD-1 | Message boxes with icon, default button, sound (MessageBeep) | done (host) | error texts: "Wallpaper worker unavailable", "Shell worker unavailable", "launch channel", "call 73", "errno", "Windows program (PID 11)", "session broker", "Cannot start the worker"; Windows Installer refusal without a full stop | user wording (what failed, what to do); the shutdown list names a windowless program by its module (kernel process list), else "Windows program"; class guarded by test_area_shell | deskui common dialogs, l10n desktop lane dialogs |
| CD-2 | Open and Save As: Look in list, Up, New Folder, view modes, Files o... | done (host) | not individually re-audited in this pass | unchanged | deskui common dialogs, l10n desktop lane dialogs |
| CD-3 | Print and Page Setup dialogs | partial | not individually re-audited in this pass | unchanged | deskui common dialogs, l10n desktop lane dialogs |
| CD-4 | Font dialog (family, style, size, effects, sample) | done (host) | Italian script name "Thai" untranslated | "Tailandese" | deskui common dialogs, l10n desktop lane dialogs |
| CD-5 | Color dialog (basic colours, custom colours, RGB/HSL) | done (host) | not individually re-audited in this pass | unchanged | deskui common dialogs, l10n desktop lane dialogs |
| CD-6 | Find and Replace dialogs | done (host) | not individually re-audited in this pass | unchanged | deskui common dialogs, l10n desktop lane dialogs |
| CD-7 | Browse for Folder | done (host) | not individually re-audited in this pass | unchanged | deskui common dialogs, l10n desktop lane dialogs |
| CD-8 | Win32 comdlg32 working for real programs | partial | not individually re-audited in this pass | unchanged | deskui common dialogs, l10n desktop lane dialogs |
| CD-9 | Controls: button, check, radio, edit, list box, combo box, tree vie... | partial | not individually re-audited in this pass | unchanged | deskui common dialogs, l10n desktop lane dialogs |
| CD-10 | Single-level undo in edit controls | done (host) | not individually re-audited in this pass | unchanged | deskui common dialogs, l10n desktop lane dialogs |

## Frames (real data, viewed one by one)

- `tests/host/desktop/area-shell-goldens.json` (new, `test_area_shell.py`): 12 shell screens x 1024x768/800x600 x
  EN/IT = 48 frames (desktop and icon menus, window menu, Run, Shut Down, message, Not Responding, notifications,
  history, volume, Alt+Tab, desktop with a window). Re-record after fx-iconaudit lands (icons in these screens change):
  `CIUKI_RECORD_AREA_SHELL=1 CIUKI_FONT_REVIEW=<dir>` and view the PNGs.
- Re-pinned after review and pixel comparison with base output: `test_desktop.py` RUN/SHUTDOWN (dialog caption,
  combo arrow), `test_about.py` (73 frames; every one differs from the base output only in the 15x15 minimise box;
  the base pins were already stale at `5daef784a`), `test_deskui.py` FILES/G6/NAVIGATION, `files-explorer-goldens.json`,
  `files-parity-goldens.json`, `find-goldens.json`, `recycle-goldens.json` (list times), `interaction-goldens.json`
  (Run arrow, window menu column), `v3-goldens.json` (24 message dialogs, Close only), `deskurgent-audit-goldens.json`
  (the larger desktop menu: damage 150870 -> 181852 px, still partial-free).

## Self-test checks for fx-area-selftest (runtime, trial machine)

Each check drives the production path as a user does and records PASS/FAIL with the figure named.

| Row | Action | PASS when |
| --- | --- | --- |
| DT-6 | right click on the empty desktop | the menu is Arrange Icons, Line Up Icons, -, Refresh, -, Paste, Paste Shortcut, Undo..., -, New, -, Properties; it opens within 100 ms; Esc closes it |
| DT-6 | delete a file on the desktop, right click | the Undo item reads "Undo Delete" and Ctrl+Z restores the file |
| WM-9 | open Run, Shut Down (cancel), About | caption hit-test has no minimise button; a taskbar click leaves the dialog shown; Win+M leaves it shown |
| WM-11 | Alt+Space on a program window | Close shows "Alt+F4" in the shortcut column; Minimize greyed on a dialog |
| SM-8 | Win+R, open the history drop-down | the list opens; the screenshot shows an arrow button |
| TB-7 | click the volume icon in Italian | the Mute label fits the popup (text-audit record has no ellipsis) |
| FM-2 | open My Documents in Details | Modified has no seconds; Properties > General shows seconds |
| FM-23 | Recycle Bin in Details | Date Deleted has no seconds |
| CD-1 | stop the wallpaper or media service start (fault injection where the self-test has it) | the notification title has none of: worker, channel, broker, errno, PID, call |
| all | switch language EN/IT and repeat the menus | no English text in the Italian frames except the words listed in `test_area_shell.py` SAME_IN_ITALIAN |

## Known gaps (not fixed in this pass)

- Pre-existing, also failing at `5daef784a`: `test_fit` About "about-long" (IT, 1024x768): the 60-character sound
  adapter name is shortened (358 px needed, 350 available); English shortens the display adapter too. Needs a
  decision: wider About (affects every About golden) or shortening by design (ALLOWED list).
- Pre-existing, also failing at `5daef784a`: `test_transients` balloon/tooltip goldens.
- Physical folder names stay English (C:\Documents, C:\Programs, C:\Games, C:\System) while Places and the desktop show
  Italian names; Windows 98 IT names them on disk ("Documenti", "Programmi"). Decision needed (display names in the
  tree and address bar, or Setup-time names).
- The My Computer icon menu lacks Windows 98's separator and Create Shortcut before Rename; the Recycle Bin view shows
  a Modified column Windows 98 does not have (no primary source found in the Resource Kit, left as is).
- Collapsed toolbars and Files' Links overflow use ">>" text where IE 5 draws a chevron glyph.
- Rows not individually re-audited above (most of sections 4–12) still need a runtime pass through fx-area-selftest.
