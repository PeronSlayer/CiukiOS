# fx-area-shell / filesperf: Files folder changes and animations on the T23

Lane: SHELL AREA performance item (Files). Owner report 2026-11-19 21:06, trial machine T23:
"Files looks correct but LAGS during animations and on every folder change".

## Evidence (private trial log, read in place)

`legacy/local/physical/da2b6d17/files-2106.log` (never copied):

* `[files] startup ... scan_us=61000 icon_reads=10 icon_bytes=204055`, first frame 733 ms
  (`render_us=75000` for the 760x520 Computer view).
* Every folder change in `files#203`: eight committed barriers of 6/10/10/38/2/5/5/2 ms
  (88 ms) before the rows appeared. The worker saved the history/view record
  (`files.navigation`: mkdir, create, sync, rename) *before* publishing the listing.
* Drag: `fps=24 present_us=430000 of 953 ms`, `input_lag_max_us=103000`
  (the shared deskaccel lane owns present cost; this lane keeps its changes inside
  `apps/files` and the toolkit text/draw paths).

## Sources

* Windows 98 Resource Kit, chapter "Windows 98 Performance Tuning" (`build/rskt/wrkc26_4.htm`):
  disk activity people read as paging is "Windows 98 building its icon cache or the cache lazy
  writing": the shell keeps one icon-cache entry per registered type, not per file; `docs/design/file-icons.md`
  records the same model for CiukiOS (own icon only for programs, shortcuts and customised folders).
* Existing project records used as the cost model: `tests/host/desktop/t23_cpu_model_test.c`
  (directory open 1 ms, 2 us per entry, f1-93b), `files-2106.log` (a committed write 11 ms median),
  surface/LFB upload 7.46 ns/B (134 MB/s, f4-20), `docs/design/test-architecture.md`.

## Method: the T23 twin (`tests/host/desktop/files_perf_test.c`, `test_files_perf.py`)

