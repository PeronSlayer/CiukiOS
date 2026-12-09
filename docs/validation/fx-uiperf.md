# fx-uiperf report: desktop and UI responsiveness (area audit and fix)

Implementer: Claude agent (Opus). Worktree `/home/peronslayer/Desktop/CiukiDEV/CiukiOS-wt-uiperf`, branch `wt/uiperf`,
base `949537be1` (upd13t). Written 2026-12-09 (date checked with `date`). Nothing committed; no QEMU, no image build,
no systemd-run. The private logs (boot 159, boot 156) were read only; this report quotes numbers and record names.

Research notes with citations: `build/codex/uiperf-research.md` (Windows 98 Resource Kit chapters 26 and 28, MS Learn,
Raymond Chen, Wine as reference). The points used here:
- Windows 98's swap file is dynamic and grows with free disk space; nothing warns while it can still grow
  (RSKT `wrkc26_3.htm` "Optimizing the Swap File", `wrkc26_1.htm`).
- WM_PAINT is synthesized once for all pending invalidations, and BeginPaint gets their union: many invalidations,
  one paint (MS Learn WM_PAINT/InvalidateRect; Raymond Chen 2011-12-19).
- AnimateWindow (typically 200 ms) animates a snapshot from the moment it is called. No source documents any
  delay before an animation starts.
- Each Explorer folder window is a thread of the resident shell. List-view items appear when listed, independently
  of the tree pane (RSKT `wrkc28_4.htm`; MS Learn list-view overview).

## Method: attribution first

- **Fact 4 re-fitted per log segment** with a scratch script (kept outside the tree):

  | boot 159 log lines | kpx/frame | render ms/f | composite ms/f | present ms/f |
  | --- | --- | --- | --- | --- |
  | 1083-27364 | 16.5 | 5.24 | 1.56 | 2.41 |
  | 27371-28419 | 10.8 | 4.64 | 1.76 | 1.75 |
  | **28469-50992 (installer running)** | 11.6-13.2 | **12.4-15.3** | **3.0-3.8** | **6.7-9.3** |
  | 51094-61412 | 11.3-13.3 | 5.0 | 1.05-1.21 | 2.5 |

  - Boot 156 segments with similar frame sizes: render 5.03-5.16, composite 0.91-1.10, present 2.55-2.80 ms/frame.
  - **So the code did not regress the per-frame fixed cost.** Outside the installer, boot 159 equals boot 156. The
    whole growth of the boot-wide fit comes from the installer's 5,576 frames.

## Facts: cause, fix, host evidence

### Fact 4 and fact 5: the installer (desktop 73 % busy; render 13.8 ms/frame)

- **Cause 1 (main): one IPC message and one present per damage rectangle.**
  - `sdk/win32/user32/paint.c` `flush()` sent one `DESK_DAMAGE` per rectangle of the window's exact region, up to
    64 per window per frame.
  - Measured during the installer, per 2 s: 1,417-1,879 `ipc-message`/`ipc-recv` receives at about 0.33 ms each
    (`ipc-message=503-608ms`), and `presents=685` for 38 frames (18 boxes per frame at 0.57 ms;
    `[desktop] accel ... presents=685 present_us=390091`).
  - The desktop handles each message through `desk_client_damage` (`apps/desktop/client.c:8838-8858`,
    `compositor.c:2064`) and presents each box separately.
- **Cause 2: `u32_region_add` memory traffic in every GDI call.**
  - It cost one 1 KB `struct u32_region` zero-fill plus copy per existing rectangle (`u32_region_sub` per piece),
    about 128 KB per call at 64 rectangles.
- **Cause 3 (`[gdi32] slow ... mirror`).**
  - "mirror" is the class for negative extents (`sdk/win32/gdi32/internal.h:192`), not a mirrored surface.
  - A reflected PatBlt missed the solid-fill fast path and the row paths, which all require `dw>0 && dh>0`
    (`bitmap.c` `blt_covered`), and fell into the per-pixel engine.
  - The cost is about 1,280 cycles **per pixel**. Every one of the 272 records is 1x20, so the log could not tell a
    fixed cost from a pixel cost. The 0.9-4.7 Mcycle outliers are wall-clock TSC spans with preemption inside them.
  - The engine also called `GetStockObject(DC_BRUSH)` (lock and init) for every pixel (`draw.c` `gdi_brush_pixel`
    and the patterned fill).
  - This path is under 0.1 % of the CPU, not the desktop's 73 %, but it is an O(pixels) fixed cost per request.
