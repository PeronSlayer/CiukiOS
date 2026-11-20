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
