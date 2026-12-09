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