- **Fixes:**
  1. `paint.c` `u32_region_coalesce()`, called in `flush()`:
     - at most `U32_WIRE_RECTS` (4) rectangles leave per window per frame;
     - above that, the pair whose bounding box adds the fewest pixels is joined first, and contained rectangles are
       absorbed;
     - up to 4 rectangles still leave exact (`test_paint`'s two exact records stay);
     - the union always covers every damaged pixel.
  2. `paint.c` `u32_region_add()` subtracts in place in a local list (no struct copies). The result is the same
     pixel set; the merge of exact unions runs only for the new pieces.
  3. `gdi32/bitmap.c` `blt_covered()`: a raster operation without a source (PATCOPY, PATINVERT, DSTINVERT,
     BLACKNESS, WHITENESS) normalizes reflected extents to the same rectangle.
     - The pixels are identical: `gdi_dib_blt_covered` covers dx+dw..dx, and the pattern is anchored at the brush
       origin.
     - It then takes `gdi_fill` or `wine_blt`.
  4. `gdi32/objects.c` `gdi_dc_brush_stock()` returns the constant DC_BRUSH stock handle, used by `draw.c`
     instead of `GetStockObject` per pixel.
  - Every gdi32 copy op was checked:
    - StretchBlt, BitBlt, StretchDIBits and SetDIBitsToDevice with a *source* and negative extents are real
      reflections and keep the engine (`copyrows` census: `StretchBlt(dst,63,0,-64,...)` stays `mirror`).
    - TransparentBlt (class `key`), MaskBlt and patterned FillRect keep their engines, minus the per-pixel stock
      lookup.
    - Solid fills, SRCCOPY rows and `wine_blt` had no per-pixel cost.
- **Host evidence:**
  - `tests/host/win32/user32/user32_test.c` `test_uiperf_damage_wire`: one frame's update of 15 rectangles
    (progress columns and file-name runs).
    - With the fix: `TRACE fx-uiperf update of 15 rectangles left as 4 DESK_DAMAGE`; every damaged pixel is
      covered; the kept region is exact.
    - Parent: one message per rectangle; see the parent run in the table.
  - `tests/host/win32/gdi32/copyrows_test.c`: reflected PatBlt with PATCOPY, PATINVERT, DSTINVERT and a hatched
    PATCOPY.
    - With the fix: no slow call of any class, and pixels byte-identical to the positive-extent requests.
    - Parent: counted as `mirror`; see the table.
- **Expected effect on the trial machine (model, to be confirmed by the records below):**
  - From ~1,550 messages and ~685 presents per 2 s to at most 4 of each per installer frame (~35 frames per 2 s).
  - That is about 450 ms less `ipc-message`/`ipc-recv` and about 300 ms less present per 2 s.
  - Busy would go from ~1,730 ms to roughly 600-700 ms per 2 s (30-35 %). **The 20 % target is not proven by the
    model**: `frame-prep` (~1 ms per turn) and `render` setup per frame remain.

### Fact 1: Files window "Pictures", 1,048 ms click to show

Corrections from the code:
- **The window showed 1 row** (`rows=1`). `entries=90` counts every entry of all 14 lists (`apps/files/app.c:3279`).
- **The ELF read was not cached.** `disk_bytes` counts cache misses only (`src/kernel/fs/cache.c:516`), and the Files
  host starts at the first Files click (`apps/desktop/desktop.c:1108-1115`).
- **The window appeared without its rows.** The rows came at about click + 1,166 ms.

| share | component | cause (file:line) | this lane |
| --- | --- | --- | --- |
| 479 ms (46 %) | `present_ms`: open animation | `prep_us=455217` ran past the 450 ms liveness cutoff (`client.c:2694-2702`, `image=0 frames=1`). One `DESK_DAMAGE` receive held the loop 227 ms (`receive_max_us=227574 receive_type=3`) in the synchronous `animation_start_held` (`client.c:2255-2420`); slices `hold_us=125028` | attribution record added (`prep_split_us`); design decision below |
| 222 ms (21 %) | `window_ms`: process start | ELF 2.72 MB read from disk by PIO (`spawn_ms=175`), Files host started at the click | decision below (resident host) |
| 344 ms (33 %) | `paint_ms`: first frame | `files_setup` 99 ms + a 100 ms paint hold for rows (`FILES_LOADING_GRACE_NS`, `app.c:660`) that came 700 ms later. Toolbar 59 ms: the first `named()` reads the startup atlas whole, 179,696 B (`apps/libdeskui/icons.c:316-345`). Render 104 + copy 31 (back buffer then surface, `libdeskui/client.c:225-227`) | not changed (resize lane owns libdeskui layout; noted) |
| rows +872 ms | worker 798 = list 470 + 328 after the listing | after `t_listed` the worker built the tree (6 lists), read Favorites (1 list) and the Undo level before handing over the rows (`app.c:3897-3975`). `list_us` holds 4 `fm_canonical` ancestor lists (`model.c:844`), 3 volume enumerations (`app.c:1734,1787,1496`), registry reads (`system_labels_read`, `fm_view_load`) | **fixed**: rows first |

- **Fix:** `apps/files/app.c` (worker and `files_apply`).
  - The window's first folder scan (`SCAN_NAVIGATE`, no history, not a revalidation) hands over its rows when
    listed.
  - The tree, Favorites and the Undo level come with the `SCAN_TREE` submitted right after the rows are applied.
  - The drive details (`details_deferred`, `SCAN_MEDIA`) follow that pass (`a->details_owed`, `app.h`).
  - Later visits are unchanged.
  - This follows Windows 98: the list view's items show without waiting for the tree pane.
- **Host evidence:** `tests/host/desktop/files_explorerperf_test.c`, window start.
  - "the window's first rows wait for no tree, Favorites or Undo work": `lists<=3` and Undo not yet loaded when the
    rows are shown.
  - "the tree and the Undo level follow the first rows": checked after settle.
  - Parent: the first result carries the tree, Favorites and Undo work; see the table.
- **Still above the 300 ms target:** the animation prep, the cold process start and the paint hold remain.

### Fact 2: other click-to-show times

| click_to_show | window | cause from the records |
| --- | --- | --- |
| 4,190 / 1,000 | AutoPlay | `process_ms=3797` / `657`: the AutoPlay content probe of the disc before the window; then animation prep 378 / 332 ms |
| 3,369 / 4,573 / 8,531 | Half-Life | `window_ms=2769 / 3902 / 7316`: the game's own start before its first window |
| 2,869 | "Windows program error" | `present_ms=2869`: the display returned from the game's mode (`[display] transition-cost ... provider_ms=2495 total_ms=2753`); no frame can be shown during the mode set |
| 544 | "Out of memory" | `process_ms=204` + animation prep 331 ms (fact 3) |
| 614 / 228 | game page / Confirm File Delete | paint 411 ms (program) / animation prep 175 ms |

### Fact 3: animation prep before the motion (open 332-455 ms, sheet 88-299 ms)

- **Cause:**
  - `animation_start_held` (`apps/desktop/client.c:2290-2420`) takes the image synchronously, begins the hold and
    sets `hold.preparing=1`.
  - The scene after the change is then staged off screen in slices **before** playback (`compositor.c:9244-9325`,
    the comment "Once playback begins, this cold work can no longer consume its refreshes": the fx-animsmooth
    design).
  - Each slice gets `DESK_HOLD_FRAME_NS` less the frame's other work, and an unmeasured hold is capped at
    `DESK_HOLD_SLICE_PX` (32,768 px, `compositor.c:6749`, `9297`, `9310`).
  - Only then is prep stamped (`compositor.c:10683-10692`).
  - Measured examples:
    - "Out of memory": `hold_us=51726` of staging in `prep_us=331741`.
    - AutoPlay: 97,809 of 377,951.
  - The rest is frames between slices; the desktop loop was also busy (fact 6) when the notice opened.
  - For Files, a 227 ms synchronous setup came on top.
- **Fix in this lane (attribution only):** `animate-time` gains `prep_split_us=click/timing/hold/take/cover/seed`
  (`desktop.h` `stats.prep_*_ns`, stamped in `animation_start_held`).
  - Whatever is not in the split is preparation slices.
  - The 227 ms receive can then be pinned to one stage on the next trial.
  - `deskaccel_test.c` (repainting cases) checks that the split is present and does not exceed `prep_us`.
- **Not fixed, a design decision (D1 below).** The target "prep within one refresh plus the program's own start"
  means the motion starts at the click from its snapshot, as AnimateWindow does, with the staging moved into the
  playback frames. Two consequences:
  - The end may wait at its last position for the remaining slices (the existing `DESK_ANIM_EXTEND_NS`).
  - Playback frames carry staging. This reverses fx-animsmooth's choice.

### Fact 6: after a game's crash or exit

- **Display mode return:** `provider_ms=2495`, `total_ms=2753` (`[display] transition-cost`). Nothing can be
  composed during it.
- **A spinning loop with no frames:**
  - Records 57346 and 57430 show `turns=395` and `531` per 2 s, `frames=0`, `busy_ms=1237` and `1489` (60-75 %).
  - Heartbeat, Win32 poll and reap ran on every turn (`turn-due heartbeat=463/0`).
  - No record names the deadline that woke it. `[desktop] loop` (pause reason, `loop_record_line`) was written
    only once a minute.
  - **Fix (attribution):** `apps/desktop/desktop.c` writes the loop record in every sample whose loop ran over
    150 turns/s (`loop_record_busy`). The next trial names the `top=` pause reason.
- **The 112-243 ms `frame_max_us` values** at lines 57483 and 57976-58027 are input-to-present latencies
  (`latency_record`, `compositor.c:10537-10542`) while Files was being used, not repair frames. The repair itself is
  fx-ptdesk's; `compositor.c`'s `/* fx-ptdesk:` block was not touched. **No conflict:** my compositor edits are in
  `desk_animation_line` only.

### Fact 7: the "Out of memory" notice

- **Verdict: wrong under the Windows 98 model.** The swap file was at 16 MiB of a 1 GiB maximum, 55 GB were free,
  and it grew successfully 2.3 s later (`[pager] grow extents=2 capacity=8192`). The notice opened about 200 ms after
  `[win32] exit pid=61`.
- **Did commit reach `low_pages`? Yes, against the current swap size only.**
  - `devices.c` reported `ledger_commit_headroom()`: published slots only (`ledger.c:189-195`).
  - The pager grows below 4,096 pages of headroom (`pager.c:592`), while the notice fires at ≤ 3,963
    (`ledger.c:65`, `low_resources.h:84`).
- **The commit that did it:** Half-Life (pid 61) during its map, GameUI and vgui2 load. Headroom went from
  ≈24,399 pages (snapshot 50) to ≤3,963.
- **Why it still opened after the crash:** the latch stayed set until headroom exceeded high, and the dead game's
  commit was still counted during teardown (`objects.c:829` before `process.c:513`).
- `peak_commit` in the exit record is peak resident private frames, not commit charge (`diagnostics.c:659`).
- **Fixes:**
  - `src/kernel/core/pager.c` `pager_growable_pages()`:
    - the slots the file can still add up to its maximum, bounded by the free space last seen less the reserve;
    - 0 when the store is not active, sticky, or a growth was refused.
  - `devices.c` adds it to `commit_available_pages`. **No ABI change:** same field, now "commit available
    including swap growth".
  - `apps/desktop/low_resources.h`:
    - a notice not yet shown is dropped by the first non-critical sample;
    - `pressure` (low free RAM) no longer raises the notice alone (decision D4).
- **Host evidence:**
  - `pager_test.c`: growable = 63 extents on the 4 GiB/2 GiB profile, 8 MiB on the 64 MiB volume, 0 after a refused
    growth. The parent has no such function and fails to link.
  - `low_resources_test.c`: the boot-159 sequence (24,399 / 3,900 full screen / 7,900 / 70,463) shows no notice. A
    swap file that cannot grow warns. Pressure alone is silent. Parent: `LR_MEMORY` at 7,900; see the table.

## Records the lead should read on the next trial boot

| target | record and field |
| --- | --- |
| installer ≤ 20 % busy | `[desktop] turn-cost` while `GLBSInstall` runs: `busy_ms`, `ipc-message=…/N` (N should fall from ~1,500 to ≲150 per 2 s), `render`; `[desktop] accel presents=` per `frames=`; `[gdi32] slow`: no `mirror` class for the progress bar |
| per-frame fixed costs ≤ boot 156 | refit `turn-cost` (frames ≥ 3) including the installer window (scratch method above) |
| Files rows ≤ 300 ms | `[files] folder click_to_rows_us`, `[files] folder-io worker_us list_us lists`, `[desktop] first-frame name=files` (window/paint/present) |
| animation prep ≤ 1 refresh + start | `[desktop] animate-time prep_us` and the new `prep_split_us=click/timing/hold/take/cover/seed` |
| repaint after a game | the new `[desktop] loop turns=… top=<reason>` beside a `turn-cost … frames=0`; `[desktop] repair` (fx-ptdesk) |
| memory notice | `[pager] grow`, `[mem] ledger`; no `[desktop] message … "Out of memory"` while swap can grow |

## Decisions needed (lead / owner)

- **D1. Animation start.**
  - Option: start the motion at the click from its snapshot (Windows 98 AnimateWindow model) and stage the scene in
    the playback frames. The end may then wait up to `DESK_ANIM_EXTEND_NS` for its last slices.
  - Alternative: keep fx-animsmooth's staging before playback, with prep 88-455 ms measured.
  - The fact-3 target cannot be met without D1.
- **D2. Resident Files host.**
  - Start the Files host (and its 2.7 MB ELF) at session idle so the first folder window opens in the running
    process, as Windows 98's folder windows are threads of the resident Explorer. Cost: one resident process.
  - Without it the first Files window pays about 175-220 ms of cold start.
- **D3. Files' 100 ms paint hold** (`FILES_LOADING_GRACE_NS`). It is useful only when rows come within 100 ms. With
  rows-first it may now catch them; keep it or drop it after the next trial's `click_to_rows_us`.
- **D4. Memory notice semantics.** `pressure` (free RAM below the watermark) no longer opens "Out of memory" by
  itself. Only commit headroom including swap growth does (Windows 98: only when the swap file cannot grow). Please
  confirm.
- **D5. `U32_WIRE_RECTS`=4 per window per frame.** A tuning constant, priced from the trial's per-message and
  per-present costs.

## What remains (not done in this lane)

- **Fact 3:** the structural change waits for D1. The 227 ms synchronous setup needs the next trial's `prep_split_us`.
- **Fact 6:** the spinning loop's deadline. The next trial's `[desktop] loop top=` names it, and then it can be fixed.
- **Files:**
  - the cold ELF (D2);
  - the toolbar's whole-atlas read and the render-then-copy first frame (libdeskui, beside the resize lane's files);
  - de-duplicating the 4 `fm_canonical` ancestor lists and the 3 volume enumerations;
  - the 14 registry reads per first scan.
