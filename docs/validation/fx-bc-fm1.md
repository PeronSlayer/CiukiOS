# fx-bc-fm1: Explorer core (FM-5, FM-9, FM-10, FM-17, FM-37)

- **Directive:** `docs/directives/fx-bc.md`, lane `fm1` (owner decision 2026-11-05: the 1.0 beta completes the Explorer like Windows 98).
- **Worktree:** `wt/fx-bc-fm1` from `wt/beta-img26`. Host evidence only; the lead runs QEMU.
- **Scope:** the Files application (`apps/files`) and the libdeskui menu code it needs. Lane `fm2` owns My Computer, Recycle Bin, File Types, Find, Send To, drive properties and Format; this lane does not change those surfaces.

## Sources

| Key | Source | What it fixes |
| --- | --- | --- |
| RK-keys | Windows 98 Resource Kit, Appendix G, "Shortcuts for managing folders and Windows Explorer" and "Shortcuts in the Windows Explorer tree" (`build/rskt/wrkappg_1.htm`) | F6 (Tab) moves between panes; Ctrl+G is the Go To command; Ctrl+Z is Undo; keypad `*` expands everything under the selection, `+` expands it and `-` collapses it; Right/Left expand/collapse or move to the child/parent |
| RK-14 | Resource Kit chapter 14, "Check connections to network resources" tip (`build/rskt/wrkc14_4.htm`) | Map Network Drive is chosen "from the Tools menu in Windows Explorer"; the Map Drive toolbar button appears through View > Folder Options |
| RK-6 | Resource Kit chapter 6, Folder Options (`build/rskt/wrkc06_2.htm`) | Folder Options' advanced settings decide "whether to show the Map Network Drive button on the toolbar" |
| RK-20 | Resource Kit chapter 20, "Explorer Bars", "Improved Favorites", "To organize Favorites" (`build/rskt/wrkc20_3.htm`, `wrkc06_3.htm`) | Explorer Bars: Search, Favorites, History, Channels; a bar stays visible "until you again click the button that opened" it; the Favorites bar lists what Add to Favorites added; Organize Favorites moves, renames and deletes favorites and creates, moves, renames and deletes subfolders |
| KB-Q171296 | Microsoft Knowledge Base Q171296, "Description of the Undo Command in Windows Explorer" ([archive](https://jeffpar.github.io/kbarchive/kb/171/Q171296), [MSDN copy](https://techshelps.github.io/MSDN/KB/Source/win95x/q171296.htm)) | Undo is on the Edit menu and the toolbar; it reverses delete (only while the item is in the Recycle Bin), move and paste (copy); Explorer undoes only the last 10 operations, newest first |
| XP-ref | *Windows XP Pro: The Missing Manual*, Appendix B ([O'Reilly](https://www.oreilly.com/library/view/windows-xp-pro/0596008988/apbs02.html)) | The Edit menu's Undo is named after the operation it reverses (Undo Delete, Undo Rename). The KB article covers Windows 95; Windows 98 ships the same shell Undo. The operation names are an inference from the XP description, recorded as such |
| PCPlus-98 | *PC Plus* Windows 98 companion, "Explorer bars" ([textfiles.com copy](https://discmaster.textfiles.com/file/35119/PC%20Plus%20SuperCD%2050b%20Issue%20142%20(CD142b)%20(August%201998).iso/full/W98Comp/IFace/expbar.htm?html=true)) | The History list spans days and weeks, as a list of the sites visited each day; clicking a week, day or site name opens it to show the items inside and clicking it again closes it; Favorites subfolders open in the bar on a click and close on a second click |
| KB-179232 | Microsoft KB 179232, "Contents Are Missing from Folder on the Links Toolbar" ([archive](https://ftp.zx.net.nz/pub/archive/ftp.microsoft.com/MISC/KB/en-us/179/232.HTM)) | Clicking a folder on the Links toolbar shows a menu of its contents; the workarounds go through Organize Favorites |
| KB-179599 | Microsoft KB 179599 ([mskb copy](https://mskb.pkisolutions.com/kb/179599)) | The Links folder is a special folder that cannot be moved, deleted or renamed |
| Links-98 | University of Vermont Windows 98 notes, "Links toolbar" ([page](https://www.uvm.edu/~bnelson/computer/internetexplorer/linkstoolbar.html)); *Windows 98 Unleashed*, "Customizing Internet Explorer" ([O'Reilly](https://www.oreilly.com/library/view/windows-98-unleashed/0672312352/0672312352_ch33lev1sec8.html)) | The Links toolbar is enabled from View > Toolbars > Links and shows the Favorites\Links folder; items are added by dragging or by putting shortcuts in that folder |
| KB-196192 | Microsoft KB 196192 (Internet Explorer 5 History bar, [mskb copy](https://mskb.pkisolutions.com/kb/196192)) | The History bar shows links by day or week, then folders containing the links to the pages |
| Win98 captures | [Windows 98 Explorer screenshot](https://guidebookgallery.org/pics/gui/system/managers/filemanager/win98.png) via the [guidebookgallery Windows 98 collection](https://guidebookgallery.org/screenshots/win98/) | Standard Buttons order: Back, Forward, Up, Cut, Copy, Paste, Undo, Delete, Properties, Views, with text labels |

The Resource Kit text was read in place and is not copied into tracked files.

## Review 1011: cached listing lifetime and exhaustion

Primary-source recheck: Resource Kit `wrkc20_3.htm` (Explorer Bars) and
`wrkc06_3.htm` (Organizing Favorites) describe Favorites as links to files,
folders and applications, including subfolders. Microsoft's
[WM_INITMENUPOPUP](https://learn.microsoft.com/en-us/windows/win32/menurc/wm-initmenupopup)
documents rebuilding a submenu before display, and
[Shell Links](https://learn.microsoft.com/en-us/windows/win32/shell/links)
describes shortcuts to folders and their resolution. These sources support
refreshing listings when opened and keeping folder contents reachable. They
do not prescribe CiukiOS cache size or C pointer ownership: those decisions
follow from the production toolkit's borrowed item and label pointers.

- P1: `du_submenu_reload`, `du_popup` and `du_menu_close` measure the old
  menu labels during invalidation. The worker result now replaces the cache
  contents while retaining the old listing until open cascades have reloaded,
  popup descendants have closed, and the popup, bar and Links band have
  rebuilt. A popup refresh closes its descendants before overwriting their
  parent rows. Opening a Links popup also closes the preceding menu before
  reusing slot 0. Hidden bar widgets drop borrowed rows during refresh.
- P2: if all 24 cache listings are pinned, expanding a bar folder opens that
  folder in Files without recording an expansion or displaying an unqueued
  Loading row. A cascade instead offers Open Folder; a Links folder button
  opens its folder and an uncached Links band keeps a >> folder fallback.
  This is a bounded-cache fallback, not a claim about Windows 98's cache
  implementation. A failed allocation preserves the previous eviction victim.
- Lifetime audit: root Favorites refresh closes its active menu before
  replacing the inline labels; View/Tools/Undo/context/history menus use
  static or application-owned labels; cache eviction/stale cleanup only
  releases unshown, unrequested listings, with open bar folders and the Links
  root pinned. Cascade providers close old descendants before reusing a slot;
  accelerator probes do not mutate it. Bar/history refresh replaces widget
  rows synchronously, and Links widgets copy their text. Organize Favorites
  dialog replacement only invalidates geometry and forgets overlays before
  resetting controls; teardown closes menus before releasing cache arrays
  and detaches bar items. No other asynchronous menu-label owner was found
  in this lane's Files/toolkit paths.
- Regression evidence: before the fix, both re-open tests report ASan
  heap-use-after-free in `strip_mnemonic`, reached through menu measurement;
  the cache test fails to navigate to `Folder 00/Child` after pinning all 24
  listings. Tests also cover rename/delete under nested cascades, simultaneous
  bar refresh, popup descendants, Links overflow and toolbar refresh, stale
  cleanup, reuse of released slots, and destruction while menus are open.
  Exact commands and final results are recorded in the worktree report
  `build/codex/fx-bc-fm1-report.md`. Final checks: deskui 26 tests PASS,
  generated API guide reproducibility PASS, nine i686 production translation
  units compile at the 4 KiB frame limit. File operations completes its
  behavioral checks and ABI passes 3676 contract checks, but both scripts
  fail at LeakSanitizer shutdown because sandbox ptrace access is unavailable.
  Their leak detection settings are unchanged; full passes need a lead rerun.

## Review 1119: Favorites bar depth fallback

The Resource Kit `wrkc20_3.htm` (Explorer Bars) and `wrkc06_3.htm`
(Organizing Favorites) were rechecked in the read-only Resource Kit tree.
They describe Favorites containing folders and subfolders, with their contents
accessible through Explorer. Microsoft's [Shell Links](https://learn.microsoft.com/en-us/windows/win32/shell/links)
also documents shortcuts to files and folders. Neither source specifies a
Favorites tree depth limit. The existing bar renderer stops recursion at
`DU_SUBMENU_DEPTH`, but activation previously marked that row expanded and
loaded an invisible listing. The local implementation decision is to keep the
bounded renderer and open that folder in Files at the limit, before allocating
a cache slot or recording expansion, as for cache exhaustion. This is a
CiukiOS fallback, not a claim about Windows 98's tree depth.

The regression creates `Favorites/L1/.../L17/Inside.lnk` and a further `L18`
folder. `test_files_explorer_bar_depth` fails against the committed bar code
at the assertion that L17 opens and its contents appear, then passes with the
fix. It uses the production controller, worker and toolkit with eight cache
slots still available. Row clicks, expand-glyph clicks, Enter, Right and
keypad + all open the folder without false expansion or an invisible pending
listing. It follows Inside to its target and opens L18 and its shortcut; the
parent still collapses and reopens in place. Two new toolkit frames were
visually reviewed and pinned (L17 selected, then its contents displayed);
incremental and full redraws match, and all 25 earlier frame hashes are
unchanged. Exact commands and results are in
`build/codex/fx-bc-fm1-report.md`. The full deskui suite passes all 27 tests,
including the separate depth regression, existing cache/reload regressions and
the Explorer harness with all 27 frame pins. ASan/UBSan remain enabled with
the harness's existing leak-detection setting.
The changed production translation unit (`apps/files/app.c`, including
`explorer_bars.inc`) also compiles for i686 with warnings as errors and the
4096-byte frame limit. The file-operations rerun completes its behavioral
checks and 81 UI frames, but both tests fail at LeakSanitizer shutdown with
the sandbox ptrace restriction; `detect_leaks=1` is unchanged. It still needs
a lead rerun on a host that permits LeakSanitizer tracing. No public header,
ABI record or vendored code changes in this round.

## Behaviour and decisions

### FM-10 menus (File, Edit, View, Go, Favorites, Tools, Help)

- **Tools menu restored.** fx-os-filesnav removed the Explorer Tools menu on the strength of a screenshot. RK-14 states that Map Network Drive is chosen from the Tools menu in Windows Explorer, so Explorer has seven menus: File, Edit, View, Go, Favorites, Tools, Help. The Find results window keeps its own five menus (File, Edit, View, Options, Help).
- **Tools contents:** Find ▸ (Files or Folders... F3, Computer..., People...), Map Network Drive..., Disconnect Network Drive..., Go to... (Ctrl+G, RK-keys). Go to focuses the Address Bar, which is how Windows 98 Explorer goes to a typed folder. **Recorded scope decision (round 2, lead's directive):** Synchronize (offline Web pages and files, an IE5 addition) and Find ▸ On the Internet stay out, as do the Channels bar and the Add Favorite subscription choices: CiukiOS has no offline-files/subscription store, no Active Channel (CDF) infrastructure and no Web search provider. Find People starts the existing Find People window (`files people:`); the desktop now accepts that one LAUNCH from Files (`apps/desktop/client.c`).
- **Cascading submenus.** Windows 98 menus cascade (View ▸ Toolbars, View ▸ Explorer Bar, Tools ▸ Find, Favorites ▸ folders). libdeskui gains `DU_ITEM_SUBMENU` and a per-window child provider (`du_ui.submenu`). The rules are: (round 2) up to `DU_SUBMENU_DEPTH` = 16 nested cascade levels below a drop-down or popup, kept as a stack in `du_ui.cascade[]`; the child opens on hover, Right, Enter or its mnemonic, beside the parent, or on the left when it would leave the window; Left and Esc close only the child; Right in a child moves to the next menu-bar menu; menu accelerators also reach children. The struct `du_menu_item` is unchanged. Round 2 replaces the round-1 single-child fields: `du_ui` gains `submenu`, `submenu_ctx`, `cascade[DU_SUBMENU_DEPTH]` (16-byte `struct du_cascade`: items, count, parent, item) and `cascades` after `key_wait`, with ABI-oracle rows in `tests/host/abi_layout_test.c` (i686 offsets 164116, 164120, 164124, 164380; size 164384). The provider receives the child's level; a provider called with `DU_SUBMENU_PROBE` (accelerator search) answers without I/O and without touching a list that is shown. `du_submenu_reload()` re-reads an open level when its children arrive asynchronously. A short labelled tool button (height at most icon + 8) draws its label to the right of the icon, as the Links toolbar does; taller buttons are unchanged.
- **View menu in Windows 98 order:** Toolbars ▸, Status Bar, Explorer Bar ▸, the five views, Arrange Icons, Line Up Icons, Refresh, Folder Options, then the existing File Types and Attributes column items. The CiukiOS-only "Open presentation" and "Explore presentation" items are gone from View: the Explorer Bar's All Folders and None choices and the File/context Explore command do the same job. The commands remain for the `--open`/`--explore` launch options.
- **Toolbars ▸** Standard Buttons, Address Bar, Links, then Text Labels (round 2 adds Links; see "Links toolbar" below). The Radio toolbar of Internet Explorer 5 is not offered: CiukiOS has no Internet radio service.
- **Explorer Bar ▸** Search, Favorites, History, All Folders, None.
  - Search opens Find Files or Folders: the Windows 98 Search bar is a web search page, and the Find dialog is the CiukiOS file search.
  - Choosing Favorites or History while that bar is shown closes it (RK-20).
  - Channels is not offered: there are no Active Channels (no CDF channel subscriptions in CiukiOS).
- **Edit menu in Windows 98 order:** Undo, then Cut, Copy, Paste, Paste Shortcut, Copy To Folder, Move To Folder, Select All, Invert Selection.

### FM-9 toolbar

- **Order:** Back, Forward and Up, then Map Drive and Disconnect, then Cut, Copy, Paste, Undo, Delete, Properties and Views.
- **Map Drive and Disconnect** show only when Folder Options' "Show Map Network Drive button in toolbar" is on. That setting is a Windows 98 advanced setting (RK-6, RK-14), off by default.
- **Network hook.** The two buttons, the matching Tools items and Find ▸ Computer call `files_app.network_command(app, FILES_NET_MAP | FILES_NET_DISCONNECT | FILES_NET_FIND_COMPUTER)`. While no network client is installed the hook is NULL and the buttons and items are disabled. Lane nw1 installs the hook in `apps/files/files.c` and connects it to its Map/Disconnect Network Drive dialogs. A negative result is shown as an error.
- **Text Labels off** gives icon-only 24 px buttons (plus the drop-down arrow) in a 26 px band. Windows 98 does the same when Toolbars ▸ Text Labels is cleared.
- **Persistence.** Text Labels, Map Drive and the Explorer Bar choice persist per user in the existing `CIUKNAV2` navigation record, as flag bits 4–7 (`FM_HIDE_LABELS`, `FM_SHOW_MAP_DRIVE`, `FM_BAR_FAVORITES`/`FM_BAR_HISTORY`). Older records stay readable. Unknown bits and the unused fourth bar value are rejected.

### FM-5 two-pane Explorer

The existing tree pane, Places, splitter, F6/Shift+F6, keypad `+`, `-` and `*` and the Open/Explore presentations remain. This lane adds:

- **Other Explorer Bars.** The left pane can show the Favorites or History bar instead of the folder tree.
- **F6 order:** contents, Places, tree or bar, Address Bar. Hidden panes are skipped.
- **Ctrl+G:** Go To (Address Bar).
- **Folder-tree I/O:** tree scans run only while the All Folders bar is shown.

### FM-17 multi-level Undo

- **Journal.** The shared journal (`/system/settings/files.undo`, used by Files windows and desktop folder windows) is now a stack, `CIUKUND2`, of at most `FM_UNDO_LEVELS` = 10 levels (KB-Q171296). Each level has a kind, a flags word (`FM_UNDO_RENAME`) and the existing entries with their stamps. Every level shares the size bound of the former one-level journal; the oldest levels go first.
- **Order.** Undo reverses the newest level and then removes it, so the next Undo reaches the level before (strict order, KB-Q171296). A successful inverse removes only its own level. A partly skipped inverse keeps it.
- **Stale levels.** A newest level whose objects changed, vanished or whose originals reappeared is refused (unchanged error codes) and dropped. Nothing is changed, and the earlier levels stay reachable.
- **Labels.** The Edit menu and the context menu say Undo Copy, Undo Move, Undo Delete or Undo Rename (XP-ref inference). The toolbar button stays "Undo".
- **What clears the history.** Roots (files or folders) answered "No" at their own replace or merge prompt changed nothing and keep the history. Round 2 fixes the review finding that a declined folder merge discarded it: the job now records that the root itself was declined (`fm_job.undo_declined`, set by `fm_job_answer` at depth 1), instead of treating every skipped folder root as a partial merge. A replacement, merge, kept source, failed job, dependent root or permanent delete has no inverse. It discards every earlier level, because an earlier level could name the object it replaced. Windows keeps those levels; CiukiOS keeps the safety rule recorded by G8 and fx-os-fileops.
- **Old journals.** A one-level `CIUKUNDO` journal from an older image is invalid and is never replayed. The journal is session-scoped and is reset at logon anyway (`fm_undo_session_start`); the next operation replaces it.

### FM-37 Favorites menu and folder

- **Menu:** Add to Favorites..., Organize Favorites..., Open Favorites Folder, Refresh Favorites, then the Favorites folder's subfolders (cascading) and shortcuts. Folders come first, then shortcuts, each in name order, as in the Windows 98 Favorites menu. Entries beyond the window height, or beyond the 24 kept for the top level, go to "More Favorites..." (the folder).
- **Every depth (round 2).** Subfolders cascade to `DU_SUBMENU_DEPTH` = 16 levels below the Favorites menu; a folder at the 16th level opens in Files. Each subfolder is listed when its cascade opens, by the scan worker through a side queue like thumbnails (`explorer_bars.inc`): the cascade shows the cached rows or "(Loading...)", and the result reloads the open level. The listing is read again each time the cascade opens, as Windows enumerates a menu when it pops up. A cascade with more entries than fit the window ends with "More..." (Windows 98 scrolls the menu instead); an empty folder shows "(Empty)".
- **Review fix (round 2).** Round 1 read the subfolders into the same 24-entry array as the top level, so with a full top level a populated folder showed "(Empty)". Subfolders now have their own on-demand cache (`FILES_FAVDIRS` listings of up to 256 entries; a truncated listing ends with "More..."), and the top level is sorted over everything listed before the first 24 are kept, with "More Favorites..." for the rest. The same capacity class was audited in the Favorites bar (256 rows, then "More..."), the Links toolbar (12 buttons, then the >> menu) and the History bar.
- **Folder:** the shared shell store (`sh_favorites_path`: `<USERPROFILE>/Favorites`, or `/Windows/Favorites`), as before.
- **Add Favorite dialog (round 2):** a form with the Name (the folder's by default), the "Create in" folder and OK, Cancel and Create in... . Create in... opens Browse for Folder over the Favorites folder, with Make New Folder and in-place rename (the same toolkit dialog as Copy To Folder), then returns to Add Favorite with the name kept. Windows 98 expands the same tree inside the dialog ("Create in <<"); here it is the separate Browse for Folder step, recorded as a layout deviation.
- **Name validation (review fix, round 2).** Round 1 cut the typed name to 63 bytes before checking it, so a 79-character name with ':' at position 71 created a truncated file. The whole name is now checked (`favorite_name_check`: Windows file-name rules through `fm_valid_name`, and `<name>.lnk` within the 255-byte VFS name limit); an invalid name keeps the dialog open with the reason. The whole name becomes the file name; only the 64-byte launch label is shortened, on a UTF-8 character boundary. Audit of the class: `fm_shortcut_named` no longer cuts a given title, and a "Shortcut to <label>" name never ends in a partial UTF-8 character; Organize Favorites' Rename and Create Folder validate the complete text the same way.
- **Favorites Explorer Bar (round 2, review 1119):** the top-level entries; a folder opens in place on a click and closes on a second click (PCPlus-98), listed on demand. A row at depth `DU_SUBMENU_DEPTH` (16, the seventeenth folder) opens its folder in Files instead of expanding beyond the renderer's depth limit; deeper contents remain accessible there. The same fallback applies when the listing cache is full. A shortcut opens on a click; Up/Down only move, Enter opens or toggles, and Right/keypad + expand or use the folder fallback.
- **Organize Favorites (round 2):** the Windows 98 dialog (RK-20: move, rename and delete favorites; create, move, rename and delete subfolders): the folder's list (folders first), Up One Level, Create Folder, Rename, Move to Folder... (Browse for Folder over Favorites), Delete (the Windows 98 Recycle Bin confirmation and policy) and Close. A double-click opens a subfolder. The Links folder cannot be renamed, moved or deleted (KB-179599). Because the toolkit shows one modal dialog at a time, each sub-dialog returns to Organize Favorites at the same folder and selection.

### Links toolbar (round 2)

View ▸ Toolbars ▸ Links shows a band under the Address Bar with the shortcuts and folders of `Favorites\Links` (Links-98), folders first and by name. A shortcut button opens it; a folder button drops down a menu of its contents, with cascades (KB-179232). Buttons that do not fit (or beyond 12) go to the >> menu at the right end (Internet Explorer 5, shipped with Windows 98 Second Edition). The choice persists per user as `FM_SHOW_LINKS` (bit 8) of the `CIUKNAV2/3` flags. Recorded deviation: Windows 98 shows Links by default beside the Address Bar in a rebar whose bands can be dragged; CiukiOS keeps it off by default and in its own row.

### History Explorer Bar (round 2)

- **Store.** The per-user navigation record becomes `CIUKNAV3`: after the folder views it holds up to `FM_VISITS` = 96 dated visits (time, folder or document, path), newest first, one per item and local day (a revisit the same day moves it to the front). Visits older than 20 days go (`FM_HISTORY_DAYS`, the Internet Options default "Days to keep pages in history"). `CIUKNAV1` and `CIUKNAV2` records still load. Folders are recorded when a navigation succeeds (in the worker and on the UI side with the same time); documents when Files opens them.
- **Grouping** (PCPlus-98, KB-196192, RK-20: "folders containing links for URLs visited in previous days and weeks"): Today, then the earlier days of this week by weekday name, then "Last Week", "2 Weeks Ago", "3 Weeks Ago". Weeks start on Monday (recorded decision). The groups are listed oldest first with Today last, as Internet Explorer lists them; Today is open at first. Inside a day, Internet Explorer groups items by site; every CiukiOS item is local, so a day holds one site named after the computer ("Computer", or the renamed Computer label), and inside it the folders and documents by name. A click opens or closes a group; a folder item opens the folder, a document opens through its association (and is recorded again).
- **Recorded deviations:** the History bar's View (by site, most visited, order visited today) and Search buttons of Internet Explorer 5 are not offered; deleting single History entries is not offered.

## Files changed

- `apps/libdeskui/deskui.h`, `apps/libdeskui/menu.c`: cascading submenus (round 2: nested levels, reload, probe).
- `apps/libdeskui/dialog.c`: `du_form_dialog` (round 2: a form without tabs for Add Favorite and Organize Favorites).
- `apps/libdeskui/widgets.c`: short labelled tool buttons draw the label beside the icon (round 2, Links toolbar).
- `apps/files/explorer_bars.inc` (round 2, new): Favorites subfolder cache and worker queue, cascades, Links toolbar, Favorites and History bars, Add Favorite and Organize Favorites dialogs.
- `apps/files/app.c`, `app.h`, `files.c`, `navigation.h`, `navigation.inc`: menus, Tools, toolbar, Explorer Bars, Favorites, Undo labels, Folder Options setting, network hook, Find People launch.
- `apps/files/operations.inc`, `operations.h`, `model.h`, `model.c`: multi-level Undo journal, `fm_shortcut_named`; round 2: declined roots keep the history (`undo_declined`), whole shortcut titles.
- `apps/files/navigation.h`, `navigation.inc` (round 2): `CIUKNAV3` dated History visits, `FM_SHOW_LINKS`, `fm_history_visit`, `fm_local_day`.
- `apps/desktop/client.c`: Files may launch `files people:`.
- Tests:
  - `tests/host/desktop/files_explorer_test.c` (new) and `files-explorer-goldens.json` (new); round 2 adds the full-top-level, depth, Add Favorite (whole names, Create in), Organize Favorites, Links toolbar and History bar cases and their frames;
  - `tests/host/desktop/files_wait.h` (round 2: the test wait also covers Favorites subfolder listings in flight);
  - `tests/host/desktop/file_operations_test.c` (multi-level Undo);
  - `files_navigation_test.c` (new flag validation, Add Favorite dialog; round 2: `CIUKNAV3` visits round trip, validation and expiry, `FM_SHOW_LINKS`, the Organize Favorites dialog);
  - `files_ui_test.c` and `files_search_test.c` (seven Explorer menus, View order);
  - `test_deskui.py` (new harness; Files, navigation, Properties and transfer frames re-pinned after review) and `transfers-goldens.json`;
  - `tests/suites/f2-desktop.json` (`files-qemu-t23` clicks View ▸ List at its new row);
  - `tests/host/abi_layout_test.c`.
- Start-up cost: the Map Drive/Disconnect icons load only when the buttons are first shown, so the default Files start-up still reads only the shared start-up atlas (`native_startup_test.c` budget unchanged).

## Evidence

The host commands, results and the frame review are in `build/codex/fx-bc-fm1.md`.
