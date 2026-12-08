# G20 Taskbar and Start menu customization

The binding behavior comes from Microsoft's Windows 98 Resource Kit chapter 6,
“Configuring the Start and Programs Menus” and “Configuring the Taskbar and
Toolbars” (`wrkc06_2.htm` in the owner's read-only extracted kit), and chapter 3
(`wrkc03_2.htm`). Start items are folder-backed shortcuts: dropping on Start
adds a shortcut, dragging within a menu reorders it, and its context menu can
open, delete, rename or explore it. The Programs property tab offers Add,
Remove, Advanced and Clear Documents. Clearing removes the shared applications'
recent list as well as the shell's list; Documents shows at most 15 unique paths.
Quick Launch has its own folder, accepts dropped shortcuts and launches with
one click; Show Desktop uses the existing reversible minimize-all operation.
Address accepts paths/URLs; Links, Desktop and custom toolbars enumerate their
backing folders. New Toolbar selects an existing folder.

Microsoft's [Taskbar](https://learn.microsoft.com/en-us/windows/win32/shell/taskbar)
documents the pre-Windows-7 Always on Top option, Auto hide, optional toolbars
and a work area excluding the reserved taskbar. The
[application desktop toolbar](https://learn.microsoft.com/en-us/windows/win32/shell/application-desktop-toolbars)
contract describes docking and resizing on all four screen edges. The
[filesystem shell documentation](https://learn.microsoft.com/en-us/windows/win32/shell/manage)
describes the shared recent documents list. These sources are researched before
implementation; Windows 98 behavior takes precedence over later Windows UI.

Implementation: retain CiukiOS's approved portrait Start button and system tray
in the existing top bar. The window taskbar docks at bottom, top (below the
system bar), left or right; dragging empty space moves it, its inner border
resizes it. Settings persist edge, thickness, visibility and toolbar folders.
Always on Top controls taskbar composition and hit testing against windows.
Auto hide leaves a two-pixel activation strip and reveals on edge motion,
hiding after leaving unless a menu or drag owns it. Maximizing/arranging uses
a shared work rectangle; Auto hide reserves only the activation strip.

Shell input/rendering remains free of filesystem I/O: it requests scans and
mutations serviced by desktop.c. Snapshots are bounded and shortcuts use the
existing CIUKLNK3 format; no public protocol changes or new kernel interfaces.
Folder Options opens Files' existing property sheet directly.

Defaults are Always on Top on, Auto hide off, normal (32 px) Start icons,
clock and Quick Launch on, bottom edge and 32-pixel thickness. The small
Start icon setting uses the existing 16-pixel artwork. The portrait, Tango
family, top Start/tray arrangement and English copy remain the approved ones.
Always on Top off lets maximized windows cover the taskbar; selecting the bar
raises it until a window takes focus. Auto hide reserves two pixels, reveals
on edge motion and hides after 500 ms away, held open by menus, Address editing,
a drag or taskbar keyboard focus. A border drag is clamped to half the screen
(and 512 pixels), with a 32-pixel minimum. Esc or input resynchronization cancels
a geometry drag. Normal maximization and arrangement use the shared work area.

The shell publishes folder snapshots through a dedicated worker. Its initial
native menu population creates Accessories, System Tools, Games, Developer and
StartUp shortcuts once; a marker prevents deleted defaults returning at the
next start. A read-only or failed population keeps the compiled Programs menu
available. Installed CIUKLNK3 shortcuts and folder submenus share the same
scanner. Folder-local `.order` files persist drag ordering; unreadable or stale
entries in that order file are ignored. Shortcuts are re-read before launch.
The existing native/DOS/Win32 launcher receives their target, arguments and show
mode. Games retain their existing properties entry. Menus scroll when needed,
including keyboard selection of the first and last items.

Quick Launch uses `/Windows/Application Data/Microsoft/Internet Explorer/Quick Launch`.
Hovering over Start for 500 ms opens it during an external drag; folder rows
open their submenus and accept shortcuts in that folder. Drops on Start or a
shortcut toolbar create shortcuts without moving the source;
a folder dropped onto an empty taskbar creates a toolbar. The Address field is
editable in place (Enter opens, Esc leaves, Ctrl+A clears). Links reads
`/Windows/Favorites/Links`; Desktop reads `/Documents/Desktop`; Favorites reads
`/Windows/Favorites`, including Internet Shortcut `.url` files. Folder toolbar
buttons show their contents and expose overflow menus. An overall chevron makes
all enabled toolbars accessible on narrow screens. Right-clicking a toolbar
name offers Close and Open Folder. New Toolbar validates an existing folder
before storing it. Toolbar visibility and the four custom folder paths persist
with the taskbar settings.

Start item right-click offers Open, Delete, Rename, Explore and Properties;
Programs items have the same operations and drag ordering. The Programs property
tab has an Add wizard (target, arguments, Programs subfolder, title), a selectable
Remove list with confirmation, Advanced opening the Start Menu folder, and
Clear Documents. A successful clear removes the shared application list and
both in-memory and persisted shell history; failed I/O retains the shell list.
A reload serial prevents an older worker result restoring pre-clear preferences.
Settings > Folder Options launches Files with a deferred property-sheet request,
after its initial listing finishes. The Find entry uses G7's existing shell hook;
Log Off and the other user/session features remain G32's responsibility.

Resource bounds are explicit: 128 folder snapshots and 512 entries (fx-startmenu,
2026-12-08; 32 and 256 before), 72 rows per folder menu, 24 children per edit
request, ten menu levels and four custom toolbars. More... Open Folder keeps a
folder beyond those bounds reachable, in that folder's own menu only. One drop may create at most 24 shortcuts. File paths
are bounded at 255 bytes; oversized paths are refused rather than truncated.
The native bootstrap starts the file worker; shutdown waits for pending writes,
and cancelling power preparation restarts the worker with retry backoff.
Unrelated settings reloads preserve an open menu.

No ABI, public SDK header, syscall/message allocation or vendored code changes
are required. fx-15 continuation rows are appended as 43–47, after part 1's 42.

## Snapshot currency and the menu hold (fx-animfluid round 3, 2026-11-21)

Decision record for lead decision 5 of `docs/directives/fx-animfluid.md` ("show the menu at once with the
entries already known and fill the rest progressively; revisit the menu-hold design with this goal").

### What was measured (trial machine, netlogs read in place)

- Every Start, folder, Programs and Documents menu asked the `customize` worker for a whole scan of the
  snapshot's folders (Start Menu, Programs, Quick Launch, Links, Desktop, the custom toolbar folders, Favorites,
  the session's Programs, and the recent-documents list). Boot 40: 33 openings, `scan_ms` 857-935 for 95 entries
  with the folders in the cache, 1410-4446 in three of them; boots 47/48: 2622 for 94 entries.
- The menu itself was already drawn at once from the snapshot in memory; what waited was the keyboard:
  fx-menuhold holds every key typed into the menu until the scan requested at its opening lands
  (`docs/validation/fx-menuhold.md`), so each opening by key had 0.9-2.6 s without a reaction. An answer equal to
  the snapshot on screen draws nothing since round 2; a changed one repainted the whole screen.

### Sources

- Microsoft Learn, *FindFirstChangeNotificationA function (fileapi.h)*,
  <https://learn.microsoft.com/en-us/windows/win32/api/fileapi/nf-fileapi-findfirstchangenotificationa>
  (fetched 2026-11-21): "Creates a change notification handle and sets up initial change notification filter
  conditions. A wait on a notification handle succeeds when a change matching the filter conditions occurs in the
  specified directory or subtree."; `bWatchSubtree`: "the function monitors the directory tree rooted at the
  specified directory"; "After the wait has been satisfied, the application can respond to this condition and
  continue monitoring the directory by calling the FindNextChangeNotification function".
- Microsoft Learn, *SHChangeNotify function (shlobj_core.h)*,
  <https://learn.microsoft.com/en-us/windows/win32/api/shlobj_core/nf-shlobj_core-shchangenotify> (fetched
  2026-11-21): "Notifies the system of an event that an application has performed. An application should use this
  function if it performs an action that may affect the Shell." (Shell32.dll version 4.0 or later; `SHCNE_CREATE`,
  `SHCNE_DELETE`, `SHCNE_UPDATEDIR`).
- The Windows 98 Resource Kit text (`build/rskt`) describes the Start Menu folder and its policies (chapters 5-8,
  20) but not how the shell refreshes the menu; no statement about it is taken from there. That Windows tells its
  shell of folder changes instead of having it read again is what the two interfaces above exist for; the earlier
  premise of fx-verifyinput (the menu shows the file system as of its opening) is kept as the requirement.
- Repository: `CIUKI_DIR_WATCH` (`src/kernel/include/ciuki/abi.h`, fx-idlework2: the native twin of
  FindFirstChangeNotification / FindNextChangeNotification over the VFS watch service), already used for the
  desktop's shortcut roots (`apps/desktop/desktop.c` `links_watch_*`).

### Decision

The requirement of fx-menuhold stays: a key typed into a Start or folder menu acts on a menu that shows the
folders as they are at its opening. What changes is how that is known. The worker arms a directory watch on
every root of a snapshot immediately before it reads them (after its own writes: the seed and the requested
edit), so a silent watch set proves that a new scan would return the snapshot already on screen:

| State at the opening | Scan | Keys |
| --- | --- | --- |
| Watches valid and silent, no scan asked, running or waiting, scan inputs unchanged (`custom_snapshot_current`) | none | applied at once (no hold) |
| A watch signalled, or its background scan is due or running | requested at the opening, as before | held until its answer (fx-menuhold, unchanged) |
| A root cannot be watched (error, more than 8 watch roots, only a volume-wide watch available), a watch failed, or no worker (host) | requested at every opening, as before | held, as before |

- Watch set (`custom_watch_arm`, worker thread): one subtree watch per root (names and last-write); a root inside
  another root's subtree shares its watch (Programs under Start Menu); a root that does not exist yet is watched
  through its nearest existing ancestor (names only) and the next scan arms the root itself; the recent-documents
  list through its folder. At most `CUSTOM_WATCH_MAX` (8) descriptors; the kernel allows 16 watches a process and
  the shortcut roots use up to 8. Unchanged roots are armed again (FindNextChangeNotification), not reopened. A
  watch the kernel could only make volume-wide (`CIUKI_DIR_WATCH_WIDE`) is refused: it would signal on every
  write of the volume and cause a scan every second.
- Scan inputs compared at the opening: the custom toolbar folders, the session's Programs folder and the
  recent-documents serial of the last request against the shell's present ones.
- A change while no menu is open is scanned in the background `CUSTOM_WATCH_COALESCE_NS` (1 s) after its first
  sign (an installer writes many files), so the next opening is current again; the watches are polled without
  blocking at most every 250 ms on the shell's turns and at every opening (`poll` with a zero timeout).
- Filling: the menu is always drawn at once with the entries known (the snapshot in memory; before the session's
  first scan lands, the built-in entries). When a changed answer arrives the open menus are rebuilt in place and
  only they and the taskbar are damaged (`desk_shell_custom_updated`), not the whole screen. The answer is still
  published once, with its icons warmed (deskicons: no icon pops in afterwards); the new `[desktop] start-scan`
  record carries `walk_ms` and `icons_ms`, the figures needed to decide whether publishing the entries before
  the icons is worth a second stage.
- Not changed: the 10 s bound of the hold, the replay order, the `[desktop] menu snapshot` record, the first scan
  at the session start (requested by `custom_prepare` before the first frame).

### Records and verification

- `[desktop] start-scan gen= ms= walk_ms= icons_ms= entries= same= error= watched= watch= opens_current=`: one per
  adopted scan. On the trial machine: after the session's first scan, opening the Start menu and Programs
  repeatedly writes no further record; `watch=1`; the next record (after an installation or a new shortcut) shows
  the openings in between in `opens_current`.
- Host: `tests/host/desktop/deskstall2_test.h` case `menu-watch` (production `custom_service`,
  `custom_watch_arm`, `desk_menu_open`, with a stand-in watch service): roots, covered roots, a missing root's
  ancestor, re-arming, no scan and no held key while silent, hold and scan after a change, the background scan,
  changed inputs, a failed watch, an unwatchable root, too many roots; case `menu-rescan`: a changed answer
  composes less than the screen and the frame equals a full redraw.

## The user's Start Menu root and per-folder capacity (fx-startmenu, 2026-12-08)

Trial upd13s (boot 156), after the Grand Theft Auto III setup: the Start menu's top row and the end of Programs
were "More... Open Folder", Programs\Rockstar Games showed only that row, and the root shortcut "Utility Sierra"
(Half-Life setup, in `<profile>\Start Menu`) was missing. Causes, reproduced on the host with the owner's layout
(`tests/host/desktop/startmenu_test.c`, run against the tree before the fix: 23 menus offered the row):

- The snapshot had 32 folders, 11 of them roots: the breadth-first scan gave the 21 remaining slots to the
  shallower groups, so the setup's `Rockstar Games\GTAIII` (and `Sierra\Half-Life`, `Team17\Worms Armageddon`)
  had no folder and no submenu. The trial layout needs 37 folders and 111 entries.
- One snapshot-wide `truncated` flag added "More... Open Folder" to every menu built from a folder.
- The user's own Start Menu root (CSIDL_STARTMENU) was not scanned: only All Users' root and the user's Programs.
- The `.lnk` files and the change notification were not at fault: the installer's CIUKLNK4 shortcuts decode, and
  the watch on the user's Programs subtree triggered the rescan (`start-scan ... entries=111` after the setup).

Decision, as Windows 98 shows the Start menu:

- Windows 98 enumerates a Start menu folder when its menu opens and has no capacity limit; its menus scroll
  (Resource Kit, `wrkapph_5.htm`: "The Start menu and menus displayed by Windows Explorer are now custom
  scrolling menus"). There is no "More..." row. CiukiOS keeps a bounded snapshot built by the worker, sized past
  any realistic Start menu (128 folders, 512 entries; 273 KiB on i686), and a folder that still exceeds it sets
  only its own `cut[]` flag: that menu, alone, ends with "More... Open Folder", which opens its physical folders
  (the closest Windows 98 equivalent is the Open command of the folder's context menu).
- The user's Start Menu folder "contains the contents of the Start menu and includes the Programs folder"
  (Resource Kit, `wrkc07_3.htm`, user profile folders; `wrkappd_1.htm` lists `Start Menu` and `Programs` as
  profile folders). It is the new root `SH_ROOT_USER_START`, the parent of the user's Programs, merged with All
  Users' root by name as Programs merges its two roots (fx-acc4); `Programs` inside it is not listed, only
  `.lnk` files are. Its watch covers the user's Programs (one subtree watch).
- Rows of a Start menu folder and Favorites do not show `.lnk`, `.url` or `.pif` (the Windows 98 classes with
  NeverShowExt; Resource Kit `wrkc25_6.htm`: ".Lnk extensions are never displayed"); Rename keeps the hidden
  extension of the file.
- Not changed: the order (groups, then shortcuts, by name, unless the folder has the user's `.order`), the ten
  menu levels of the shell (`SH_LEVELS`: Start and nine nested submenus open on screen), drops on the Start button
  and its Open/Explore (they use All Users' Start Menu).

