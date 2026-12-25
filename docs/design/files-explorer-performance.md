# Files: folder changes, My Computer and compressed folders at Explorer speed (fx-explorerperf)

Directive `docs/directives/fx-explorerperf.md` (owner, 2026-11-30 11:55, on update upd12y: "My Computer lags
while loading, compressed folders open extremely slowly; nowhere near Windows Explorer"). Written 2026-11-30.
This record supersedes the filesperf2 lead decision "the history is written immediately"
(`docs/validation/fx-area-shell-filesperf.md`, round 2): the owner's directive asks for Explorer's behaviour,
which writes nothing to show a folder.

## Evidence (trial machine, boot 96, read in place)

`legacy/local/physical/unknown/net/boot-000096-cda2702e-7e4521c538bab24a.log` (never copied):

* `[files] folder ... click_to_rows_us`: My Computer 338,000 (6 rows, the window's first listing); ordinary
  folders 82,000-227,000; inside `RetroRobaCiuki.zip` (797 MB, 3,997 members) 2,922,000-5,864,000 for 1-13
  rows. `cached=0` on every line, also on the revisit of `C:\Games`.
* After every visit `[storage] barrier task=files#113 ... bytes=82944..90112` (12-45 ms): the 88 KB
  `files.navigation` record (25 typed addresses and 64 folder views at 1,040 bytes each, 96 history visits)
  written, synced and renamed one millisecond after the rows (filesperf2), and again by any later scan while
  dirty.
* `[supervisor] passes keep re-arming for 2305 ms` and `[sched] inherit from=storage-writer#15 to=files#113
  reason=drive` around each click inside the ZIP (the worker's I/O held the drive).
* `[desktop] slow-turn ms=287 top=ipc-message top_ms=259` as Files' window first showed and `ms=372 ...
  top_ms=325` as a DOS game started from Files; drags at 29-35 fps, input lag up to 156 ms.

## Sources

* Microsoft Learn, [IShellBrowser::GetViewStateStream](https://learn.microsoft.com/en-us/windows/win32/api/shobjidl_core/nf-shobjidl_core-ishellbrowser-getviewstatestream):
  "Use GetViewStateStream when the view is being created to read in the saved view state and also when the
  view is being closed to save any changes to the view state." and "Windows Explorer implements a most recently
  used (MRU) list of view streams that are stored on a per-user basis in the registry."
* Microsoft Learn, [IShellView::SaveViewState](https://learn.microsoft.com/en-us/windows/win32/api/shobjidl_core/nf-shobjidl_core-ishellview-saveviewstate):
  "Windows Explorer calls this method when it wants to save the view state for a view."
* Windows 2000 Professional Resource Kit, [Folder views](https://learn.microsoft.com/en-us/previous-versions/windows/it-pro/windows-2000-server/cc938898(v=technet.10)):
  "any change made to a folder's view is automatically saved when you close the folder".
* Microsoft Learn, [RegFlushKey](https://learn.microsoft.com/en-us/windows/win32/api/winreg/nf-winreg-regflushkey):
  "All modifications made to keys are visible to other processes without the need to flush them to disk" and
  "the registry has a 'lazy flush' mechanism that flushes registry modifications to disk at regular intervals".
  (NT registry; no Windows 9x text was found.)
* Microsoft Learn, [ITravelLog](https://learn.microsoft.com/en-us/windows/win32/api/shdeprecated/nn-shdeprecated-itravellog)
  ("a record of travel in the browser") and ReactOS `dll/win32/browseui/travellog.cpp` (an in-memory list per
  browser): Back/Forward are per window.
* Windows 98 Resource Kit (owner's media, `build/rskt`): `wrkgloss.htm`, "write-behind caching: Temporarily
  storing data in memory before it is written on disk for permanent storage"; `wrkc26_4.htm`, disk activity
  that is "the cache lazy writing".
* Microsoft KB 306531, How to manage compressed (zipped) folders in Windows XP
  ([mirror](https://ftp.zx.net.nz/pub/archive/ftp.microsoft.com/MISC/KB/en-us/306/531.HTM)): "A file that is
  moved from a compressed folder is automatically uncompressed"; the Extraction Wizard. Microsoft Support,
  [Zip and unzip files](https://support.microsoft.com/en-us/windows/zip-and-unzip-files-8d28fa72-f2f9-712f-67df-f80cf89fd4e5).
* ReactOS `dll/shellext/zipfldr` (CZipFolder.cpp, CZipEnumerator.cpp, zippidl.hpp): the archive stays open per
  folder object, but every enumeration walks the whole central directory with minizip and filters by prefix
  (`StrCmpNIW(tmp, prefix, cchPrefix)`), de-duplicating through a linear list; item IDs carry the sizes and
  DOS date. CiukiOS keeps the parsed tree instead (below): ReactOS is the model of what a folder shows, not of
  its cost.
* Opening a member (XP extracts it to a temporary folder and starts its program): no Microsoft page documents
  it. User reports (pcreview, 2007: a temp folder below `Local Settings\Temp`; Tom's Hardware, 2005: the copy
  is read-only) and a search snippet naming "Temporary Directory N for <archive>" are the only sources found;
  they are secondary and recorded as such.
* PKWARE [APPNOTE.TXT](https://pkware.cachefly.net/webdocs/casestudies/APPNOTE.TXT) 6.3.10: 4.3.6 (the Zip64
  record and locator immediately precede the end of central directory record), 4.3.12 (central header, 46 fixed
  bytes), 4.3.14/4.3.15 (Zip64 end record and its 20-byte locator), 4.3.16 (end record, 22 bytes and a comment
  of at most 65,535: within the last 65,557 bytes), 4.4.4 bit 11 (UTF-8 names), 4.5.3 (Zip64 extra field).
* Microsoft Learn, [SHCOLSTATE](https://learn.microsoft.com/en-us/windows/win32/api/shtypes/ne-shtypes-shcolstate)
  ("SHCOLSTATE_SLOW ... Will be slow to compute. Perform on a background thread."),
  [IShellFolder2::GetDefaultColumnState](https://learn.microsoft.com/en-us/windows/win32/api/shobjidl_core/nf-shobjidl_core-ishellfolder2-getdefaultcolumnstate)
  and [IExtractIconA::GetIconLocation](https://learn.microsoft.com/en-us/windows/win32/api/shlobj_core/nf-shlobj_core-iextracticona-geticonlocation)
  (GIL_ASYNC: "The default icon will be displayed in place of the final icon during the time that it takes for
  that final icon to be extracted"). No primary source says My Computer shows drives before their free space;
  the SHCOLSTATE contract is the model.

## Decisions and what changed

### 1. No write and no barrier for a visit (`apps/files/app.c`)

* A visit (folder click, Back/Forward/Up, address) changes the window's record in memory only: the address
  list, the dated History visit and the folders' views. The record is written when the window ends: the close
  no longer waits for it (the window leaves the screen at once) and `files_destroy`, which `files.c` calls when
  `du_run` returns after the window has closed, writes it behind; or at once, on the worker, when Folder Options
  change (`navigation_now`: settings every window reads). Toolbars, view mode, sort, column widths and the
  History of opened documents follow the window, as Explorer's view state does.
* Every Files settings write (record, icon positions) is written behind: the worker passes a VFS whose sync is
  a no-op (`scan_sync_behind`); the system cache's lazy writer stores it. Icon positions handed over with a
  navigation are written after its rows are published, never before.
* The worker no longer writes the record from the 1 s media scan (it did whenever the record was dirty).
* Behaviour change: a second Files window opened while the first is still open does not see the first
  window's newest visits in its address list and History until the first closes (Explorer's travel log and
  view state behave the same). Host frames, each viewed before and after: no per-visit save creates
  `C:\System\settings` any more (the `C:\System` listing has 7 objects instead of 8 and the folder tree one row
  fewer: `files-computer`, `files-cp1-system`, `files-cp2-new-folder`, `files-menu-file`, `fm1-links-folder`,
  `navigation-arrange`, `navigation-completion`, `navigation-manual-icons`), and the host fixtures' fake clock
  advances less, so a Modified column shows another minute digit (`files-band-details`, `files-cp3-renamed`,
  `files-multi-select`, `files-replace-prompt`, `files-sort-size-desc`, `files-system-details` and six English
  ZIP frames). Nineteen pins changed; no other pixel differs.
* Host tests that encoded the old contract were updated: `files_navigation_test.c` (the close returns at once;
  the views survive a reopen), `files_parity_test.inc` (the record is read after the window ends) and
  `files_ui_test.c` (the first media scan follows the first rows: one more USB key check).

### 2. Compressed folders (`apps/files/zip.c`, `zip_ui.inc`, `app.c`)

* Reads: the tail (the last 65,633 bytes: end record, comment, Zip64 locator and record) and the central
  directory it names, each with one sequential request; every central header minizip asks for afterwards is a
  copy from memory. Other small reads use one 128 KiB window; large ones go straight to the file. The member
  dates of a listing come from the central directory; the local headers are read only to extract (the old
  listing read every member's local header for its date: 3,997 scattered reads per click).
* The member index: a tree of path components (implied folders included), children sorted case-insensitively
  (ASCII, the comparison of Files' refusals), names in one pool; the reader's refusals are unchanged
  (encrypted, unsupported method, links, unsafe names, names equal but for case, a file named as a folder,
  damaged directory). It is kept per process (eight archives, 32 MiB) keyed by path, size, modification and
  change times and file number; refusals are kept too. A listing on the worker costs one stat when kept.
* A folder of a kept archive is shown on the UI thread at the click (`zip_adopt`, as the folder cache's
  adoption: the provider answers from memory only, `FILES_ZIP_MEMORY`), then the worker revalidates it; an
  unchanged archive repaints nothing (`same_listing` now compares namespace items).
* Opening a member extracts it on the worker to `<Temp>/Temporary Directory N for <archive>/<member path>`
  (N = 1..9: the first whose copy can be replaced) and opens the copy with its associated program
  (`shell_open`). The copy gets the member's date; it is written behind and never goes back into the archive.
  Not done: the copy is not made read-only (only a forum report says XP did; a read-only copy would also stop
  the next open from replacing it).
* Large member counts: the namespace listing's duplicate-name check (`collect_shell`) uses a hash of the names
  folded exactly as `compare()` folds them, instead of comparing each item with every earlier one.
* Extract All uses the same buffered reader (two reads for the central directory, then the members).

### 3. My Computer and folders

* The window's first listing publishes the drives without the free-space queries; the media scan submitted
  right after the rows fills Total Size and Free Space (SHCOLSTATE_SLOW). The first listing already read no
  AUTORUN.INF (fx-claude-fluid).
* The trial's revisits were never cached because the 1 s media scan reported any change of a drive's free
  space (every write to C:, including the per-visit save) as a label change and emptied the folder cache.
  `labels_refresh` now reports labels and free space separately; only a drive that came or went empties the
  cache, and a free-space change repaints the status bar and Computer's Details only.

### 4. The desktop's slow turns

* The `[desktop] slow-turn` record now names the message whose handling was the turn's largest stage:
  `message=0x<version><opcode> pid=<sender>`. The trial's 259 ms and 325 ms `ipc-message` turns cannot be
  attributed from the old record; the next trial log can. The compositor and present costs of a window drag
  belong to the deskaccel lane (round 1 of filesperf already recorded that ownership).

### 5. Records for the trial log

* `[files] folder pid=<pid> rows=<n> cached=<0|1> loading_shown=<0|1> click_to_rows_us=<us>` (unchanged
  format; the click time now includes the adoption). `cached=1` also for moves inside a kept archive.
* `[files] folder-io pid=<pid> rows=<n> revalidate=<0|1> worker_us=<us> list_us=<us> details_us=<us> lists=<n>
  entries=<n> stats=<n> opens=<n> read_bytes=<n> writes=<n> syncs=<n> renames=<n> mkdirs=<n> zip_members=<n>
  zip_cached=<0|1> zip_reads=<n> zip_read_bytes=<n> zip_build_us=<us>` after every folder change (first 64 of
  a window): writes, syncs, renames and mkdirs are 0 for a visit.
* `[files] settings-save pid=<pid> reason=<close|options|destroy> bytes=<n> writes=<n> syncs=0 renames=<n>
  error=<e>` and `[files] zip-open pid=<pid> error=<e> worker_us=<us>`.
* `[desktop] slow-turn ... message=0x<kind> pid=<pid>` (item 4).

## Observed, not changed

* Every listing calls `fm_registered_types`, which calls `du_file_icons_invalidate`: the whole file-icon cache is
  marked stale and program icons are extracted again after every visit (background reads of EXE resources).
  Windows refreshes its icon cache when an association changes (SHChangeNotify SHCNE_ASSOCCHANGED), not per
  folder. Changing it touches the association-refresh rule of fx-openwith; left to the lead.
* A single folder of more than 2,400 entries (plain or inside an archive) is not kept by the folder cache, so
  its revisit is a full listing; a 4,000-member archive folder reopens in about 240 ms (T23 model).

## T23 model and results (host twin `tests/host/desktop/files_explorerperf_test.c`)

Rates: CPU x32 (the f6-20 factor of `files_perf_test.c`), directory open 1 ms, 2 us per entry, cached read 40
us/KiB, committed write 11 ms, surface upload 7.46 ns/B; archive reads 19 ms per request (seek and rotation of
the T23's 2.5-inch disk, taken as the worst case) plus 93.4 us/KiB (10.7 MB/s, the trial's own launch-stage
records: files 2,576,916 bytes in 211 ms, dosbox 940,272 bytes in 75 ms); a drive call 0.1 ms. The owner's
archive is reproduced with its size (797 MB, sparse), member count (3,997) and folder sizes (4-10 rows).

| operation | trial before | twin after (T23 model, final run) | target |
|---|---|---|---|
| My Computer, the window's first listing | 338 ms | 90 ms (no free-space query, no AUTORUN.INF before the rows) | <= 100 ms |
| My Computer again | - | 18 ms | <= 100 ms |
| cold folder, 18 rows (DUKE3D) | 206 ms | 41 ms | <= 100 ms |
| cold folder, 200 rows | - | 47 ms | <= 100 ms |
| revisit after free-space changes | 82 ms, cached=0 | 9.5-15 ms, cached=1 | one frame (16.7 ms) |
| first open of the 797 MB / 3,997-member ZIP | 2,922-5,864 ms (every click) | 156 ms, 2 reads, 392 KiB | <= 500 ms |
| every move inside it (into folders, Up, Back, reopen) | 2,922-5,864 ms | 7-11 ms, at the click | one frame |
| Zip64 archive, first open / move | - | 89 ms / 9 ms | <= 500 ms / one frame |
| flat archive of 4,000 members, first open / reopen | - | 381 ms / 194 ms | <= 500 ms / one frame (GAP) |
| writes and syncs between a click and its rows | 88 KB + barrier after every click | 0 (24 folder-io records) | 0 |
| settings at the close | - | the window closes at once; one write (31 KiB) after it, syncs=0 | written behind |

The flat 4,000-row folder misses the one-frame goal: on its reopen the listing from the kept index costs 47 ms and
the first formatting of the 4,000 rows 48 ms (PHASE line; 5,192-byte namespace items, folders over 2,400 entries are
not kept by the folder cache). The owner's archive (folders of at most 13 rows) is within one frame.

## Round 2 (2026-11-30, lead decisions of 13:40)

Lead decisions on round 1: history, typed addresses and views written when the window ends (accepted); members
opened from a compressed folder extracted read-only (decision 2); copy and drag out of a ZIP implemented now on the
extract-to-Temp path, handed to the ordinary clipboard, Copy To and drag-and-drop paths (decision 3); settings
written behind without a sync (accepted). Round 2 items: a 4,000-row folder (archive or disk) redraws and revisits
in one frame (virtual list, incremental sort, no relayout per scroll); the file-icon cache is no longer emptied by
every listing; scrolling and keyboard movement in large folders at the frame rate.

### Sources (round 2)

* Microsoft Learn, [List-View Controls Overview, "Virtual List-View Style"](https://learn.microsoft.com/en-us/windows/win32/controls/list-view-controls-overview):
  a list view in owner-data mode (LVS_OWNERDATA) keeps no item data; it asks its owner for the items it displays
  (LVN_GETDISPINFO) and leaves the order to it (LVM_SORTITEMS is not supported in that mode).
* Microsoft Learn, [SHChangeNotify](https://learn.microsoft.com/en-us/windows/win32/api/shlobj_core/nf-shlobj_core-shchangenotify):
  SHCNE_ASSOCCHANGED ("A file type association has changed") is how the shell learns that its cached type icons are
  stale; SHCNE_UPDATEITEM / SHCNE_UPDATEIMAGE name one changed item or image. The shell refreshes its icon cache on
  those notifications, not per folder shown. Windows 98 Resource Kit (`build/rskt`, `wrkc26_4.htm`): the icon cache
  holds the types' icons.
* Microsoft KB 306531 ([mirror](https://ftp.zx.net.nz/pub/archive/ftp.microsoft.com/MISC/KB/en-us/306/531.HTM)):
  "A file that is moved from a compressed folder is automatically uncompressed" (copy and drag out of a compressed
  folder give ordinary files).
* Read-only opened copies (decision 2): no Microsoft page documents it. Secondary sources: a CodeProject forum
  report of the folders XP creates ("Temporary Directory # for blah.zip" below `Local Settings\Temp`,
  [forum.codeproject.com/post/425025](https://forum.codeproject.com/post/425025)); Tom's Hardware (2005, round 1:
  the copy is read-only); current user guides describing the same behaviour (the program opens the temporary copy,
  a save does not go back into the archive: [WPS](https://www.wps.com/office-quick-solution/document-file-issues/how-to-recover-a-word-document-saved-inside-a-zip-file/),
  [Dropbox forum](https://www.dropboxforum.com/discussions/101001013/i-only-seem-to-have-read-only-rights-to-my-files-on-the-win11-dropbox-app/764926/replies/765213)).
  They are secondary and recorded as such.
* Windows `DeleteFile` fails on a read-only file ("If the file is a read-only file, the function fails",
  [Microsoft Learn, DeleteFileA](https://learn.microsoft.com/en-us/windows/win32/api/fileapi/nf-fileapi-deletefilea));
  FAT keeps that attribute, so an opened copy is made writable again before the next open replaces it.

### Decisions and what changed (round 2)

1. **Compact namespace items** (`apps/files/model.h`, `model.c`). A `struct fm_shell_item` is 5,192 bytes; a
   4,000-member archive folder held 20 MB of them, copied them for each media scan and compared them at each
   revalidation. A listing now stores one record per item (`struct fm_shell_record`: text offsets into one pool, a
   text equal to one of the last two items' shared) and `fm_entry_shell` composes the item into a ring of four views
   (`struct fm_shell_views`); `fm_entry_shell_text` reads one text without composing. The ZIP provider fills its
   item field by field instead of clearing 5 KB per member. Callers that pass an item's field to a navigation copy
   it first (the navigation formats rows and composes other views).
2. **The folder cache keeps compressed folders and 4,000-row folders** (`app.c`, `app.h`): an archive folder is kept
   with its compact items (`files_cached_folder.shells`; `fm_navigate_adopt_shells`, `fm_history_adopt_shells`), and
   tried before rebuilding a folder from the kept member index; `FILES_FOLDER_CACHE_ENTRIES` 8,192 (2,400 before;
   about 400 bytes an entry with its kept rows, at most some 3.3 MB).
3. **Virtual list above 2,048 rows, archive folders included** (`app.c`). `FILES_LAZY_ROWS` 2,048 (4,096 before):
   the row pass of `files_update` cost about 2 us of T23 time per row at every click and key (6-8 ms of each key's
   frame in a 4,000-row folder); above the bound only the rows the list draws are formatted (LVN_GETDISPINFO
   model). A compressed folder's rows are keyed (`row_pass_key`: the row key and the item's type text) and kept like a
   folder's, with the item's icon. Folders of up to 2,048 rows keep the pass (at most about 4 ms; the 1,100-row
   `C:\WINDOWS\SYSTEM` contracts of the filesperf twin are unchanged). The other large-listing paths (fingerprinted
   relist, multi-turn merge, presorted refresh) keep the fx-bigfolders bound (`FILES_BIG_LISTING` 4,096).
4. **Incremental sort above 2,048 rows, archive folders included** (`FILES_SORT_ASYNC_ROWS`): a 4,000-row sort by
   Type was one step of 23-26 ms; it now runs in the existing sort task over several turns (8-16 ms each).
5. **Keyboard: the accelerator probe does no I/O** (`files_submenu`). Every key press runs
   `du_menu_accelerator`, which probes submenus with `DU_SUBMENU_PROBE` ("must not do I/O", deskui.h); Files built
   File > New and Send To for it, enumerating every HKCR extension: about 540 registry round trips per key, 60 ms of
   T23 time per arrow key in the twin with the registry service. The probe now gets no items for those two dynamic
   submenus (their items have no accelerators). This touches the menu provider of the fx-explorerkeys lane (one
   condition); the lead merges both.
6. **File-icon cache: scoped refreshes** (`apps/libdeskui/fileicon.c`, `deskui.h`, `operations.inc`,
   `folder_custom.inc`). `fm_registered_types` no longer calls `du_file_icons_invalidate` on every listing. It
   remembers each extension's registration (class and type name, read for the listing anyway) and, when one changed
   since a listing last saw it (an edit by another program), refreshes that type alone
   (`du_file_icons_invalidate_type`: the type's registered icon and the cached icons of files with that extension).
   A shortcut edited through Properties and a folder customised through Customize this Folder refresh that item only
   (`du_file_icons_invalidate_path`). Registrations Files itself changes (Open With, File Types) still refresh
   everything, as SHCNE_ASSOCCHANGED does. `struct du_file_icon_stats` gains `invalidations`, `scoped` and
   `scoped_entries`; `fm_association_changes()` counts registrations seen to change. Not observed: a DefaultIcon value
   edited by another program without a change of class or type name is seen at the next session (Windows needs
   SHCNE_ASSOCCHANGED for it too).
7. **Opened members read-only** (`zip.c`): the copy gets the read-only attribute with the member's date in one
   metadata call; the next open clears it (FAT refuses to delete a read-only file) and replaces the copy, or moves to
   the next Temp folder when the copy is in use.
8. **Copy, Copy To and drag out of a compressed folder** (`zip.c` `files_zip_stage`, new `zip_stage.inc`). The selected
   items (a folder with everything below it) are extracted in one pass over the central directory to
   `<Temp>/Temporary Directory N for <archive>/<folder>/<item>` as ordinary writable files with the members' dates
   (an earlier copy there is removed first, only inside that Temp folder; N is the first of 1..9 where that
   succeeds), on a thread of its own: a navigation (Ctrl+C, then a click on the destination) never cancels it. The
   paths then go to the file clipboard (Ctrl+C, Edit > Copy, the item's new Copy entry; a Paste in this window while
   the copy is being prepared waits for it), to Copy To Folder (the folder dialog, starting at the folder that holds
   the archive, then an ordinary copy job) or to the drag (`fm_drag_save`, then DESK_DRAG_BEGIN; the desktop starts it
   only while the button is held). The Copy toolbar button is enabled for a selection in a compressed folder; Cut,
   Delete and Paste stay disabled (the folder is read-only). Command-model changes: one line in `command()`, one in
   `drag_start()`, the toolbar flag, `popup_add` and the item popup (fx-explorerkeys lane: the lead merges both).
9. **Records**: `[files] zip-stage pid=<pid> purpose=<copy|copy-to|drag> items=<n> error=<e> worker_us=<us>` per
   request; the `[files] folder` / `folder-io` records are unchanged.

### T23 model, round 2 (twin `tests/host/desktop/files_explorerperf_test.c`, the registry service now answers HKCR)

| operation | round 1 | round 2 (six twin runs) | target |
|---|---|---|---|
| 4,000-member archive folder, revisit | 194-242 ms | 14.4-21.4 ms (cached=1; click 1.6-3.2, frame CPU 5.9-9.0, upload 7.0-7.2) | one frame (GAP in most runs) |
| 4,000-row disk folder, revisit | not kept (> 2,400 entries) | 15.6-20.0 ms (cached=1; same composition) | one frame (GAP in most runs) |
| 4,000 rows: Down / Up / Page Down / End / Home | 8-16 ms (eager pass) | 4.3-14.2 ms | one frame |
| 4,000 rows: wheel 3 rows / scroll to the end / redraw | 3-11 ms | 3.5-12.7 ms | one frame |
| 4,000 rows: Select All / a click | - | 6.6-8.2 / 4.4-8.8 ms | one frame |
| 4,000 rows: sort (Name either way, Type) | 14-26 ms in one step | 7.0-16.4 ms per turn, 9-16 turns | one frame per turn |
| 4,000 rows: type-ahead, per key | - | 4.6-15.8 ms | one frame |
| an arrow key with the registry service | 60 ms (HKCR enumerated per key) | 4.3-5.7 ms | one frame |
| first open of the 4,000-member flat archive | 381-469 ms | 207-269 ms | <= 500 ms |
| My Computer, window start | 84.7-90 ms (twin without a registry service) | 87.8-113.9 ms (registry service answering) | <= 100 ms (GAP in some runs) |
| icon cache refreshes in a whole run | every listing | 0 whole; 1 scoped (the one association edit) | changed entries only |

The revisits of 4,000-row folders sit at the one-frame bound: the click step is 1.6-3.2 ms, the rest is the frame
that repaints the whole list (render of about 4.3-5.4 ms of T23 CPU, the surface upload of about 239 kpx, 7.0-7.2
ms at 7.46 ns/B) and, in the twin, often the worker's revalidation result as well: the host worker answers within
the first turn and `same_listing` compares the 4,000 entries on the UI thread (some 5 ms of T23 time); on the T23
that answer comes after the directory read of 4,000 entries (8 ms or more), in a later frame. An 8-row folder after
a 4,000-row one pays the same repaint (13.9-17.2 ms). Runs vary by a few milliseconds (host CPU x 32).

## Round 3 (2026-11-30, lead decisions of 15:10)

Lead decisions on round 2: the 2,048-row virtual-list bound, the extracted copies left in Temp (as XP), the 3.3 MB
folder cache and the icon refresh scope (change notification or the next session) are accepted; the lead merges the
overlap with fx-explorerkeys. Round 3 items: a copy or drag out of a compressed folder as Windows XP does it (the
standard copy dialog with Cancel; a Paste or drop made before the extraction ends waits for it, delayed rendering,
instead of using the old clipboard; Cancel removes only the partial copies); the 4,000-row return trip compared on the
worker so the list is painted once; where a cold 4,000-row folder's 258-301 ms go, and what Explorer would not do.

### Sources (round 3)

* Microsoft Learn, [Clipboard Operations, "Delayed Rendering"](https://learn.microsoft.com/en-us/windows/win32/dataxchg/clipboard-operations):
  a window places a format with a NULL handle (SetClipboardData) and renders it only when a program asks for it; the
  system then sends the owner [WM_RENDERFORMAT](https://learn.microsoft.com/en-us/windows/win32/dataxchg/wm-renderformat)
  (the owner must not open the clipboard: the requester holds it); before the owner goes it gets
  [WM_RENDERALLFORMATS](https://learn.microsoft.com/en-us/windows/win32/dataxchg/wm-renderallformats) and must open the
  clipboard and check that it is still the owner before it writes.
* Microsoft Learn, [OleSetClipboard](https://learn.microsoft.com/en-us/windows/win32/api/ole2/nf-ole2-olesetclipboard):
  the formats of a data object put on the clipboard are offered with delayed rendering (the shell's data objects,
  XP's compressed folders included, render their files when asked).
* Microsoft Learn, [IDataObjectAsyncCapability](https://learn.microsoft.com/en-us/windows/win32/api/shldisp/nn-shldisp-idataobjectasynccapability)
  (formerly IAsyncOperation) and [Handling Shell Data Transfer Scenarios](https://learn.microsoft.com/en-us/windows/win32/shell/datascenarios):
  a drop target extracts a data object's data after IDropTarget::Drop, on its primary thread by default; a source that
  supports it lets the target extract on a background thread instead (a long extraction must not hold the target's UI).
* Microsoft Learn, [IProgressDialog](https://learn.microsoft.com/en-us/windows/win32/api/shlobj_core/nn-shlobj_core-iprogressdialog)
  (fx-extractprogress's source): the shell's copy progress dialog with Cancel (HasUserCancelled).
* Microsoft Learn, [SFVM_BACKGROUNDENUM](https://learn.microsoft.com/en-us/windows/win32/shell/sfvm-backgroundenum)
  (Windows 2000 and later): enumeration on a background thread is something a folder asks its view for; otherwise the
  view is filled when the folder's enumeration ends. Windows 98's view had no such message.
* Microsoft KB 306531 (round 1): a file taken out of a compressed folder is an uncompressed copy.

### Decisions and what changed (round 3)

1. **The copy dialog with Cancel** (`apps/files/zip_stage.inc`, `zip.c`). The extraction of a Copy, Copy To or drag
   reports the whole selection's files and bytes (the kept member index sums the sizes below each item) and each
   member's size (new optional `member` callback of `struct files_zip_progress`); the window shows the standard copy
   dialog (`fm_progress_dialog`, "Copying...", From: the folder inside the archive, To: the Temp folder) after the
   delay every copy waits (`progress_delay_ns`, one second), redrawn at most every 250 ms, with Cancel
   (`D_ZIP_STAGE` 7466). Cancel is polled before every member and every written chunk; `files_zip_stage` then removes
   only what that request created (every file it wrote, the unfinished one included, and every folder it made, newest
   first); earlier copies in other Temp folders, opened members and anything else in the Temp folder stay. A failure
   removes the same. Closing the window cancels a request in flight the same way.
2. **Delayed rendering of the clipboard** (`apps/files/clipboard.c`, `transfer.c`, `model.h`; libdeskui
   `du_clip_empty_if`). Ctrl+C in a compressed folder takes the clipboard at once (`fm_clipboard_promise`): CF_HDROP
   delayed (`du_clip_delay`), Preferred DropEffect copy and a registered marker, `FM_CLIP_PENDING` ("CiukiOS Delayed
   File Copy", the promise's token). Every reader (`fm_clipboard_load`) of a promise whose owner is still connected
   answers -EINPROGRESS without asking for the data and empties its list, so nothing pastes the previous clipboard:
   * another Files window's Paste (or clipboard drop) waits (`paste_wait_*`: the status bar says "Extracting...", the
     clipboard is asked again every 100 ms with one query) and pastes the files when they arrive; a later Paste
     replaces the wait; a withdrawn promise ends it with nothing pasted and no error;
   * the desktop's Paste waits in its copy job's "Preparing" phase (Cancel works; at most an hour; `folder.c`
     `transfer_prepare`); a Cancel there ends the job as cancelled (`transfer.c`: FM_CANCELLED, not an error);
   * the copy publishes its files in place of the promise (`fm_clipboard_publish`) only while the clipboard still
     holds it: DESK_CLIP_EMPTY carries the promise's sequence (`du_clip_empty_if`), atomic in the store, so a newer
     copy made meanwhile (here or elsewhere) is never overwritten (WM_RENDERALLFORMATS's "still the owner" check);
   * a cancelled or failed copy empties the clipboard it promised (`fm_clipboard_withdraw`); an owner that ends loses
     its delayed CF_HDROP in the desktop (clip_disconnect), which readers then see as an empty clipboard;
   * the Paste toolbar button and menus are enabled for a promise.
   Limitation: a program that asks for CF_HDROP itself during the extraction (a Win32 program, the clipboard viewer)
   gets the desktop's render request answered only when the files arrive; it waits up to the desktop's render limit
   (`DESK_CLIP_RENDER_NS`, 2 s) and then gets nothing, where Windows' WM_RENDERFORMAT waits for the owner.
3. **A drag begins at once and a drop made meanwhile waits** (`zip_stage.inc`, `transfer.c`, desktop `shell.c`,
   `shell.h`, `desktop.c`, `folder_async.inc`). The drag's data object is written as a promise ("P <token>",
   `fm_drag_save_pending`) and DESK_DRAG_BEGIN is sent with the button still held. The desktop's existing loading phase
   (fx-deskicons) reads the object again every 100 ms (`DESK_DRAG_RETRY_NS`; `fm_drag_load` answers -EINPROGRESS; a
   loop deadline wakes it; the per-read storage record is not logged for a promise). When the items arrive
   (`fm_drag_publish`) the drag starts with them; a release made meanwhile over the desktop is the drop, made at the
   release point (as fx-deskicons' early release), and over another Files window it is a DRAG_DROP with the copy effect
   (the target checks the point itself). A drag whose data object was a promise copies (source effects COPY): what
   comes out of a compressed folder is a copy (KB 306531). A cancelled or failed copy removes the object
   (`fm_drag_withdraw`) and the drag ends. The drag image appears when the items are ready.
4. **The return trip is compared on the worker** (`app.c`). The worker computes an identity print of every listing of
   256 rows or more (`listing_identity`: names, metadata, file types (interned pointers), namespace items and a
   compressed folder's item bytes, order-independent; about 6 ms of the T23's worker for 4,000 rows, never on the UI
   path). The print is kept with the shown listing and moves with it into and out of the folder cache. A revalidation
   compares the folder it read with it on the worker (`s->unchanged`); the UI thread then neither runs `same_listing`
   nor repaints: the publication marks the update `list_kept`, so `shadow_damage` does not force the list; the places
   panel is repainted only when its items change (`places_signature`); `background_publish` repaints the list only
   when the folder's background changed and otherwise keeps the picture shown (it repainted at every publication, also
   with no background at all). An unchanged
   4,000-row revalidation now leaves nothing to repaint (dirty 0, no update region).
5. **The cold 4,000-row folder** (`app.c` `scan_progress`, `model.c` `collect`; the twin). Measured: of the 258-301 ms
   the round-2 twin reported, some 200 ms were the twin itself: the host lists a directory with one `lstat` per entry
   (kernel time, multiplied by the CPU factor as T23 CPU) where the guest's FAT directory read returns each entry's
   metadata (`CIUKI_DIRENT_METADATA`, `vfs.c`) and the twin already charges every entry at the T23's directory rate.
   The twin now takes the host's own file-call time out of the CPU (its directory read is timed as a whole, then the
   entries are handed to the listing untimed) and prints the raw figure beside it. Of the rest, what Explorer would not
   do: a partial listing of the first 2,048 entries (copied, typed and sorted on the worker), painted, and the complete
   listing merged into it on the UI thread (14.6 ms and 11.8 ms of the T23's UI). Explorer shows a local folder when its
   enumeration ends (background enumeration is a folder's opt-in, SFVM_BACKGROUNDENUM). A partial listing is now
   published only once the read has taken longer than the Loading grace (`FILES_LOADING_GRACE_NS`, 100 ms; the clock is
   looked at every 512 entries: a positive answer of the progress callback means "not yet"); a slower read (CD, network,
   50,000 entries) still fills progressively, the Recycle Bin's partial listings are unchanged.
6. **Records**: `[files] zip-stage ... files=<n> bytes=<n> promise=<0|1> shown=<0|1>` (round-2 fields first);
   `[files] paste-wait pid=<pid> state=start` and `state=end error=<e> items=<n>`; `[files] folder-io ...` gains, at
   its end, `unchanged=<0|1>` (the worker found a revalidated listing unchanged: no comparison, no repaint on the UI)
   and `partials=<n>` (partial listings shown before the folder's rows; 0 for a folder read within the grace).

### T23 model, round 3 (twin `tests/host/desktop/files_explorerperf_test.c`, the corrected CPU model; the two final runs)

| operation | round 2 | round 3 | target |
|---|---|---|---|
| cold folder of 4,000 entries (disk) | 258-301 ms | 60.5-62.0 ms (raw 244-248: the host's per-entry stat); I/O 20.1, worker CPU 13.8, UI 26.6; no partial listing | <= 100 ms (reported) |
| 4,000-row revisit, T23 order (click and its frame; the worker's answer later) | 14.4-21.4 ms (answer often in the frame) | 15.6-16.0 ms disk, 16.2-17.0 ms archive | one frame (at the bound) |
| its revalidation's publication | some 5 ms compare + a second whole-list repaint | 1.2-2.8 ms, 0 px repainted, worker-compared (unchanged=1) | no second repaint |
| 4,000-row revisit, round-2 measurement (answer may share the click's frame) | 14.4-21.4 ms | 17.4-22.0 ms (host noise x32 around the bound) | one frame (GAP at the bound) |
| 4,000 rows: worst key, wheel, sort turn, type-ahead | 4.3-16.4 ms | 16.0 ms worst | one frame |
| My Computer, window start | 87.8-113.9 ms | 99.3 and 115.3 ms (84-115 over the round's runs) | <= 100 ms (GAP in some runs) |
| cold C:\ / 18 rows / 200 rows | 24 / 31-38 / 50 ms | 17.4 / 28.0 / 35.5 ms | <= 100 ms |
| owner's archive: first open / every move | 161-165 / 7.4-10.4 ms | 162.3 / 6.9-9.7 ms | <= 500 ms / one frame |
| flat 4,000-member archive / Zip64, first open | 207-269 / 89-95 ms | 219.1 / 92.0 ms | <= 500 ms |
| copy out of an archive (Ctrl+C, folder Copy + Paste, Copy To, drag) | delivered | delivered, all with the clipboard or drag promise | works as a folder |
| copy held mid-way: a reader / the dialog / a Paste elsewhere / Cancel / a drag | not possible | -EINPROGRESS / shown / waits, then pastes / partial copy removed, clipboard empty / begins at once | as XP |

The 4,000-row revisit's floor is the frame itself: the whole list's render (about 7 ms of the T23's CPU) and its upload
(239 kpx, 7.1 ms at 7.46 ns/B), toolkit and deskaccel work; the click is 1.5-4.4 ms.

## Round 4 (2026-11-30, lead decisions after round 3)

Lead decisions on round 3 (rule: follow Windows, no limits of our own): (1) Cancel removes what that request created in
Temp and the destination follows the ordinary copy engine's cancel rule (accepted: a cancelled extraction never reaches
the destination; the copy job that pastes or drops the copies is the ordinary engine with its own Cancel); (2) a reader
of a delayed clipboard format waits for its owner, with no 2 s limit of ours, the owner's end withdrawing the promise;
(3) a drag out of a compressed folder shows its image at once, can be dropped on any target, and extracts when the
target asks for the data, with the copy dialog; check whether XP offers only Copy; (4) the 100 ms partial-listing
threshold and (5) the twin's CPU correction are accepted (earlier figures restated below). Remaining items: the
4,000-row revisit at the frame bound (repaint and upload only what changed) and My Computer's 84-115 ms swing.

### Sources (round 4)

* Microsoft Learn, [WM_RENDERFORMAT](https://learn.microsoft.com/en-us/windows/win32/dataxchg/wm-renderformat): "Sent to
  the clipboard owner if it has delayed rendering a specific clipboard format"; "The clipboard owner must render data in
  the specified format"; "the clipboard owner must not open the clipboard before calling SetClipboardData" (the reader
  holds it open while it waits).
* Raymond Chen, [How can I wait more than 30 seconds for a delay-rendered clipboard format to become rendered?](https://devblogs.microsoft.com/oldnewthing/20220609-00/?p=106731)
  (The Old New Thing, 2022-06-09): "Thirty seconds is the longest the clipboard manager will wait for the clipboard data
  to be rendered"; "The timeout itself is embedded in the clipboard manager and is not configurable." That limit is for
  an owner that does not return from WM_RENDERFORMAT; an owner that answers is not waited for beyond its answer.
* Microsoft Learn, [IDataObject::GetData](https://learn.microsoft.com/en-us/windows/win32/api/objidl/nf-objidl-idataobject-getdata):
  "Called by a data consumer to obtain data from a source data object"; "The GetData method renders the data described
  in the specified FORMATETC structure and transfers it through the specified STGMEDIUM structure." and
  [OleGetClipboard](https://learn.microsoft.com/en-us/windows/win32/api/ole2/nf-ole2-olegetclipboard): the data object it
  returns "may forward calls as necessary to the original data object placed on the clipboard". A shell data object
  (XP's compressed folders) renders its files inside that call, for as long as the extraction takes.
* Microsoft KB 306531, How to manage compressed (zipped) folders in Windows XP
  ([mirror](https://ftp.zx.net.nz/pub/archive/ftp.microsoft.com/MISC/KB/en-us/306/531.HTM)): "Moving files and folders
  to or from compressed folders works the same as with normal uncompressed folders." and "A file that is moved from a
  compressed folder is automatically uncompressed." XP therefore does not limit a drag out of an archive to Copy: a Move
  takes the item out of the archive. No source found states the default effect of such a drag.
* Raymond Chen, [Why can't you drop directly onto a taskbar button?](https://devblogs.microsoft.com/oldnewthing/20041124-00/?p=37213)
  (2004-11-24): "You cannot drop an item onto a button on the taskbar"; "if you drag the item over a button without
  releasing the mouse button, the window will open after a moment, allowing you to drop the item inside the window."
* Microsoft Learn, LVM_REDRAWITEMS ("Forces a list-view control to redraw a range of items"): the ListView repaints
  the items that changed; SFVM_BACKGROUNDENUM (round 3): a local folder's view is shown when its enumeration ends.

### Decisions and what changed (round 4)

1. **A reader of a delayed format waits for its owner** (decision 2). Protocol (`apps/desktop/protocol.h`, `.c`; the
   store `apps/libdeskui/clipstore.c`; the desktop `apps/desktop/clipboard.c`):
   * `DESK_CLIP_RENDERING` (PUT flag 4): the owner's answer to RENDER that it renders the format asynchronously (no
     bytes, owner only, no OPEN, as RENDERED). The store marks the format; it stays delayed.
   * A GET of a format marked so has no deadline in the desktop (`clip_tick_locked`; the desktop's own local GET too)
     and the reader is told once with the new event `DESK_CLIP_WAIT` (kind 6: serial = its GET's, op GET, format). The
     reader's runtime then lifts its own 3 s reply limit: libdeskui `native_clip`, Win32 `u32_clip_rpc`
     (`sdk/win32/user32/system_clipboard.c`), the DOS window (`apps/dosbox/clipboard.c`) and NetSurf
     (`sdk/netsurf/port/nsfb_surface.c`).
   * The wait ends with the RENDERED data, a zero-byte RENDERED answer to a RENDERING format (a decline: the format is
     removed and the GET answers -ENOENT, as GetClipboardData returns NULL when the owner renders nothing), or the
     owner's end (`clip_disconnect` drops its delayed formats: -ENOENT). That is the only containment of an owner that
     has answered; an owner that sends no answer at all still meets `DESK_CLIP_RENDER_NS` (decision needed below).
   * Files (`apps/files/clipboard.c`): the promise's producer answers a RENDER of CF_HDROP with RENDERING
     (`du_clip_render_later`). When the copies are ready and the clipboard is held open (the waiting reader, as during
     WM_RENDERFORMAT), the files are rendered into it without opening it (`du_clip_render_put`); a cancel declines;
     the promise's marker (and, after a decline, the rest) is removed once the clipboard can be opened again
     (`fm_clipboard_finish`, retried every 100 ms by `zip_stage_tick`; it writes only while the sequence is still the
     one its own render left). Files windows and the desktop keep reading the marker and wait without a GET (round 3).
2. **A drag out of a compressed folder as XP's** (decision 3; `apps/files/zip_stage.inc`, `transfer.c`, `app.c`;
   `apps/desktop/shell.c`, `shell.h`, `folder.c`, `folder_async.inc`). The data object is a promise that names its
   items (`fm_drag_save_promise`: "P <token>", then "<D|F><archive path>/<member>"), written at the drag's start with
   nothing extracted. The desktop reads it (`fm_drag_load_promise`, `DESK_DRAG_PROMISED`), so the drag starts at once
   with its image and every target evaluates it as usual (copy only, below); hovering a taskbar button brings its
   window forward and a drop on the button shows Windows' message (unchanged). A drop on the desktop, a desktop folder
   or program icon, a Files window or a program window (WM_DROPFILES) asks the source for the data: `dnd_defer` sends
   DRAG_END with the effect (the source's `zip_drag_end` starts the extraction with the copy dialog, as XP's data object
   extracts in GetData); the drag ends on the screen and the desktop stays usable (`d->sh.dnd_render`: the object is
   read again every 100 ms in a short loading phase); when the copies replace the promise they are dropped at the
   release point on the target found there (a Files window gets DRAG_DROP with Copy, a program window DROP_FILES, the
   desktop and icons the copy job). A drag that ends without a drop removes the object and extracts nothing; Cancel in
   the copy dialog withdraws it and the desktop drops nothing; the source's end, or a new drag from the same source,
   ends the pending drop. Files targets evaluate a promise's items (`drag_data`) and read the copies again for the drop.
   The drag still offers only Copy: XP's Move out of an archive (KB 306531) deletes the item from the archive, and
   CiukiOS's compressed folders are read-only (decision needed below).
3. **The revisit repaints and uploads only what changed** (`apps/libdeskui/client.c` `split_region`). The 4,000-row
   revisit's list region was damaged as its bounding box, 239 kpx, of which 47 kpx changed (glyphs and icons; column
   gaps and the leading between text rows keep their pixels). A rendered region of 32 kpx or more is now damaged as
   the boxes around its changed columns and lines: column gaps of 3 px or more found in up to 8 sampled lines and then
   compared equal on every changed line (a line that changes inside a candidate refines it), each column's changed
   lines merged across up to 20 unchanged ones, at most as many boxes as the transmit ring holds beside the frame's
   other regions (12), else one box per column with the narrowest gaps merged; nothing is left out that was not
   compared equal, and the spans are copied after the analysis. The revisit's damage falls from 239 to 141 kpx, a
   type-ahead step in the same list from 217 to 0-33 kpx when few rows change. Smaller regions keep their exact single box. Host test:
   `update_regions_test.c` `damage_split` (every changed pixel inside a box, surface equal to the back buffer, at most
   14 boxes).
4. **My Computer's first paint waits for its rows** (`apps/files/app.c` `files_setup`, `files_service`; libdeskui
   `du_ui.paint_hold`, appended last). The 84-115 ms swing was a race on the window's first frame: when it came before
   the worker's first listing (most runs), the window was painted with no rows (395 kpx), then the publication (13-17
   ms) repainted 346 kpx; when the listing came first, one frame (83 ms). Explorer shows a local folder when its
   enumeration ends and the desktop keeps a launched window off the screen until its first frame
   (`desk_client_pending`), so the first paint now waits for the first listing (or a message box), at most the Loading
   grace (100 ms, after which the Loading state is painted as before); `du_window_wait` wakes at the hold's end.
5. **Records**: `[desktop] drag-render state=request kind=<k> effect=<e> items=<n>`, `state=drop kind=<k> performed=<e>`,
   `state=withdrawn error=<e>`; the Files `zip-stage purpose=drag` record now comes at the drop (none for a drag that
   was not dropped).

### Earlier figures with the corrected twin CPU model (decision 5)

Round 3 took the host's own file-call time out of the twin's T23 CPU (`io_count.host_ns`). The rounds 1 and 2 figures
above were measured without that correction. Restated by subtracting the same operation's correction (the twin's
`raw_ms - first_ms` for that operation, median of the round-4 runs below) from the figure reported then:

| operation | as reported (uncorrected) | correction (host file calls x32) | restated |
|---|---|---|---|
| My Computer, window start (round 1 / round 2) | 90 / 87.8-113.9 ms | 4.1 ms | 85.9 / 83.7-109.8 ms (the upper half is the first-paint race of round 4, item 4) |
| My Computer again (round 1) | 18 ms | 0.9 ms | 17.1 ms |
| cold C:\ (round 2) | 24 ms | 1.3 ms | 22.7 ms |
| cold folder, 18 rows (round 1 / round 2) | 41 / 31-38 ms | 3.5 ms | 37.5 / 27.5-34.5 ms |
| cold folder, 200 rows (round 1 / round 2) | 47 / 50 ms | 13.1 ms | 33.9 / 36.9 ms |
| cold folder, 4,000 entries (round 2) | 258-301 ms | 187.2 ms | 70.8-113.8 ms (round 3 then removed the partial listing: 60.5-62.0) |
| first open of the owner's archive (round 1 / round 2) | 156 / 161-165 ms | 0.5 ms | 155.5 / 160.5-164.5 ms |
| Zip64 archive, first open (round 1 / round 2) | 89 / 89-95 ms | 0.7 ms | 88.3 / 88.3-94.3 ms |
| flat 4,000-member archive, first open (round 1 / round 2) | 381 / 207-269 ms | 0.6 ms | 380.4 / 206.4-268.4 ms |
| revisits, moves inside archives, keys, wheel, sorts (rounds 1-2) | as above | 0 (no file call on the UI path) | unchanged |

### T23 model, round 4 (twin `tests/host/desktop/files_explorerperf_test.c`, final runs)

Three final runs (`build/codex/runs/r4-final/twin1-3.out`), plus the A/B runs of the same session for the split (split
off: the round-3 code path) and the first-paint hold (before: the round-3 code). The host ran other lanes' suites
(load 2-3): every CPU millisecond is a host microsecond x32, so single turns swing by several milliseconds.

| operation | round 3 | round 4 | target | status |
|---|---|---|---|---|
| My Computer, window start | 99.3 / 115.3 ms (84-115 over the round) | 87.2-88.7 ms (83.3-92.4 over 15 runs this round); before the change, same session: 102.3-112.4 (the race lost) and 83.0 (won) | <= 100 ms | met |
| 4,000-row revisit, T23 order (click and its frame) | 15.6-17.0 ms | 12.7-14.4 ms (same session without the split: 15.2-17.0) | one frame | met |
| its frame's damage | 239 kpx (7.1 ms upload) | 141 kpx (4.2 ms); render 5.1-5.4 ms, present 3.0-3.3 ms (+1.3 for the analysis) | changed parts only | met |
| 4,000-row revisit, round-2 measurement (the click's own turn as the twin counts it) | 17.4-22.0 ms | 16.9-22.9 ms (frame CPU 8.2-14.0 across runs: host noise) | one frame | GAP at the bound (noise) |
| type-ahead step in the 4,000-row list, damage | 217 kpx | 0-33 kpx when few rows change, 197-200 kpx when every visible row does | changed parts only | met |
| 4,000 rows: worst key, wheel, sort turn, type-ahead | 16.0 ms | 13.2 ms (two runs); 79.9 ms once for "redraw the window" (one turn preempted on the host: the same step is 5.5-6.5 ms in every other run) | one frame | met (one host outlier) |
| revisits of C:\Games / DUKE3D | 13.4 / 15.6 ms (this session) | 10.8-11.6 / 11.9-12.2 ms (smaller damage) | one frame | met |
| cold C:\ / 18 rows / 200 rows / 4,000 entries | 17.4 / 28.0 / 35.5 / 60.5-62.0 ms | 17.3-18.2 / 26.7-28.9 / 34.2-36.3 / 53.7-58.2 ms | <= 100 ms | met |
| owner's archive: first open / every move | 162.3 / 6.9-9.7 ms | 160.2-162.9 / at most 9.4 ms | <= 500 ms / one frame | met |
| flat 4,000-member / Zip64 archive, first open | 219.1 / 92.0 ms | 205.8-214.3 / 88.8-90.1 ms | <= 500 ms | met |
| drag out of an archive | begins at once, extraction at the drag's start, image when ready | image at once, nothing extracted until the drop, the drop's copy dialog, copies at the release point (desktop, Files, WM_DROPFILES) | as XP | met |
| a program reading the promised CF_HDROP | 2 s, then nothing | waits for the files (RENDERING/WAIT), declined on Cancel, -ENOENT if the owner ends | as Windows | met |

## Round 5 (2026-11-30, lead decisions after round 4)

Lead decisions on round 4 (rule: follow Windows, no limits of our own): (1) compressed folders become writable as
Windows XP's are (move out, delete, rename, drag or paste into an archive, New > and Send To > Compressed (zipped)
Folder, with the copy progress dialog and Cancel; reuse what exists; writes to a temporary file beside the archive,
replaced only when complete; every structure from PKWARE's APPNOTE); (2) an owner that never answers a render request
is waited for as long as Windows waits, the requesters' limits raised accordingly, the runtimes declining explicitly;
(3) the 100 ms first-paint hold is accepted. Remaining items: a native reader that waits must not fail with -ENOMEM
after 1,024 queued messages (follow Windows); a Win32 unit test for the WAIT event; `tests.host.desktop.test_desktop`.

### Sources (round 5)

* Microsoft KB 306531, How to manage compressed (zipped) folders in Windows XP (rounds 1 and 4,
  [mirror](https://ftp.zx.net.nz/pub/archive/ftp.microsoft.com/MISC/KB/en-us/306/531.HTM); the mirror refused
  connections on 2026-11-30, the quotes are those recorded in rounds 1 and 4): "Moving files and folders to or from
  compressed folders works the same as with normal uncompressed folders."; "A file that is moved from a compressed
  folder is automatically uncompressed."
* PCstats, [Windows XP tips, tip 23](https://www.pcstats.com/articles/1494/10.html): "right click on the item you wish to
  compress and choose 'send to\compressed (zipped) folder.'"; "This will create a new compressed folder in the same
  location as the original file or folder."
* Microsoft Platform SDK, "Extending the New Submenu", as quoted on microsoft.public.win98.shell (2000,
  [thread](https://groups.google.com/g/microsoft.public.win98.shell/c/-Y3H8BZBiic)): "Include a ShellNew subkey under the
  file extension key."; Data: "Creates a file containing specified data. Data is a REG_BINARY value with the file's
  data." WinHelpOnline ([zipfldr fix](https://www.winhelponline.com/xp/zipfldr.htm), read through a search summary: the
  page refuses automated fetches) lists a missing "Compressed (zipped) Folder" New-menu entry as a symptom of a broken ZIP
  association, so XP's New menu has it.
* PKWARE [APPNOTE.TXT](https://pkware.cachefly.net/webdocs/casestudies/APPNOTE.TXT) 6.3.10, for every record written:
  4.3.7 local file header, 4.3.12 central directory header, 4.3.14 Zip64 end of central directory record, 4.3.15 its
  locator, 4.3.16 end of central directory record; 4.4.1.4 (0xFFFF/0xFFFFFFFF stand for a Zip64 value); 4.4.2/4.4.3
  version made by / needed (1.0, 2.0 folder or deflate, 4.5 Zip64); 4.4.4 general purpose flags (bit 3 data descriptor,
  bit 11 UTF-8 names); 4.4.5 method 8; 4.4.6 MS-DOS date and time; 4.4.7 CRC-32; 4.4.15 external attributes; 4.4.17
  forward slashes, a folder's name ending in '/'; 4.5.3 Zip64 extended information (local header: both sizes; central:
  only the fields that overflow, in order); 4.6.9 Info-ZIP Unicode Path (dropped on a rename). The Info-ZIP extended
  timestamp 0x5455 (Info-ZIP extrafld.txt, listed among APPNOTE 4.6's third-party fields) holds an added file's UTC time.
* zlib 1.3.1 deflate (RFC 1951), the pinned tarball's `deflate.c`/`trees.c` (`sdk/libzip/UPSTREAM.md`).
* Microsoft Learn, [Handling Shell Data Transfer Scenarios](https://learn.microsoft.com/en-us/windows/win32/shell/datascenarios)
  (round 3): a target that copies the data of a move tells the source, which then deletes the originals
  (delete-on-paste; unoptimized move).
* Raymond Chen, [How can I wait more than 30 seconds for a delay-rendered clipboard format to become rendered?](https://devblogs.microsoft.com/oldnewthing/20220609-00/?p=106731)
  (2022-06-09): "Thirty seconds is the longest the clipboard manager will wait for the clipboard data to be rendered."
* Microsoft Learn, [PostMessageA](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-postmessagea):
  "A message queue can contain at most 10,000 messages."; the limit is the registry value USERPostMessageLimit ("The
  minimum acceptable value is 4000."); "GetLastError returns ERROR_NOT_ENOUGH_QUOTA when the limit is hit."
* Microsoft Learn, [SendMessage](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-sendmessage):
  "the sending thread will process incoming nonqueued messages while waiting for its message to be processed."
* Microsoft Learn, [WM_RENDERFORMAT](https://learn.microsoft.com/en-us/windows/win32/dataxchg/wm-renderformat): the owner
  "must render data in the specified format and place it on the clipboard by calling the SetClipboardData function."
* Raymond Chen, The Old New Thing, [2011-12-19](https://devblogs.microsoft.com/oldnewthing/20111219-00/?p=8863) and
  [2013-05-23](https://devblogs.microsoft.com/oldnewthing/20130523-00/?p=4273): WM_MOUSEMOVE, WM_TIMER and WM_PAINT are
  generated on demand when the queue is asked for a message; their coalescing is part of that generation.

### Decisions and what changed (round 5)

1. **The ZIP writer** (`apps/files/zip_write.inc`, included by `zip.c`; `files_zip_update` in `zip.h`). One edit of an
   archive: members removed with everything below them, one member or folder renamed, a new folder, files and folders
   added from disk (deflated), optionally moving the sources (they go once the archive holding them is on the disk) or
   creating the archive. Only an archive the reader accepts is rewritten (the kept index's refusals). The writer reads
   the end records and the central directory itself (APPNOTE above); a kept member's compressed bytes are copied as
   they are (no recompression) under a new local header (its descriptor bit cleared, its local extra field kept minus
   0x0001, minus 0x7075 when renamed) and a central record from the original one. The archive is written to
   `<folder>/~ZWnnnnn.TMP` (exclusive create), synced, then replaces the archive in one rename (POSIX rename replaces
   atomically; CiukiOS does it in one FAT transaction, FAT_TX_RENAME_REPLACE, `apps/registry/restart_work.c`); any
   failure or Cancel removes the temporary file and leaves the archive byte for byte as it was. A folder that held only
   removed members stays as its own record (Explorer does not take the folder away). Name clashes: a file is -EEXIST
   with the name (the window asks Explorer's replace question; Yes runs it again replacing every clashing file of the
   request), a folder merges, a file over a folder -EISDIR, a folder over a file -ENOTDIR; the archive into itself
   -EINVAL. Zip64 records are written only when a count, size or offset needs them.
2. **Files' window** (`apps/files/zip_edit.inc`; hooks in `app.c`): Delete (the permanent delete's confirmation: an
   archive has no Recycle Bin), Rename in place, New Folder (named in place), Paste and drops into the shown folder of
   the archive or onto one of its folders, drops onto a `.zip` icon (its root), Send To > Compressed (zipped) Folder
   (built-in target 6; a new archive beside the selection named after its first item, a file without its extension,
   "(2)" when taken; selected afterwards), Cut and Shift-drag out. Each change runs on its own thread with the standard
   progress dialog after the copy's delay, and Cancel. A plain drag out of an archive still copies (no source states
   XP's default; decision below); Shift moves.
3. **Moving out: delete-on-paste.** A Cut (Preferred DropEffect Move on the clipboard promise) or a Shift-drag out hands
   the target extracted copies in Temp, as round 2's Copy. The target's move takes them; their disappearance is the
   paste-succeeded notification: the window that made them watches them (every 500 ms, at most 32 stats a period on its
   UI thread) and removes the members whose copies were taken, in one rewrite once nothing changed for a period. A target that only copies leaves the copies and the
   members stay. The window must stay open until then (decision below).
4. **New > Compressed (zipped) Folder**: `apps/w32srv/defaults.c` seeds `HKCR\.zip\ShellNew` `Data` (REG_BINARY) with the
   22-byte end of central directory record (an empty archive), once per hive (its own component marker); Files' New menu
   already reads ShellNew Data (`fm_shellnew_ex`), so it creates "New Compressed (zipped) Folder.zip", named in place.
5. **Clipboard: 30 s, as Windows** (`apps/desktop/protocol.h`): `DESK_CLIP_RENDER_NS` 2 s to 30 s; requesters keep 3 s
   (`DESK_CLIP_REPLY_NS`) for what the desktop answers at once and wait `DESK_CLIP_GET_REPLY_NS` (33 s) for a GET or an
   owner-display request (libdeskui, Win32 USER, the DOS window, NetSurf). The runtimes that own delayed formats decline
   explicitly: libdeskui's `du_clip_event` declines (zero-byte RENDERED PUT) when the producer returns without data or
   RENDERING, and Win32 USER when WM_RENDERFORMAT returns without SetClipboardData of the format (or the owner window
   is gone). The DOS window and NetSurf never delay a format, so no RENDER reaches them.
6. **A native reader that waits** (`apps/libdeskui/client.c` `native_clip`): it answers the messages sent to it during
   the wait (RENDER through the producer, one nested call; PING; DESTROY), queues the posted ones up to Windows' 10,000
   (`CLIP_SAVED_MAX`), drops (and counts, `du_clip_dropped`) any beyond it as PostMessage refuses them, never failing the
   call (the 1,024 limit and its -ENOMEM are gone), and keeps a window's consecutive pointer motions as the latest one.
7. **Tests.** `tests/host/zip/test_zipwrite.py` (the engine with Python's zipfile as an independent reader), the twin's
   round-5 scenarios (`files_explorerperf_test.c` `zip_round5_checks`), `tests/host/desktop/clipwait_test.c`
   (`test_deskui.test_clipboard_wait`), the USER test `test_clip_render_waits` (WAIT, a silent owner's 30 s, a
   WM_RENDERFORMAT that renders nothing), the desktop's 29 s/30 s check (`clipboard_desktop_test.c`).

### Costs (round 5)

A change rewrites the whole archive, as the directive's safety rule requires (the original is never modified in
place). On the host the engine's CPU for deleting one member is 13 ms for 4,000 members and 228 ms for 70,000
(`test_zipwrite`); the rest is I/O. With the twin's disk model (93.4 us/KB, 19 ms per request) a change to the owner's
797 MB archive reads and writes it once: about 2 x 797,000 KB x 93.4 us, some 150 s on the T23, under the progress
dialog with Cancel (the archive unchanged when cancelled). A change to an archive of a few megabytes takes well under
a second. Adding files costs zlib's deflate (level 6) on top.

## Round 6 (2026-11-30, lead decisions after round 5; finished by the lead)

The lane stopped at its account's weekly limit with most of the round written; the lead finished it (owner,
2026-11-30: "finish them yourself, without lanes"): the build and test fixes, the drag between folders of one archive
and the drop on a `.zip` icon of the desktop are the lead's.

### Sources (round 6)

- PKWARE APPNOTE.TXT: 4.4.4 general purpose flag bit 11 (UTF-8 names) and Appendix D (the code page of names without
  it: IBM 437); 4.4.6 MS-DOS date and time; 6.1 traditional PKWARE encryption (6.1.3 the 12-byte header, 6.1.5 and
  6.1.6 the keys and the stream).
- Microsoft KB 306531, "How to use compressed (zipped) folders in Windows XP": File > Add a Password, Remove Password,
  Password Needed, moving and copying items in and out of a compressed folder as with any folder.
- SHFILEOPSTRUCT / SHFileOperation, FOF_ALLOWUNDO: Explorer's Undo records the shell's file operations; a compressed
  folder's own namespace changes are not among them, so Windows XP offers no Undo for an archive change.
- Win32 clipboard, delayed rendering (WM_RENDERFORMAT): a format whose owner renders nothing stays listed.

### Decisions and what changed (round 6)

- Names written into an archive use the OEM code page 437 when every character is in it (Windows XP and DOS PKUNZIP
  read them), else UTF-8 with bit 11; reading keeps both (`apps/files/zip_names.inc`).
- Explorer's replace question is asked per item inside the change, with Yes, Yes to All, No and Cancel ("Confirm
  Folder Replace": Yes merges, the files inside asked one by one); the delete question uses the Windows terms
  ("Confirm File Delete", "Confirm Folder Delete", "Confirm Multiple File Delete"), our own wording.
- A declined delayed render keeps the format listed; the next request asks the owner again (`clipstore.c`).
- File > Add a Password protects every file of the archive with the traditional PKWARE encryption; Remove Password
  removes it; a protected member asks Password Needed when it is opened, copied out or extracted, and the password is
  kept for the session as Windows XP does. Random header bytes come from `getentropy`.
- A small addition to a large archive is appended (`zw_append`): when the new members, the new central directory and
  the end record fit one write of the volume, they are written in that one write after the old data, and the old bytes
  never change; otherwise, and for every change that is not a pure addition (a removal, a rename, a move, a replace),
  the archive is rewritten beside itself and replaced by one rename as in round 5. Host twin:
  adding one file to a 4,000-member archive reads 4 times and writes once, against 8,004 reads and 9 writes for the
  rewrite.
- Archive changes record no Undo, as in Windows XP (SHFileOperation's FOF_ALLOWUNDO does not cover a compressed
  folder's namespace).
- A drag between folders of the same archive in its window moves the members in one rewrite (Ctrl: copies them), the
  compressed bytes as they are, with nothing extracted; a folder cannot go into itself or into its own folder. The
  desktop delivers such a drop to the window directly (it needs no data), and the window withdraws the drag's promise.
- A `.zip` icon on the desktop takes dropped items as a folder does (a move on its volume, Ctrl a copy, no shortcut).
  The desktop hands them to Files (`files --zip-drop=<c|m>:@<manifest>:<archive>`, the selection handoff Copy To and
  Send To use): a Files window opens on the archive's folder with the archive selected, and the items are compressed
  into it with the progress dialog and the replace question. Windows XP's desktop compresses them in the desktop
  process itself; CiukiOS's desktop does not link the ZIP writer, so a Files window shows the operation.

### Verification (round 6)

`tests.host.zip.test_zipwrite` (encryption, append, OEM names, relocate, replace answers), `tests.host.zip.test_zipindex`
(a protected archive is listed), `tests.host.desktop.test_files_explorerperf` (the T23 twin, 0 failures, with the drag
inside an archive and `--zip-drop`), `tests.host.desktop.test_system_clipboard`, `tests.host.desktop.test_window_model`
(the `.zip` icon drop target), and the i686 compiles of every touched file with the 4 KiB frame limit.

## Round 7 (2026-12-01): a Files window in one process, as Explorer (fx-filesresident)

Owner decision, 2026-12-01 12:41, on update upd12z: "sì, procedi anche con la B": Files stays in memory after its
first window, and every new folder window opens as a window of that same program, as Windows 98's Explorer does.
The lead implements it alone (owner, 2026-11-30: "finiscili tu, senza lane"); no teammate review was available.

### Evidence (trial machine, upd12z, boot 99, read in place)

The owner's Files open measured 925 ms from the click to the window on screen (`[desktop] first-frame`):

- 297 ms process: spawn and loading of the 2.7 MB ELF (241 ms);
- 401 ms first paint: toolkit setup 308 ms (widgets 59, of which the toolbar 50; folder scan 39; folder worker 113),
  render 71 ms, copy 19 ms;
- 226 ms present, 206 ms of them the open animation's preparation (fx-animprep, `docs/design/desktop-acceleration.md`).

### Sources (round 7)

- Raymond Chen, The Old New Thing, 2011-03-25 (devblogs.microsoft.com/oldnewthing/20110325-00/?p=11133): "When you
  open an Explorer window, the request is handed off to a running copy of Explorer, and the copy of Explorer you
  launched exits"; Explorer is "a single-instance program (well, limited-instance)".
- ReactOS `dll/win32/browseui/desktopipc.cpp` (master, read 2026-12-01): `SHCreateFromDesktop` finds the running
  desktop process (`FindShellProxy`: `GetShellWindow()`, else the "Proxy Desktop" window), packs the folder and flags
  into shared memory (`SHAllocShared`) and posts `WM_EXPLORER_OPEN_NEW_WINDOW`; the receiver (`SHOnCWMCommandLine`)
  calls `SHOpenFolderWindow`, which starts one thread per window (`CreateThread(..., BrowserThreadProc, ...)`), each
  with its own message loop (`ExplorerMessageLoop`).
- Microsoft, Windows 2000 Registry Reference, DesktopProcess (learn.microsoft.com, cc938262): "All of the components of
  Windows Explorer (Explorer, Desktop, and Taskbar) run as separate threads in a single, multithreaded process called
  Explorer.exe."

### Decisions and what changed (round 7)

1. **Hand-off through the desktop (protocol.h `FOLDER_WINDOW`, inherited connections).** CiukiOS's desktop does
   not link Files, so the resident process is Files itself and the desktop is the hand-off point, where Windows has
   the desktop process. The kernel passes surfaces and anonymous pipe ends in a message, never a message endpoint
   (`channel.c pipe_attachment`, the attachment row of `user-security-kernel.md`). The first design sent channel ends
   both ways; QEMU case `acc-files-resident` showed the first window losing its connection (`EBADF` on the offer).
   So the connections are inherited instead. When a folder-window launch of the ordinary desktop finds no
   resident Files and no power sequence is running, the desktop starts that Files with its host connection as fd 4
   and `DESK_FILES_SPARES` (8) window channels from fd 5, through the ordinary spawn mappings, and tells it with
   `--host-fds=4,5,8` (`desktop.c launch_files_host_spawn`). The gate scenarios and the host harnesses launch
   synchronously, without the launcher worker, and keep one process a window. The desktop keeps its end of the host connection
   (`d->files_host_fd`) and of the spares (`d->files_spare`), all counted against its descriptor budget. It takes no
   client slot for the host connection: the desktop only sends there. The PID comes from the spawn's result, and the
   desktop forgets the process when it reaps it (`client.c desk_child_exited`). One resident process per session.
2. **Which windows go there.** A launch of `files` whose arguments are those of a plain folder window (none, a folder
   path or namespace name such as Computer or Recycle Bin, `--select=<path>`, `--explore`, `--open`; at most two
   words) is routed (`desktop.c launch_files_host`). The desktop admits one unused spare's end as a new connection of
   the resident process, with the same launch bookkeeping (`launch_bind`: AppStarting cursor, the open animation from
   the click, `first-frame` records with `process_ms` close to 0). It sends the arguments and the spare's number
   (`FOLDER_WINDOW`, ordered chunks like `FOLDER_OPEN`, no descriptor), and Files opens the window on that inherited
   channel as main would.

   When every spare is used, the desktop retires the resident process (it ends with its windows), and the launch
   starts a new resident Files with new spares. That is one process start every eight routed windows.

   Every other Files mode starts a process as before, so the behaviour of those windows does not change in this
   round: Properties, Find, People, the dial-up and network dialogs, disk tools, file actions, ZIP drops, and the
   self-tests with `--test` or `--areatest-undo`. So does any launch with a working directory. A resident process
   whose spawn has not reported yet, whose windows do not answer, or whose connection refuses the request gets no
   window: a new process opens it.
3. **One UI thread for the resident windows.** Windows gives each folder window a thread. libdeskui keeps per-process
   state (clipboard transport, caches) and native programs have no compiler TLS (`sdk/ciuki.ld`, `ciuki-cc` refuses
   it), so the resident process serves all its windows from one UI thread: `du_windows_wait` polls every window's
   channel, worker completion and descriptors, the host connection and the icon worker's wake. The slow work of a
   window already runs on workers (folder enumeration, icons, transfers, ZIP jobs). Consequence: a window busy on
   the UI thread delays the other windows of the process until that turn ends.
4. **Clipboard transport.** The process's clipboard calls use one window's channel. Before, every new window took it,
   and the destruction of that window left the others without one. Now the oldest open window keeps it. When that
   window closes, the process's delayed formats are rendered first (Windows renders them when the owner window is
   destroyed: WM_RENDERALLFORMATS), and the transport moves to the newest remaining window.
5. **Lifetime.** The resident process stays after its last window closes, as Explorer does. It stops being resident
   when the desktop closes the host connection, and then ends with its last window. The desktop closes it:
   - when a power sequence begins (log off, restart, shut down, CiukiDOS mode), so the process does not wait for
     the close deadline;
   - when a launch finds that the environment the process was started with changed. The signature covers display
     size, keyboard layout, time zone, regional formats, UI language, profile and temporary paths: an FNV-1a hash of
     the spawn environment, `launch_prepare`. The next folder window then starts a fresh process, which becomes the
     resident one.

   If the resident process dies, its connections close and the next folder window starts a new process.
6. **Updates.** The update's holder check names programs in use and never closes them
   (`docs/design/ciukios-update.md`, fx-updateux). While Files is resident, a package that replaces `/Programs/files`
   lists it as in use and asks for a restart, as replacing Explorer does on Windows.
7. **Records.**
   - `[desktop] files host pid=... spares=8`: the resident Files started.
   - `[desktop] launch name=files ... route=host ... spare=...`.
   - `[desktop] files host retired|exited ...`.
   - `[files] host window ... start_us=...`.
   - `[files] host retired reason=...`.