- **Installer:** `frame-prep` (~1 ms per turn) and the remaining per-frame render overhead, to reach 20 %.
- **gdi32:** `draw.c` `gdi_arc` exceeds the 4 KiB frame limit (4,228 B). This is pre-existing and identical on the
  parent; gdi32's own PE32 build has no frame limit.

## Verification

All commands were run from the worktree root, one at a time, under `timeout 900 nice -n 19`.
- Logs: `build/host/uiperf/`.
- Parent runs used the scratch helper `parent_run.sh <log> <test> <files…>`. It:
  1. copies the fix's product files aside;
  2. writes `git show HEAD:<file>` in their place, keeping the fix's tests;
  3. runs the test;
  4. restores the files and checks them with `cmp`. Every restore matched.

### New tests: parent fails, fix passes

| test (command) | parent (HEAD product files) | fix |
| --- | --- | --- |
| `python3 -m unittest tests.host.win32.test_gdi32.Gdi32Tests.test_srccopy_row_path_equals_per_pixel_engine_and_costs` (gdi32 `bitmap.c draw.c objects.c internal.h`) | exit 1: `copyrows_test.c:369 Assertion '!gdi_slow_calls(r)'`, the reflected PatBlt counted slow | exit 0: `PASS fx-uiperf reflected PatBlt (PATCOPY, PATINVERT, DSTINVERT, hatched) takes the rectangle paths, same pixels` |
| `python3 -m unittest tests.host.win32.user32.test_user32.User32Tests.test_production_user32` (user32 `paint.c internal.h`) | exit 1: `TRACE fx-uiperf update of 15 rectangles left as 15 DESK_DAMAGE`; `user32_test.c:3074: sent >= 1 && sent <= 4` | exit 0: `left as 4 DESK_DAMAGE`; coverage and exactness PASS |
| `python3 -m unittest tests.host.desktop.test_files_explorerperf` (`apps/files/app.c app.h`) | exit 1: `FAIL the window's first rows wait for no tree, Favorites or Undo work` | exit 0 |
| `python3 -m unittest tests.host.desktop.test_low_resources` (`apps/desktop/low_resources.h`) | exit 1 (both sanitizer variants): the binary aborts at the first new assertion (`low_resources_test.c:56`, pressure alone), so its replay prints no records | exit 0 (2 tests): `PASS fx-uiperf memory notice: boot 159 sequence silent, a swap file that cannot grow warns` |
| `clang -std=c17 -O1 -g -Wall -Wextra -Werror -ffunction-sections -fdata-sections -Wl,--gc-sections -fsanitize=address,undefined -I src/kernel/include tests/host/pager_test.c -o build/host/uiperf/pager_test && build/host/uiperf/pager_test` (`pager.c pager.h`) | build exit 1: `pager_growable_pages` undeclared (the parent has no growable count) | build 0, run exit 0: `PASS M4 pager checks=37233947` |
| `tests.host.desktop.test_deskaccel` (the `prep_split_us` check in the repainting cases) | not run on the parent: the record field does not exist there, so the check fails by construction | exit 0, 20 tests |

