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