The production Files controller, worker, toolkit renderer and window transport run natively over
real-size fixtures on the host disk: `C:\` (image root plus MS-DOS files), `C:\WINDOWS`,
`C:\WINDOWS\SYSTEM` (1,103 entries, the Windows 98 SE mix of libraries, drivers, VxDs, programs and control
panels) and My Documents. Every VFS call is counted by thread; every DESK_DAMAGE/DESK_SCROLL
is measured; host CPU is converted by one factor (32, the f6-20 model; the first-frame record
`render_us=75000` is a cold figure and is printed as a cross-check only). Per operation the twin reports
the click, the worker's I/O (model rates) and CPU (its thread time minus host-VFS time), the UI CPU, the
frames, damage kpx and uploaded KiB. It runs the table three times and keeps each operation's best pass
(the cold rows keep pass 1). `FILES_PERF_TRACE=1` prints every worker VFS path, `FILES_PERF_LOOP=n`
repeats the SYSTEM cycle for a sampling profiler. Budgets (strict mode): cached folder one frame
(16.7 ms), cold folder and C:\WINDOWS\SYSTEM 100 ms, every animation one frame.

## Findings (measured, then fixed)

| # | Finding | Cost before (T23 model) | Fix |
|---|---|---|---|
| 1 | The worker saved `files.navigation` (mkdir x2, create, sync, rename) on every visit *before* publishing the rows | 22-25 ms of committed write per click (88 ms in the trial log), on the click-to-rows path | A visit records the history in the window and saves after 1.5 s idle, on close or with the next explicit change (`navigation_flush`, one shared one-shot timer); a visit scan never writes |
| 2 | Per-visit lookups that never change (desktop.cfg, files.view, /Games, files.undo) | 4 lookups | Reused after the first scan; the 1 s media scan re-reads them |
| 3 | `files_update` rebuilt 1,103 rows (size, type, date, label, icons, widths) on every call: selection click, icon, folder | 44 ms | Row texts and widths are kept per row under a key (entry + folder + language + Regional Settings epoch); rebuilding a row costs a pointer record. 6 ms |
| 4 | Date column: four `strftime` per row | ~half of a cold visit | Date by local day and time by local hour:minute are formatted once per value |
| 5 | `fm_type_name`/`fm_kind`: 40 Unicode-folding compares per row; `du_icon_file`: three linear scans of the icon map per row and size; `du_file_icon_candidate`: ~9 `strcasecmp` | 18+ ms | Per-extension type cache (Windows 98 shell icon cache by type): type name, candidate/shortcut answers and 16/32 px pixels once per extension; own-icon rows only go through the path cache |
| 6 | Text: every glyph and every measured character ran the emoji cluster lookup (digits start keycaps and hit the property tables) | ~25 % of all UI CPU | ASCII fast path in `du_emoji_cluster`/`du_emoji_lookup`/`desk_text_cluster_advance`/`text_font_rows`; the result is identical (55,068 comparisons in `text_fastpath_test.c`) |
| 7 | `attributes_shown()` (folder-view search with Unicode compares) called twice per row | 27 ms cold | Once per update |
| 8 | `files_layout`/`files_update` ended with `ui->dirty = 1`: the whole 760x520 window (1.5 MB) uploaded twice per folder change | 740 kpx, 2 x 11 ms | Geometry signature: a move repaints all; otherwise `files_update` snapshots the widgets and invalidates only those that changed, the list, and the tree when its signature changed (240 kpx) |
| 9 | Every icon the worker extracted rebuilt all rows (`files_update`) and repainted the window | 44 ms each | Icon pointers of own-icon rows are refreshed at most every 100 ms and only the list is repainted |
| 10 | The merge sort moved 1,192-byte entries twice per pass (29 MB for SYSTEM) and ran twice (worker, publication); listing compacted each entry onto itself | ~100 ms per sort | Index sort + one in-place permutation; the worker sorts by the target folder's saved view so the publication skips the second sort; no self copies |
| 11 | Refresh merge was O(n^2) by name (1.2 M compares for SYSTEM) | not on the click path, but every media change | Cursor-based match (both listings are in the same order) |
| 12 | Revisiting a folder showed "Loading..." and waited for the whole read | folder-change cost + I/O | Folder cache (below) |

### Folder cache (stale-while-revalidate)

A folder the window leaves keeps its listing: the model's entry array moves into a 6-slot,
2,400-entry LRU (no copy). Going back to it (a folder click, Back, Forward, Up) calls
`fm_navigate_adopt`/`fm_history_adopt` (model.c), which leave the model exactly as reading the same listing
would (path, entries unselected, left folder selected, history), applies the folder's saved view and shows it
at once, with no Loading state; the worker then re-reads the folder as an ordinary visit. If it is unchanged
nothing is repainted (`same_listing`); otherwise it is merged by name (selection, active row and icon
positions kept). Only plain folders are cached (no Computer, namespace, Recycle Bin or search); the entry
filters (hidden/system) must match; the cache is dropped on a media change and on close.
`files_adopt_test.c` proves the adopted model equals the read model for 4 sort keys x 2 directions, a walk,
Back/Forward, Up selection and resort.

### Behaviour changes (all deliberate, frames viewed one by one)

* A fresh listing starts on its first row; the active row used to be whichever entry led the
  unsorted directory listing (e.g. `Desktop` instead of `Child`). Pins changed: `navigation-arrange`,
  `navigation-back-history`, `navigation-completion`, `surface-explore`, `surface-explorer-bar`,
  `surface-open`, `files-c-drive`, `files-root-details`, `files-thumbnails-pending`.
* The history record is no longer written on every folder, so the fake clock of the host fixtures advanced less:
  `files-band-details`, `files-replace-prompt`, `fx-props-shortcut`, `g6-script`, `g6-sharing` differ in the
  minute digits of a date column only. `navigation-back-history`/`-completion` also lack the
  `System\settings` folder that the first save used to create (visible in the tree scroll bar thumb).
* Alt+F4 right after a folder visit writes the history first and closes on the next service pass
  (`files_ui_test.c` waits for it); no data is lost.

## Results (twin, T23 model)

Same twin on both sides (HEAD sources versus this change; the worker's CPU is charged to the folder rows in both).
"first" is the T23-model time until the first frame that shows the result; "settled" until the last frame and the
worker are idle (a kept folder shows first and settles after the background re-read). The shared host is noisy:
numbers move by +-20 %. Targets: a cached folder, a view change and every animation one 16.7 ms frame; a
cold folder and C:\WINDOWS\SYSTEM 100 ms.

| operation | first before (ms) | first after (ms) | settled before | settled after | damage before (kpx) | damage after (kpx) |
|---|---|---|---|---|---|---|
| navigate C: (cold) | 120.0 | 63.5 | 102.5 | 44.3 | 745 | 334 |
| navigate C:\WINDOWS (cold) | 127.6 | 69.8 | 120.1 | 59.4 | 720 | 421 |
| navigate C:\WINDOWS\SYSTEM (cold) | 605.7 | 239.1 | 601.4 | 235.0 | 739 | 499 |
| back to C:\WINDOWS (cached) | 104.7 | 26.7 | 100.7 | 48.6 | 740 | 249 |
| forward to C:\WINDOWS\SYSTEM (cached) | 309.9 | 36.3 | 307.5 | 99.6 | 740 | 249 |
| navigate My Documents (cold) | 111.5 | 72.5 | 108.6 | 66.5 | 739 | 499 |
| navigate C: (cached) | 64.5 | 26.0 | 62.6 | 32.5 | 370 | 272 |
| navigate My Documents (cached) | 90.5 | 25.0 | 88.6 | 46.8 | 721 | 244 |
| navigate C:\WINDOWS\SYSTEM (cached) | 273.2 | 36.1 | 271.5 | 96.8 | 739 | 271 |
| view Large Icons (SYSTEM) | 118.0 | 29.9 | 160.2 | 70.1 | 230 | 230 |
| view List (SYSTEM) | 125.5 | 40.7 | 259.4 | 95.3 | 230 | 230 |
| view Details (SYSTEM) | 151.5 | 27.9 | 185.6 | 66.9 | 230 | 230 |
| scroll 3 rows (SYSTEM Details) | 4.7 | 5.7 | 4.3 | 5.1 | 27 | 27 |
| select one row (click) | 134.7 | 22.1 | 17.2 | 11.8 | 220 | 10 |
| sort by Size (header click) | 11.7 | 9.3 | 11.7 | 9.3 | 0 | 0 |
| tree expand C:\WINDOWS | 133.4 | 21.6 | 260.3 | 84.5 | 302 | 274 |
| menu open (animation) | 4.2 | 5.2 | 4.5 | 5.6 | 0 | 0 |

Target status (the GAP target lines of the twin): met for cold C:\, C:\WINDOWS, My Documents, scroll, menu, sort.
Not met: cached folders (25-36 ms, 1.5-2 frames), views (28-41 ms), select one row (22 ms), tree expand
(22 ms), and cold C:\WINDOWS\SYSTEM (about 210-240 ms against 100). The regression ceilings (the PASS guard lines) hold.

## Remaining gaps

* The twin's factor (32) is the project model; the single cold first-frame record (`render_us=75000`) is
  ~600x the host figure (faults, cold glyphs): the model cannot be calibrated on it. The first physical trial of
  this change decides; the new log lines `[files] ...` are unchanged, so `files-2106.log` is comparable.
* Whole-window frame cost on the T23 is dominated by the surface upload (7.46 ns/B): a Details list repaint is
  ~7 ms of upload alone. Larger gains need the engine blit/scroll path of the shared deskaccel code (not forked here).
* `struct files_scan` is 1.48 MB, allocated per scan; its page-fault cost on the T23 is unmeasured.

## Round 2 (filesperf2, 2026-11-20)

Lead decisions applied: (1) cached folders in one frame through the shared accelerated present path,
changes kept in `apps/files` and the toolkit/text engine; (2) the history is written immediately;
(3) the folder cache serves every navigation, and an item removed meanwhile gives Windows 98's
"Cannot find" message and a refresh.

Sources: Microsoft Learn, [LVN_GETDISPINFO](https://learn.microsoft.com/en-us/windows/win32/controls/lvn-getdispinfo)
and [LVITEM](https://learn.microsoft.com/windows/win32/api/commctrl/ns-commctrl-lvitemw)
(Explorer's list view asks for an item's text and image only when it draws it, and keeps them with
LVIF_DI_SETITEM); Microsoft KB 193936,
[Cannot Find the File 'C:\Windows\Exit to Dos.pif'](https://ftp.zx.net.nz/pub/archive/ftp.microsoft.com/MISC/KB/en-us/193/936.HTM)
(the shell's wording for an item that is gone, "Cannot find the file '...' (or one of its components)...").
The Windows 98 Resource Kit text (`build/rskt`) has no wording for this dialog (searched for "cannot find").

What changed:

* Row record (`struct files_row`) 2,456 -> 392 bytes (372 on i686): the label and the search location are
  heap strings present only when shown; the row keeps its icon pointers (looked up again only for rows that
  can show their own icon when the icon worker publishes). The formatted rows move with a folder into the
  folder cache, so a revisit formats nothing (the round-1 cache kept the entries only and reformatted 1,103
  rows on every return).
* `files_layout` reuses the column widths `files_update` measured while the list shows this window's rows
  (5 ms of T23 time per layout on C:\WINDOWS\SYSTEM measured the whole list again).
* Text engine (`apps/desktop/theme.c`): `desk_text_measure_n` and `desk_text_fit_chars` read printable-ASCII
  advances from a per-thread table keyed by the face and the exact zoom/appearance scale inputs; results are
  identical (`text_fastpath_test.c`: 7,140 strings measured and fitted against the per-cluster advances, all
  fonts, text zoom 75-150 %).
* No Loading frame when the read is fast: a cold folder change keeps the previous rows on screen for up to
  100 ms (`FILES_LOADING_GRACE_NS`); a slower read then shows Loading... as before.
* History: the worker publishes the rows first; the record is written on the next turn (`FILES_SAVE_AFTER_NS`,
  1 ms). The `navigation-completion` frame returns to its pre-round-1 pin (`180f68e0...`): the immediate save
  creates `System\settings` before that frame again (frame viewed before/after; only the tree scroll-bar thumb
  differs from the round-1 pin).
* Per-scan request: the three tree path sets (256 x 1,040 bytes each, copied whole) are heap sets copied by
  count; `struct files_scan` 1,499,368 -> 703,952 bytes (694,440 on i686). newlib's malloc has no mmap, so a
  recycled block is cleared in full by calloc and a trimmed top is faulted in again: this halves both.
* Missing items: no check runs on the UI thread (`files_async_test` models a 25 ms-per-call volume). A file is
  found gone by its launch (ENOENT at once, or the desktop's DESK_TASK_RESULT), a folder by the worker's read
  (a folder of the listing, or a kept folder being revalidated); the message is titled with the item's name,
  names its path, and the folder is read again (F5) or, for a kept folder, its parent is shown.
* T23 record, one stderr line per folder change (first 64 per window), written when the rows are ready for the
  frame drawn in the same turn:
  `[files] folder pid=<pid> rows=<n> cached=<0|1> loading_shown=<0|1> click_to_rows_us=<us>`.

Twin corrections (`files_perf_test.c`): the two thread-CPU clock reads around each listing callback (about 440 ns
each on this host, a system call) were charged as worker CPU (about 18 ms of the cold SYSTEM figure); their
measured cost is removed per callback (`clock_probe_ns`). The first frame of a folder change charges only the
worker I/O and CPU up to the rows' publication (the history save after the rows belongs to the settled figure),
the table starts after the Computer visit's save, and each operation waits for its own save. PERF lines carry
`minor_faults` (process, both threads).

Results (ms, T23 model; HEAD twin then this tree's twin, back to back on this shared host, load average 7-9,
so +-20 %). The HEAD twin still has the clock artefact above and does not count the history save in `settled`.

| operation | first before | first after | settled before | settled after | damage kpx b/a | minor faults b/a |
|---|---|---|---|---|---|---|
| navigate C: (cold) | 45.9 | 44.1 | 35.0 | 77.0 | 334/231 | 388/261 |
| navigate C:\WINDOWS (cold) | 53.1 | 48.5 | 45.0 | 88.1 | 421/273 | 198/236 |
| navigate C:\WINDOWS\SYSTEM (cold) | 143.0 | 145.4 | 140.0 | 189.5 | 499/258 | 901/667 |
| back to C:\WINDOWS (cached) | 20.5 | 18.3 | 39.7 | 78.2 | 238/249 | 138/0 |
| forward to C:\WINDOWS\SYSTEM (cached) | 26.8 | 20.5 | 85.0 | 94.6 | 245/245 | 1/1 |
| navigate My Documents (cold) | 49.0 | 47.0 | 46.9 | 83.0 | 499/270 | 2/3 |
| navigate C: (cached) | 20.2 | 19.7 | 27.2 | 63.0 | 244/244 | 1/2 |
| navigate My Documents (cached) | 18.7 | 20.6 | 38.0 | 79.6 | 244/244 | 1/1 |
| navigate C:\WINDOWS\SYSTEM (cached) | 26.8 | 20.1 | 73.5 | 101.6 | 271/271 | 0/0 |
| view Large Icons (SYSTEM) | 22.2 | 18.0 | 58.5 | 54.5 | 230/230 | 1/0 |
| view List (SYSTEM) | 27.6 | 22.1 | 70.5 | 62.9 | 230/230 | 0/0 |
| view Details (SYSTEM) | 21.5 | 16.3 | 56.7 | 51.4 | 230/230 | 1/0 |
| scroll 3 rows (SYSTEM Details) | 4.0 | 4.0 | 3.6 | 3.6 | 27/27 | 0/0 |
| select one row (click) | 15.2 | 9.7 | 8.0 | 7.3 | 10/10 | 0/0 |
| sort by Size (header click) | 6.1 | 5.5 | 6.1 | 5.5 | 0/0 | 0/0 |
| tree expand C:\WINDOWS | 17.3 | 12.9 | 66.7 | 47.1 | 274/274 | 1/0 |
| menu open (animation) | 3.3 | 4.6 | 3.5 | 4.8 | 0/0 | 0/0 |

PHASE (1,103-row Details): `files_update` 7.02 -> 1.81 ms, `files_layout` 4.87 -> 0.10 ms, render full window
6.85 -> 6.78, list only 4.20 -> 4.17 (unchanged: glyph rasterisation). An earlier run of this tree at load 4-6
gave cold SYSTEM 116 ms and cached folders 17.4-19.4 ms. Host minor faults model the guest only roughly (glibc
raises its mmap threshold after the first free, so repeated requests stop faulting).

Not met: cached folders (18-21 ms, one frame is 16.7), Large Icons/List views (18-22 ms) and cold C:\WINDOWS\SYSTEM
(116-145 ms). In a cached folder's first frame the list upload alone is about 7 ms (245 kpx x 4 B x 7.46 ns), the
toolkit render about 6.8 ms (glyph rasterisation, 18 % self in the profile) and the click (request, adoption,
update) 1.5-3 ms. Cold SYSTEM: the worker's listing, sort and tree (about 30-50 ms modelled) and the first
formatting of 1,103 rows.

## Round 3 (filesperf3, 2026-11-20)

Lead decisions applied: (1) a glyph cache in the libdeskui text renderer, shared by every program, frames
byte-identical (the compositor/2D-engine presentation stays with the deskmotion2 lane); (2) the 100 ms loading
grace stays; (3) the desktop returns ENOENT for a removed file and Windows 98's "Cannot find" path is checked end
to end; (4) icon lookups as Windows 98: per file only for types whose `DefaultIcon` is `%1`; (5) Details columns
keep fixed default widths (user-resizable, remembered per folder), which allows a true virtual list; `struct
fm_entry` shrunk.

Sources: Microsoft Learn, [SHCOLUMNINFO](https://learn.microsoft.com/en-us/windows/win32/api/shlobj/ns-shlobj-shcolumninfo)
(`cChars`: "the default width of the column, in characters": the shell's columns have fixed default widths) and
Wine's `shfldr_fs.c` `GenericSFHeader` ([source](https://goma.googlesource.com/wine/+/wine-1.9.7/dlls/shell32/shfldr_fs.c):
Name 15, Size 10, Type 10, Modified 12 characters); [LVN_GETDISPINFO](https://learn.microsoft.com/en-us/windows/win32/controls/lvn-getdispinfo)
(the list asks for an item's text and image when it needs them); [How to Assign a Custom Icon to a File Type](https://learn.microsoft.com/en-us/windows/win32/shell/how-to-assign-a-custom-icon-to-a-file-type)
and [How to Create Icon Handlers](https://learn.microsoft.com/en-us/windows/win32/shell/how-to-create-icon-handlers)
(a registered icon is the type's, the same for every file; `DefaultIcon` `%1` for per-file icons); Windows 98
Resource Kit `build/rskt/wrkc31_3.htm` (DefaultIcon names the file holding the type's icon) and `wrkc26_4.htm`
(the shell's icon cache); Microsoft KB 193936 (the "Cannot find the file" wording, round 2).

What changed:

* Glyph cache (`apps/libdeskui/draw.c`): per thread, the coverage runs of each atlas glyph (face, smoothing) built
  on first use, and blend tables per (ink, paper) colour pair filled when made; a glyph paints its runs, partial
  coverage over the string's paper colour reads the table, other backgrounds mix as before. Byte-identical:
  `toolkit_glyph_cache_test.c` draws 44,800 strings (7 faces, smoothed and unsmoothed, every printable ASCII,
  Latin-1, emoji, 5 backgrounds, clips cutting glyphs on every side) both ways and compares the canvases; the frame
  pins of the toolkit, Accessories, the desktop frame tests run (Run, Shut Down, look reference, plain screen) and
  Files (except the ten Type-column frames below) are unchanged. Host -O2: 100 Details strings
  0.136 -> 0.070 ms (1.9x).
* Two more exact toolkit savings: the frame's face fill skips the boxes of lists and trees (their well paints
  every pixel of the box first; 1 MB of a 760x520 Files frame was written twice), and an icon with only opaque and
  clear pixels no longer searches a key colour over up to 4,097 candidates for a keyed copy that wrote exactly what
  the plain loop writes (10 % of a folder frame in the profile).
* Virtual list: `du_widget.item_shown`/`item_ctx` (appended; `abi_layout_test.c` updated: `du_widget` 2,644 ->
  2,652 bytes, `du_ui` +800). A list calls it before it draws an item or measures its texts (column auto-fit, Tiles
  sizing). Files formats the first 64 rows and the page at the scroll position in `files_update`; any other new row
  gets its label and type icon only (`row_pending`), its size, type, date, attributes and own icon when the list
  shows it (`files_item_shown`). Details columns keep their default widths (Size 70, Type 132, Modified 108 px,
  fitted to their translated headings; the user's widths per folder win); longer data ends in an ellipsis, as in
  Windows 98. The l10n overlap check (`tests/host/l10n/fit/overlap_test.c`) checks the headings of a virtual
  Details list and the data of every other list.
* `struct fm_entry` 1,192 -> 944 bytes (host): the registered type name is an interned pointer (`fm_type_intern`)
  instead of a 260-byte copy per entry.
* Icons: per file only for `%1` types (see `docs/design/file-icons.md`, "Registered type icons").
* Missing items: the desktop's shell-open owes its requester the TASK_RESULT until the open completes on the links
  worker: -ENOENT when the opened item itself is gone (no shell notice: the requester says "Cannot find"), 0
  otherwise (other failures keep the shell's own notice). Checked in three steps: `shell_launch_test.c`
  (deferred reply, -ENOENT for a gone item, worker's gone test), `files_launch_transport_test.c` (Files' entry
  routes the TASK_RESULT to `files_launch_failed`), `files_navigation_test.c` (the dialog and the refresh).
  T23 record: `[files] cannot-find pid=<pid> launch=<0|1>` (no path in the log).

Results (ms, T23 model; HEAD twin then this tree, back to back at load average 2, factor 32):

| operation | first before | first after | settled before | settled after |
|---|---|---|---|---|
| navigate C: (cold) | 37.0 | 33.7 | 69.7 | 66.2 |
| navigate C:\WINDOWS (cold) | 46.2 | 45.4 | 82.9 | 81.9 |
| navigate C:\WINDOWS\SYSTEM (cold) | 106.5 | 75.0 | 144.2 | 112.4 |
| back to C:\WINDOWS (cached) | 19.9 | 16.7 | 72.3 | 60.0 |
| forward to C:\WINDOWS\SYSTEM (cached) | 18.2 | 16.6 | 83.7 | 76.1 |
| navigate My Documents (cold) | 37.0 | 31.2 | 71.9 | 63.9 |
| navigate C: (cached) | 17.4 | 15.7 | 60.6 | 56.4 |
| navigate My Documents (cached) | 18.6 | 16.3 | 65.6 | 59.7 |
| navigate C:\WINDOWS\SYSTEM (cached) | 19.5 | 16.0 | 86.9 | 75.4 |
| view Large Icons (SYSTEM) | 17.8 | 15.1 | 51.6 | 48.8 |
| view List (SYSTEM) | 18.9 | 18.5 | 57.1 | 55.8 |
| view Details (SYSTEM) | 14.5 | 14.0 | 48.2 | 46.9 |
| scroll 3 rows (SYSTEM Details) | 3.8 | 3.6 | 3.4 | 3.3 |
| select one row (click) | 8.8 | 7.1 | 6.9 | 5.1 |
| sort by Size (header click) | 5.1 | 3.7 | 5.1 | 3.7 |
| tree expand C:\WINDOWS | 10.5 | 9.2 | 48.0 | 42.2 |
| menu open (animation) | 2.9 | 2.8 | 3.1 | 3.0 |

PHASE (1,103-row Details): render full window 6.51 -> 4.62, list only 4.01 -> 2.57, `files_update` 1.79 -> 1.62,
first formatting of the folder's rows (new) 21.5 before the virtual list -> 6.70. On this shared host the cached
folders move by about +-1.5 ms between runs (16-18.6 ms in other runs of the same tree at load 3-7): they sit at
the one-frame target; the first frame of a cached C:\WINDOWS\SYSTEM is the click (about 2.5-3.5 ms: adoption,
`files_update` of 1,103 rows, the 0.70 MB scan request), the render (about 4 ms) and the list's upload (242 kpx,
7.2 ms). Not met: List view of C:\WINDOWS\SYSTEM (18.5 ms): `list.c` `name_width` measures every label for every
layout of the List and Small Icons views.

Frames: ten Files pins changed, all because the Type column no longer grows to the data: the rows of BOOT.CFG show
"Configuration Setti..." (`files-system-details`, `files-confirm-delete`, `files-cp1-system` ... `files-cp4-copied`,
`files-menu-file`, `files-multi-select`, `files-sort-size-desc`, `fm1-links-folder`); each viewed before/after.

## Round 4 (filesperf4, 2026-11-20)

Lead items applied: (1) List and Small Icons views no longer measure every label at each layout; (2) `struct fm_entry`
no longer holds the 766-byte name inline (per-array string pool, the model API unchanged); (3) FM-39 gets a runtime
check in the area self-test instead of a gap.

Sources (read 2026-11-20): Microsoft Learn, [LVM_SETCOLUMNWIDTH](https://learn.microsoft.com/en-us/windows/win32/controls/lvm-setcolumnwidth)
(in list-view mode the one width of all columns is set by the owner and sent as a message, not re-derived by the control
at every paint), [LVM_GETSTRINGWIDTH](https://learn.microsoft.com/en-us/windows/win32/controls/lvm-getstringwidth) (the
width of a string is a value the owner asks for and pads) and [LVM_SETITEMTEXT](https://learn.microsoft.com/en-us/windows/win32/controls/lvm-setitemtext)
(an item's text changes through a message the control hears). They are the model for item 1: the owner of the items
(Files) tells the toolkit when label text changes (`du_list_labels_changed`), and nothing else invalidates the widths.
No primary source covers item 2 (an internal allocation layout) or the numeric bounds of item 3 (the lead's filesperf
targets: 100 ms cold, one 60 Hz frame cached).

### 1. Label metrics cache (`apps/libdeskui/list.c`, `apps/desktop/theme.c`)

* `DU_LIST_LABEL_CACHE` (bit 4 of `du_widget.list_options`, a byte that already existed; no record changed) opts a list
  in. The List and Small Icons layout (`name_width`: render, hit test, scroll, page size, `du_list_cell`) then reads
  one cached width per item: an entry is valid while its text pointer, the item array, the item count and the font's
  metrics key are the same. The key is `desk_text_metrics_key(font)` (new, theme.c): the face, pixel size, atlas size,
  plain/appearance mode, emoji cell and line height, everything `desk_text_measure` reads, so a text zoom, theme or
  appearance change is seen without a notification. Per thread, two lists; the cache is released by
  `du_list_labels_changed(widget)` (new, deskui.h).
* A label can change under the same pointer (a rename, a new language, a recycled heap slot). Files therefore calls
  `du_list_labels_changed` in `files_update` whenever a row is formatted again, the entry array or its count changed,
  the display epoch (folder, language, Regional Settings, hide-extensions) changed, or the rows are not kept
  (Computer, Recycle Bin, search, namespace); a selection click changes none of these and keeps the widths. It also
  releases them on close.
* Equivalence (`tests/host/desktop/toolkit_label_cache_test.c`, in `test_files_perf_units.py`, ASan/UBSan/LSan):
  217 layouts of the cached list equal an uncached twin (List and Small Icons, 1-1,300 items of ASCII, Latin-1 and emoji
  labels, text zoom 75-150 %); replaced, reordered, appended and removed items and a replaced array are seen without a
  notification; a label rewritten under the same pointer is stale until the notification and then seen; zoom and
  another list font are seen without one; two lists coexist and a third evicts one. At the Files level the twin (`files_perf_test.c`, "filesperf4 label cache in Files") checks that the cached List
  layout of C:\\WINDOWS\\SYSTEM equals the uncached twin after a selection click and after 421 labels changed under their
  own pointers; with the `du_list_labels_changed` call in `files_update` disabled the test fails (checked). Host -O2: one layout of a
  1,103-item Small Icons list 0.176 ms measured, 0.011 ms cached (16x; x32 for the T23 model: 5.6 ms to 0.35 ms).

### 2. String pool for entry names (`apps/files/model.[ch]` and every owner of an entry array)

* `fm_entry.name` is a `const char *` into the pool of the array that holds the entry, so about 330 reads of `e->name`
  (and every `strcmp`, `fm_basename`, sort key) compile unchanged; `struct fm_entry` is 184 bytes (host) / 156 bytes
  (i686) instead of 944 / 940. A 1,103-name folder costs 31,744 bytes of pool (chunks of 1, 2, 4, 8 and 16 KiB, owned by a header before
  the array) against 1.04 MB of inline names. The folder cache's six slots of up to 2,400
  entries shrink from 2.27 MB each to 0.5 MB.
* The pool is owned by the array, so it moves with it (model, worker listing, folder cache, search result, frame):
  `fm_entries_resize(array, capacity)` allocates or grows (names do not move: chunks are separate allocations),
  `fm_entries_name(array, text)` stores a name, `fm_entries_dup(array, count, capacity)` makes an independent copy,
  `fm_entries_free(array)` releases both; a header magic aborts on an array that did not come from `fm_entries_resize`
  (ASan reports it as an underflow in the tests). Deep copies that used `memcpy` take their own pool: the desktop
  folder's action clone and its 1 s poll snapshot (`folder_async.inc`, `folder.c`), the media scan's model copy
  (`app.c`); a search result copies the name out of the walk's listing, which is freed as the walk leaves a folder.
  Stand-alone temporaries (a record built to ask `fm_kind`, `fm_type_name` or an icon question) name a string that
  outlives them.
* Tests: `files_pool_test.c` (1,103 names over growth steps, the 765-byte name and a 40 KB one, a duplicate that
  outlives its source, an array moved between structures, six independent arrays; LSan on), `files_adopt_test.c`
  (the adopted model equals the read model, now with pooled copies), and the existing Files, desktop-folder,
  recycle, file-operation and security suites below. Twin (HEAD against this tree, back to back, load average 3, factor
  32, +-1.5 ms): `fm_sort` 3.05 -> 2.46 ms; List view of C:\WINDOWS\SYSTEM first 19.8 -> 17.5 ms, settled 55.9 -> 50.1 ms
  (item 1); cold C:\WINDOWS\SYSTEM first 78.1 -> 65.1 ms; the other rows are within noise.

### 3. FM-39 in the area self-test (`config/area-selftest.lst`, `apps/areatest`, `docs/design/area-selftest.md`)

* New check kind `files` and check `shell.files_folder_change` (`program=files arg=/WINDOWS/SYSTEM`): Files opens on
  C:\WINDOWS, the driver types `SYSTEM` and Enter in the focused list (a cold folder change), Alt+Up (the kept parent)
  and Alt+Left (Back to SYSTEM, kept: the cached revisit); each step waits for the window title to name the folder
  and for the window to settle.
* The timing comes from Files' own T23 record (`[files] folder pid=<pid> rows=<n> cached=<0|1> loading_shown=<0|1>
  click_to_rows_us=<us>`, unchanged). New predicate syntax `{<=N}` `{>=N}` `{<N}` `{>N}` (a decimal run within the
  bound) lets the manifest turn it into a result: expects a cold line and a cached line without a Loading state;
  rejects a cold line above 100,000 us and a cached line above 16,700 us. The bounds are the filesperf targets, not
  measured on the T23: a miss is the finding. FM-39's `gap=` is removed; the row is UNCHECKED until a run, PASS or FAIL
  after it.
* Host tests: `tests/host/areatest/model_test.c` (number bounds on the exact Files line, refusals of malformed `files`
  checks), `tests/host/test_area_selftest.py` (every kind has a check, the C and Python manifest parsers agree, every
  inventory row once). The driver itself runs only on the target.

### Verification and pre-existing failures

Suites run on this tree: label cache, name pool, adoption, type lookup, text fast paths, glyph cache, the T23 twin
(strict, 17 guards pass; the GAP lines are the same as before: cached folders at 16.6-18.9 ms, one frame is 16.7),
`test_deskui` (all 44 tests, in six groups), `test_file_operations`, `test_taskbar`, `test_deskurgent`,
`test_settings_save2`, `test_iconaudit`, `test_roundtrip`, `test_briefcase`, `test_control_extensions`,
`test_system_clipboard`, `test_iconcache`, `test_area_shell`, `test_area_selftest`, the two security suites that build
the Files operation tests, the ABI section. Failures that the unmodified HEAD has too (same assertions, checked on a
`git archive` of HEAD): `test_desktop_folder` (`desktop-transfers-goldens.json` pins differ), `test_recycle`
(`recycle_ui_test.c:214`), `test_desktop_gate` (3 tests, `ciuki_channel_send` flags assertion), `test_desktop`
`test_shell_launcher` (`shell_launch_test.c:1531`, the Hardware Report icon is now `tango-hardware-report`: the test
was not updated by the icon audit).

### Remaining gaps

* The first List or Small Icons layout after a folder change measures the folder's labels once (1,103 labels about
  6 ms of T23 time); the widths are not kept with the folder cache's rows, so a cached revisit in List view pays it
  again. Keeping a width per cached row would remove it.
* Cached folder revisits and List view are at the one-frame target within the twin's noise (16.6-18.9 ms against
  16.7), not under it.
* The self-test check needs the T23: its bounds and the type-ahead/Alt+Up/Alt+Left route are unproven on hardware.

## Round 5 (filesperf5, 2026-11-20)

Lead item applied: the List and Small Icons label widths are stored with the folder cache's rows, so a cached revisit
does not measure the labels again; they are invalidated on rename, font and DPI (text size) change.

Sources: the round-4 Microsoft Learn pages ([LVM_SETCOLUMNWIDTH](https://learn.microsoft.com/en-us/windows/win32/controls/lvm-setcolumnwidth),
[LVM_GETSTRINGWIDTH](https://learn.microsoft.com/en-us/windows/win32/controls/lvm-getstringwidth),
[LVM_SETITEMTEXT](https://learn.microsoft.com/en-us/windows/win32/controls/lvm-setitemtext)): a width is a value the owner
of the items keeps and the control is told when an item's text changes. No primary source describes keeping widths
across folder changes (a list view belongs to one folder's items); the design below is this project's own, validated by
the tests.

### What changed

* Toolkit (`apps/libdeskui/list.c`, `deskui.h`; two functions, no record or constant changed, `abi_layout_test.c` needs no
  entry): `du_list_labels_export(list, &key, store, ctx)` hands the owner each width the list has measured for its current
  items and font, with the metrics key of the measurement (given before the first `store`); `du_list_labels_seed(list, key,
  width, ctx)` gives a list widths measured earlier. The seed is refused (-1) when `key` is not the current
  `desk_text_metrics_key` of the list font (another face, size, text zoom or appearance: DPI/zoom reach the metrics key through
  the zoomed font id) or the list did not opt in; a width the list already has stands; an item the owner answers `< 0` for
  is measured as before.
* Files (`apps/files/app.[ch]`): `struct files_row` gains `label_key` (the row key the width was measured for), `label_width`
  and `label_ok`; `files_app.label_key` / `files_cached_folder.label_key` hold the metrics key of a row set. When a folder
  is left (`folder_cache_keep`) the list's measured widths are exported into the rows that are kept; the rows move with the
  folder into the cache and back (`folder_cache_adopt`). `files_update` already computes each row's key
  (`row_key`: the entry's name and data under the display epoch, so a rename, another language, hidden extensions or Regional
  Settings change it); it now sets `label_ok = (label_key == key)` and, when the list's widths are dropped (`labels_changed`),
  seeds the list from the rows with `label_ok`. No hash or measurement per label is added. A set measured under another font
  is cleared at the next export and refused by the toolkit at once.
* A first version validated each width with a hash of the label text; measured, the hash cost 0.39 ms of T23 time for
  1,103 labels against 0.65 ms for measuring them, so the row key (already computed) replaced it.

### Tests (all green)

* `toolkit_label_cache_test.c` (in `test_files_perf_units.py`, ASan/UBSan/LSan): export of nothing before a layout, of a list
  that did not opt in and of another widget; seed of 1,103 items equals measuring (List and Small Icons) and asks each width
  once; a second seed gives nothing; a deliberately wrong width shows in the layout (proves the seed is used) until
  `du_list_labels_changed`; a partial seed (every third item) measures the rest; a seed taken at 100 % is refused under a
  125 % zoomed list font, widths measured at 125 % are refused at 100 %, and a list whose font changed exports nothing.
* `files_perf_test.c` ("filesperf5", the T23 twin, production Files over C:\WINDOWS\SYSTEM, 1,103 rows, List view): after
  leaving, every kept row has a width for its key; with all kept widths set to 1000 on purpose the revisit's layout differs
  from the uncached twin (the widths are used, checked before the worker's re-read is polled) and equals it after
  `du_list_labels_changed`; a renamed entry (a new name in the kept array, its old width set to 1) is measured, layout equals
  the twin; a revisit under another list font with canary widths equals the twin, and so does the font back. Also run under
  ASan/UBSan (`build_and_run(True)`): clean.

### Results (T23 model, factor 32, best of 25 / best of 5, load average 2-4, +-1.5 ms)

| item | before | after |
|---|---|---|
| first List layout of 1,103 SYSTEM labels (`du_list_page` after the cache is emptied) | 0.61 ms (measure) | 0.10 ms (seed from the rows) |
| cached revisit of C:\WINDOWS\SYSTEM in List view, first frame | 17.4-18.5 ms (widths dropped) | 17.0-17.1 ms (kept) |

The round-4 figure of about 6 ms for 1,103 labels came from the toolkit micro-benchmark, whose labels mix Latin-1,
ellipsis and emoji (the slow measuring path, 0.177 ms host x 32). The real names of the Windows 98 SE mix are printable ASCII
and read the per-face advance table (round 2): measuring them costs 0.6 ms of T23 time, so keeping the widths saves about
0.5 ms on a SYSTEM revisit; a folder of non-ASCII names saves proportionally more. The cached List revisit stays at the
one-frame limit within noise (17.0 ms against 16.7; `GAP target5` line, `PASS guard5` against the widths-dropped revisit).
The remaining time of that first frame is the click (2.4-3 ms), the render (about 4 ms) and the list upload (7 ms), not label
measuring.

### Remaining gaps

* A refresh that replaces the entry array without leaving the folder (a changed re-read) still measures the labels of rows
  whose widths were not exported: widths are exported only when a folder is left, because the old rows' strings may already
  be freed at the other points.
* The cached revisit in List view is 17.0 ms on the host model, not under 16.7; nothing label-related remains on the path.