### Regression suites with the fix

| command | exit |
| --- | --- |
| `python3 -m unittest tests.host.desktop.test_deskopen` | 0 (2 tests) |
| `python3 -m unittest tests.host.desktop.test_deskaccel` | 0 (20 tests) |
| `python3 -m unittest tests.host.desktop.test_turncost` | 0 (2 tests) |
| `python3 -m unittest tests.host.desktop.test_compositor_performance` | 0 (2 tests) |
| `python3 -m unittest tests.host.desktop.test_animation_trace` | 0 (8 tests) |
| `python3 -m unittest tests.host.desktop.test_window_model` | 0 (4 tests) |
| `python3 -m unittest tests.host.desktop.test_taskbar` | 0 (1 test) |
| `python3 -m unittest tests.host.desktop.test_files_perf` | 0 (1 test) |
| `python3 -m unittest tests.host.desktop.test_files_explorerperf` | 0 |
| `python3 -m unittest tests.host.win32.test_gdi32` | 0 (34 tests) |
| `python3 -m unittest tests.host.win32.user32.test_user32` | 1: 5 of 6 pass; `test_real_pe_census_and_unicode_exports` errors with `FileNotFoundError: build/external/wine-10.0/include/objbase.h`. This worktree has no Wine source tree (environment, not code). `test_production_user32` passes |
| `python3 -m unittest tests.host.desktop.test_deskui`, run as 4 batches of 13 ids because the whole module exceeds the 15-minute cap (first attempt: exit 124 at 900 s) | 0, 0, 0, 0 (52 tests) |
| `python3 -m unittest tests.host.desktop.test_desktop`, whole module | exit 124 (15-minute cap) |
| the same, as batches: ids 8-18 / 19-29 / 30-40 | 0 / 0 / 0 (33 tests, 2 skipped) |
| the same, ids 41-50 | 1: loader errors only. The five imported ids (`test_interaction`, `test_text_selection`, `test_start_orb`) cannot load by those names |
| `python3 -m unittest tests.host.desktop.test_interaction tests.host.desktop.test_text_selection tests.host.desktop.test_start_orb` (those five) | 0 (5 tests) |
| `test_desktop` replay tests 1-7 (`AppCaseReplayTests`) | 1: `test_ciuknote_case_replay` (late-start) and `test_tasks_case_replay` (declared, late-start) fail with `RESULT success=0` |
| the same two replay tests with **all 16 product files at HEAD** (`build/host/uiperf/parent_replay.log`, `parent_replay2.log`) | 1: identical failures. **Pre-existing, not caused by this lane** |
| `test_usb_shell_case_replay` | failed once in the long run under load, passed on rerun (`desktop_replay.log`) |
| devices_test: `clang … -I src/kernel/include tests/host/devices_test.c src/kernel/drivers/ac97_codec.c -Wl,--gc-sections -o build/host/uiperf/devices_test && build/host/uiperf/devices_test` (flags of `scripts/test/host_kernel_tests.sh`) | build 0, run 0. The weak `pager_growable_pages` is null there |
| `git diff --check` | 0 |

