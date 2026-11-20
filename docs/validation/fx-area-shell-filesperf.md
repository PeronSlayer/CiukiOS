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