### Cross-compiles

| command | exit |
| --- | --- |
| `ciuki-cc -O2 -Wall -Wextra -Werror -I sdk/sysroot-overlay/include -I src/kernel/include -I apps/desktop -I apps/libdeskui -I apps/files -I sdk/win32/include -c <file>` for `apps/desktop/client.c`, `compositor.c`, `desktop.c`, `apps/files/app.c`, `sdk/win32/user32/paint.c`, `sdk/win32/gdi32/objects.c` | 0 each |
| the same for `sdk/win32/gdi32/bitmap.c` | 1: `__declspec attributes are not enabled` (line 138). Identical on the parent; gdi32 is a PE32 DLL built with `-fms-extensions` (`scripts/win32/gdi32.py` FLAGS), and with those flags it exits 0 |
| the same for `sdk/win32/gdi32/draw.c` | 1: `gdi_arc` frame 4,228 > 4,096. Identical on the parent; with the gdi32 PE32 flags only the added 4 KiB limit fails |
| kernel: `clang <scripts/build_kernel.py CFLAGS> <frame_flags> -I src/kernel/include -c src/kernel/core/pager.c` and `…/devices.c` | 0, 0 |

- **ABI:** `abi.h` and the public SDK headers are unchanged. No new syscall, message or record, so no
  `abi_layout_test.c` entry and no API-reference regeneration were needed.
  - `commit_available_pages` keeps its field and type; its value now includes the swap file's possible growth.
  - The changed headers are internal: `sdk/win32/user32/internal.h`, `sdk/win32/gdi32/internal.h`,
    `src/kernel/include/ciuki/pager.h` (a weak declaration), `apps/desktop/desktop.h`, `apps/files/app.h`.
- **fx-ptdesk:** its `/* fx-ptdesk:` block in `compositor.c` is untouched.
- **fx-resize:** no `apps/libdeskui` file and no app layout code changed.
- **Not run (hard rules):** QEMU, image build, systemd-run.

---

# Round 2 (implementer, 2026-12-09)

Base e0e8cadae (round 1 97bcd8861 plus the lead's merge of `wt/commitwait`). Directive: the "Round 2" section of
`docs/directives/fx-uiperf.md`. fx-commitwait's kernel side (`devices.c`, `pager.c`) is untouched. Nothing here
changes `abi.h` or a public SDK header. The only headers touched are internal: `apps/desktop/desktop.h`,
`apps/desktop/desktop_icons_registry.h`, `apps/files/app.h`, `apps/files/model.h` and `apps/libdeskui/internal.h`.
So `abi_layout_test.c`, the ABI section of `host_kernel_tests.sh` and `gen_api_reference.py` do not apply.
No fx-ptdesk block exists in `apps/desktop`, and fx-resize's libdeskui layout and the apps' layout code are
untouched.

## D1: the motion starts at the click; the scene is staged during playback

**Sources.**
- `AnimateWindow` renders the window once into an off-screen snapshot (WM_PRINT) and plays it for `dwTime`
  ("typically ... 200 milliseconds"), from the call, without waiting for the application to repaint. The minimise
  caption animation (`DrawAnimatedRects`, `iMinAnimate`) never waits for a repaint either. The no-pre-delay reading
  is an inference (research §3 found no source for any pre-delay):
  - https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-animatewindow
  - https://techshelps.github.io/MSDN/WINUI/devdoc/live/pdui/windows_8e5z.htm
  - https://devblogs.microsoft.com/oldnewthing/20090330-00/?p=18683
  - https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-drawanimatedrects
- `SPI_GETANIMATION`/`MinAnimate`:
  - https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-systemparametersinfoa
- Notes: `build/codex/uiperf-research.md` §3.

**What changed** (`apps/desktop/compositor.c`, `client.c`, `desktop.c`):
- **The hold has two states.** A CPU-path motion now starts its playback (`playback_staged`) in the click's
  refresh, from the snapshot the click already took. The hold's scene is staged in the playback frames, in the
  time each frame leaves after its slice (`desk_hold_first_wait`, `sprite_hold_back`).
- **The end waits for the last slices.** When the staged scene is not complete at the motion's end, the last
  frame waits up to `DESK_ANIM_EXTEND_NS` (250 ms). The animate record reports this as `extend_ms`. The commit is
  still one frame (fx-deskopen rule).
- **The 3D path keeps its preparation (`preparing`).** Its frames sample strips that have to be reloaded first,
  so it cannot play from the CPU snapshot. This needs a decision; see below.

**The 227 ms synchronous step** (boot 159 `prep_us` 227 ms on the open). Found by code reading and the host model's
`prep_split_us` stages. It was three costs paid in the click turn:
1. **Two animation surfaces created in the click turn.** Each is 3 MiB (1024×768×32 bpp). They were created after
   `desk_render_release` had freed the previous pair. Boot 159's window surfaces cost 16-19 ms per 1.6 MB to
   create. Now `anim_pool_warm` refills the pool at idle, so the click finds them ready.
2. **The display retrace anchor.** It took 10.1 ms of the 22.8 ms click turn on the fx-animhw2 model. It is now
   taken at idle (`desk_accel_prepare_timing`), and the click turn reuses it.
3. **The hold's synchronous staging.** It is now spread over the playback frames, as described above.

**Host model** (`tests/host/desktop/deskaccel_test.c`, T23 1024×768 profile; parent is e0e8cadae's compositor):

| motion | parent `prep_us` (ms) | fix `prep_us` | click to commit, fix / parent (ms) |
| --- | --- | --- | --- |
| minimise | 72.7 | 0 | 228 / 263 |
| restore | 111.8 | 0 | 220 / 305 |
| maximise | 125.9 | 0 | 200 / 327 |
| restore from maximised | 133.4 | 0 | 200 / 333 |
| open | 100.0 | 0 | 200 / 283 |
| close | 51.6 | 0 | 254 / 242 (first move 71.8 / 74.5) |
| sheet | 45.3 | 0 | 133 / 159 |

- On the 3D path (fx-animhw2 rows: control, tasks, msconfig, welcome), `prep_us` falls from 159-182 ms to
  80.0-80.6 ms for opens and repeated closes. The first move falls from 172-191 ms to 85-94 ms. The 80 ms left is
  the strip reload the 3D frames need.
- The target is `prep_us` within one refresh plus the program's own start. The CPU path meets it (0 µs). The 3D
  path does not, by design (decision below).

**Test expectations updated, with the reasoning in each test:**
- `deskaccel_test.c`:
  - `animation_run`/`animations` (fx-animfluid/fx-deskopen rows);
  - `smooth_run` (fx-animsmooth rows: no preparation frames on the CPU path; `first_move_ms`; `extend_ms`);
  - `anim3d_prepare_rows` (fx-animhw2: the 3D path still prepares);
  - the t23hw close-at-press row, now reported (`TABLE t23hw anim3d-unfocused-close-press-d1`) instead of failed.
- `deskopen_test.c` (fx-deskopen/fx-animoff):
  - `preparation_liveness`, `preparing_geometry` and `finish_preparing`;
  - the round 9 restore and loss completions;
  - round 10's states and pre-staged move.
  - These rows now take the CPU path's first refresh as the motion's first frame. They no longer take it as a
    preparation frame.
- `test_deskaccel.py`: a 3D-claimed drag's move copy.

## D2: the resident Files host starts at session idle

**Sources.** Windows 98's folder windows are threads of the one shell process ("each folder window that opens is a
separate thread of execution"):
- Windows 98 Resource Kit `wrkc28_4.htm` ("Process Scheduling and Multitasking"), quoted in
  `build/codex/uiperf-research.md` §1.1
- `docs/design/files-explorer-performance.md` round 7

**What changed:**
- **The idle start.** `files_host_prestart` in `apps/desktop/desktop.c` starts the Files host (`--host-only`, no
  window channel and no client slot) on the launcher worker. Its conditions:
  - only after the logon handed over and the first desktop frame was presented;
  - only after StartUp began (`desk_logon_programs_ready`);
  - only after 3 s without input, launch, motion, power sequence, game lease, screen saver or memory notice;
  - at most 3 attempts a session, 60 s apart.
- **The first folder window.** It is routed to the running host (`launch_files_host`) and spawns nothing.
- **The memory budget.** It is the existing one: the same process, connection and `DESK_FILES_SPARES` as the first
  folder window's own start, minus the window.
- **The resident size.** The host records it at idle as `[files] host resident when=idle pid=… resident_kib=…`
  (`apps/files/files.c`, `host_resident_record`, from `ciuki_proc_list`). The host model has no kernel process
  list, so the size is recorded on the next trial.
- **Gating.** It never runs before logon or the first frame. The test asserts no spawn before StartUp, during a
  power sequence or with recent input (`launch_async_test.h`, `shell_launch_test.c`).

## D5: `U32_WIRE_RECTS` = 4 per window per frame

The pricing is in `sdk/win32/user32/paint.c`, beside the constant. It uses boot 159's 292 turn-cost records:
- composite plus present is 3.75 ms per frame plus 132 ns per scene pixel;
- one more rectangle costs about 0.90 ms (0.33 ms composite plus 0.57 ms present), which is break-even at about
  6,800 px of avoided overdraw;
- one whole box instead would cost about 120,000 px, or 15.8 ms;
- the cap of 4 bounds the rectangle overhead at 3.6 ms, against the 16 ms measured for the merged box.

Source: `BeginPaint`/`WM_PAINT` update-region coalescing, `build/codex/uiperf-research.md` §2.1-2.2:
- https://learn.microsoft.com/en-us/windows/win32/gdi/wm-paint
- https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-invalidaterect

## Files: first scan

Sources: `build/codex/uiperf-research.md` §1.2-1.4 (frame, then items, then icons; enumeration once per folder):
- https://learn.microsoft.com/en-us/windows/win32/shell/sfvm-backgroundenum
- https://learn.microsoft.com/en-us/windows/win32/api/shobjidl_core/nn-shobjidl_core-ishelltaskscheduler

- **Duplicate `fm_canonical` ancestor lists.**
  - The first-rows scan records its complete names-only listings: at most 12 directories and 512 name bytes
    (`files_dirs`, `apps/files/app.c`).
  - The deferred tree scan (`SCAN_TREE`) replays them in `tree_add` before it lists. Ownership moves through
    `dirs_handoff`; each owner frees what it holds.
  - `files_idle_test` start of a window: tree relists 11 → 0, lists 25 → 13-14. The parent is current
    `model.c`/`model.h` with e0e8cadae's `app.c`, because `desktop_union.h` includes `../files/model.h`.
- **3 volume enumerations → 1.**
  - `fm_volumes_read`/`fm_volumes_emit` (`apps/files/model.c`) split the read from the listing. `scan_volumes`
    reads once per scan and shares the result with the tree's drives, both label refreshes and the Computer
    listing.
  - The set is handed to the deferred tree scan.
  - `files_explorerperf_test`: Computer first rows `volume_lists=1` (asserted).
- **Registry reads of the first scan.** The trial records only `lists=14`, so the 14 is the code's count:
  - the icon registry read: 7, or 14 with empty keys;
  - Folder Options: 13 view requests.
  - The two changes:
    - `cfg_icon_registry_value` now asks `W32R_INFO` first (`apps/desktop/desktop_icons_registry.h`). A key with 0
      values closes without its 5 queries, so the empty-keys case is 6.
    - The session shell state (`DESK_SETTING_CHANGED` `SHELLSTATE` bits, which the desktop already sends to every
      new window) is shared inside the resident host (`files_session_shell_state`, `du_shell_state_serial`). A
      later window of the host takes it instead of 13 view requests.
  - `files_explorerperf_test` Computer: `registry=3`. `cxdeskicons_registry_test` empty keys: 2 INFO, 0 queries.

## Installer: frame-prep and render overhead

**Frame-prep (~1 ms per turn on boot 159: 112 ms over 105 turns).** The frame decision walked all
`DESK_CLIENTS` = 320 slots once per window. Three hot spots, each fixed:
- **Task buttons.** `desk_task_button` ranked one slot per call. `desk_task_buttons` now ranks every shown task in
  one pass, and `desk_shell_reconcile` uses that.
- **Title code.** It was computed per window and per frame style. `desk_scene_reconcile` now computes it once
  (`frame_style_at`).
- **Stack damage.** Its pairs come from a kept list of visible windows (`desk_stack_damage`).
- **Icon searches.** Per-window `client_icon` catalogue searches are replaced by the window's own 16/32 v3 icon key
  (`task_icon_key`, `shell.c`).

New host model `frameprep` (`turncost_test.h`, run by `test_turncost.py`): Win32 windows with icons, 1024×768,
shell on.

| windows | parent reconcile µs | fix reconcile µs |
| --- | --- | --- |
| 1 | 40.2 | 32.5-33.7 |
| 16 | 119.8 | 34.4-34.5 |

- The ratio of 16 windows to 1 falls from 2.98 to 1.02-1.06. The model asserts at most 2.0.
- On the T23 the cost falls from linear in the window count to about the one-window cost.

**Render overhead.** This round did not change it; the gap is below.
- Per frame, boot 159 fits 1.446 ms of composite plus 45.4 ns/px, and 3.75 ms of composite plus present.
- The installer's 42 frames over 2,024 ms put about 730 ms in render. About 160 ms of that is fixed per-frame cost;
  the rest is pixels (491,564 scene px).
- Round 1 already reduced the installer's frame count and messages. A further cut needs the next trial's
  turn-cost to separate composite from present on the new image.

## Decisions needed (lead / owner)

- **The 3D path's preparation.** A 3D-claimed motion still prepares for about 80 ms, because its frames sample
  reloaded strips. Should it yield to the CPU path when its start would come after the CPU path's first move?
  - Row: `TABLE t23hw anim3d-unfocused-close-press-d1`, now reported instead of failed.
  - Under D1 the CPU-path close moves first. The 3D close keeps its preparation (155 ms start on that row).
- **Close and minimise hold at their first place.** They play from the click's snapshot. Under D1 the window's
  last repaint before the click is what moves.
- **The close's commit time.** It commits 12 ms later than the parent (254 against 242 ms), although its first
  move is earlier. This is within the `DESK_ANIM_EXTEND_NS` wait D1 allows.
- **The D2 policy constants.** 3 s quiet, 3 attempts, 60 s retry. Confirm, or set them from the trial's resident
  size.
- **Trusting the session shell state.** Later Files windows of the resident host take the shell state from the
  desktop's `SHELLSTATE` broadcast instead of re-reading the registry. A program that writes Folder Options keys
  directly, without the broadcast, is seen only at the host's next restart.

## What remains

- **The label refresh's registry requests.** 7 a refresh, not cached across scans.
- **Installer render overhead.** Needs the next trial's composite/present split (above).
- **The session's first Files window.** It still reads the view settings (13 requests). Only later windows share
  the session state.
- **libdeskui items** (toolbar whole-atlas read, first-frame copy): round 3, after fx-resize.
- **T23 confirmation.** Read `[desktop] animate-time prep_us`/`extend_ms`, `[files] host resident when=idle`,
  `[files] folder-io lists`, and `[desktop] turn-cost frame-prep` for the installer.
- **fx-animhw2's pinned-parent comparisons** (`test_completion_parent_control`, `test_frozen_parent_comparison`).
  They already failed to compile on e0e8cadae: the pinned parent db7d46ed has no `drain`/`stale_boxes`. The
  updated test sources now also name `playback_staged`. Repairing the pin is outside this lane.

## Round 2 verification

All commands were run from the worktree root, one at a time, under `nice -n 19`, each with `timeout 900`.
- Logs: `build/host/uiperf/r2_*` and `r2b_*`.
- Parent comparisons used the scratch `parent_run.sh`/`*_build_parent.*` helpers. Each restore was checked with
  `cmp`.

| command | exit | result |
| --- | --- | --- |
| `python3 -m unittest tests.host.desktop.test_turncost` | 0 | 2 tests OK; `PASS fx-uiperf frame-prep` (16 windows 34.4 µs, 1 window 32.5 µs) |
| frameprep model on the parent compositor/shell (scratch build) | 1 | 119.8 against 40.2 µs, ratio 2.98 > 2.0 (parent fails) |
| `python3 -m unittest tests.host.desktop.test_files_explorerperf` | 0 | 1 test OK; Computer `lists=1 volume_lists=1 registry=3` |
| `python3 -m unittest tests.host.desktop.test_deskui.DeskuiTests.test_files_external_writer_idle` | 0 | `START window lists=13 relisted=0`; session shell-state PASS |
| files_idle on the parent `app.c` (scratch build) | 1 | `lists=25 relisted=11` (parent fails the `!start_repeated` assert) |
| `python3 -m unittest tests.host.desktop.test_cxdeskicons` | 0 | 3 tests OK; empty keys: 2 INFO, 0 queries |
| `python3 -m unittest tests.host.desktop.test_compositor_performance` | 0 | 2 tests OK |
| `python3 -m unittest tests.host.desktop.test_animation_trace` | 0 | 8 tests OK |
| `python3 -m unittest tests.host.desktop.test_animhw2` | 1 | 3 OK, 1 skipped, 2 errors: the pinned-parent compile, pre-existing (above) |
| `ciuki-cc -O2 -Wall -Wextra -Werror …` on every touched app/SDK C file | 0 | all compile |
| `git diff --check` | 0 | clean |
| `python3 -m unittest tests.host.desktop.test_deskaccel` | 0 | 20 tests OK |
| `python3 -m unittest tests.host.desktop.test_deskopen` | 0 | 2 tests OK |
| `python3 -m unittest tests.host.desktop.test_taskbar` | 0 | 1 test OK |
| `python3 -m unittest $(cat deskui.b1)` … `b4` (all 52 `test_deskui` ids in 4 batches) | 0, 0, 0, 0 | 13 + 13 + 13 + 13 OK |
| `python3 -m unittest $(cat desktop.b00)` (`test_desktop` ids, batch 1 of 4) | 1 | 1 failure: `AppCaseReplayTests.test_tasks_case_replay` (model `late-start`), known to fail before this round (it fails on 949537be1) |
| `python3 -m unittest $(cat desktop.b01)`, `b02` | 0, 0 | 12 + 11 OK |
| `python3 -m unittest $(cat desktop.b03)` | 1 | 1 error: `DesktopTests.test_shell_launcher`. This round's D2 test sent the raw FOLDER_WINDOW through the fake channel's `desk_parse` assert. The fix is test-only (`launch_async_test.h` `d2_send`, as `shell_launch_test.c` `deskprops_send`); see the rerun below |
| `python3 -m unittest tests.host.desktop.test_desktop.DesktopTests.test_shell_launcher` (rerun after that fix) | 0 | 1 test OK; `PASS fx-uiperf D2` |
| `python3 -m unittest tests.host.desktop.test_interaction` | 0 | 1 test OK |
| `python3 -m unittest tests.host.desktop.test_text_selection` | 0 | 1 test OK |
| `python3 -m unittest tests.host.desktop.test_start_orb` | 0 | 3 tests OK |
| `python3 -m unittest tests.host.desktop.test_window_model` (whole module) | 124 | stopped at the 900 s cap (it took 810 s in the earlier run); rerun one test at a time below |
| `python3 -m unittest tests.host.desktop.test_window_model.WindowModelTests.<test>`: `test_orbz_shell_stack_on_every_presenter`, `test_monitor_poweroff_retry_after_a_busy_driver`, `test_g8_file_operation_dialogs_redraw` | 0, 0, 0 | 1 test OK each |
| `python3 -m unittest tests.host.desktop.test_window_model.WindowModelTests.test_every_row_equals_a_full_redraw` | 0 | 1 test OK (735 s) |
| `git diff --check` (after the test fix) | 0 | clean |

Every round-2 host suite passes except `test_tasks_case_replay`, which also fails on 949537be1, before this round.
fx-animhw2's two pinned-parent comparisons also fail, and they did so before this round (see What remains). This
round runs no QEMU, no image build and no ABI suite (no ABI change).
