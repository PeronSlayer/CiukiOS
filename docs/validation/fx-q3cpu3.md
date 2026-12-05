# fx-q3cpu3 — what a BCI store costs after fx-q3cpu2, and the feed that does not wait

Directive `docs/directives/fx-q3cpu3.md` (2026-12-05). Worktree `wt/q3cpu3` from `467ff09a3` (upd13k).

Evidence read: the trial machine's network logs of package upd13g, boot 124 (lines 2428-10554, pid 26) and of
package upd13k, boot 131 (lines 14087-24090, pid 38), both Quake III 1.32 at 1024x768x16 (private, read in place,
never copied here; the figures below are aggregates of their per-second records), and the symbols of the upd13k
build (`VMM.ELF`, `modules/SAVAGE.dbg` at `ro=c1000000`). Every figure under "expected" is an expectation, not a
measurement. Nothing here was run in QEMU or on hardware.

## 1. Sources

- Linux v6.1.100 `drivers/gpu/drm/savage/savage_bci.c`, pinned copy `third_party/linux-savage-drm/savage_bci.c`
  (<https://git.kernel.org/pub/scm/linux/kernel/git/stable/linux.git/tree/drivers/gpu/drm/savage/savage_bci.c?h=v6.1.100>;
  line numbers of the pinned copy):
  - `savage_fake_dma_flush` 523-558: one `BEGIN_BCI(used)` per faked-DMA page (1024 words), then one `BCI_WRITE`
    per word. `BEGIN_BCI(n)` is `dev_priv->wait_fifo(dev_priv, n)`: the page is admitted whole or not at all.
  - `savage_bci_wait_fifo_shadow` 53-79: with a status page, the wait ends when status word 0 is below
    `bci_threshold_hi`. It never learns the room; its debug check states the guarantee
    (`n > cob_size + SAVAGE_BCI_FIFO_SIZE - threshold`: "more than guaranteed space in COB").
  - `savage_bci_wait_fifo_s4` 103-123: without a status page, the wait reads `SAVAGE_ALT_STATUS_WORD0`
    (MM48C60) and ends at `used <= cob_size + SAVAGE_BCI_FIFO_SIZE - n`: the exact rule.
  - `savage_driver_firstopen` 596-630: "Don't make MMIO write-cobining!"; the MMIO range, which holds the BCI
    window, is never given a write-combining MTRR. Only the frame buffer and the aperture are.
- xf86-video-savage 2.3.9, pinned in `third_party/xf86-video-savage-2.3.9/upstream/src`
  (<https://gitlab.freedesktop.org/xorg/driver/xf86-video-savage/-/tree/xf86-video-savage-2.3.9/src>):
  - `savage_driver.c` 1598-1603: "DMA is not supported on SuperSavages": the faked DMA is upstream's path there.
  - `savage_driver.c` 1937-1939: `bciThresholdHi = cobSize/4 + 32 - 2560`, `bciThresholdLo = bciThresholdHi -
    2560`; `savage_accel.c` 166-180: the thresholds go to MM48C10 and the status page is enabled in MM48C0C and
    MM48C18. The chip rewrites status word 0 when the queue crosses a threshold.
  - `savage_driver.c` 454-474 `ShadowWaitQueue`: the page rule of the 2D queue; 501-516 `WaitQueue4`: the exact
    rule on MM48C60.
  - `savage_driver.c` 505-506, 1212-1218: `if (!psav->NoPCIRetry) return 0;` — with the `pci_retry` option the X
    driver does not wait for the queue at all, because the chip holds a write it has no entry for on the bus.
    This is the only upstream statement that a store into a full queue is neither lost nor refused: it costs time.
    `NoPCIRetry` is the default (the driver waits), and the port sets it (`ddx.c` 789).
  - `savage_driver.c` 3039-3052: the BCI window is `MapBase + 0x10000` of the `VIDMEM_MMIO` mapping: not
    write-combined in X either.
- Mesa 7.11.2 `src/mesa/drivers/dri/savage`, pinned in `third_party/mesa-7.11.2`
  (<https://gitlab.freedesktop.org/mesa/mesa/-/tree/mesa-7.11.2/src/mesa/drivers/dri/savage>):
  `savageioctl.h` 58-63 `FLUSH_BATCH` is `savageFlushVertices` plus `savageFlushCmdBuf` (one command-buffer
  submission); `savagestate.c` 621-627 `savageDDScissor` calls it for every `glScissor`; so do
  `savageTimestampTextures` (`savagetex.c` 1741) and the swap. The submissions of a frame therefore follow the
  number of views and 2D/3D switches the application draws, not the number of words.
- CiukiOS: `docs/validation/fx-q3submit.md` (the deferred queue), `fx-q3cpu2.md` (the store loop's safe point),
  `fx-savageagp.md` and the comment block at `owner.c` 176-222 (no low-water mark: owner decision 2026-11-21),
  `docs/design/win98-class-resource-management.md` R1.
- This is the Win32 display path; nothing here involves DOS sessions (neither Windows 9x V86 nor NT NTVDM).

## 2. The two sessions

Per-second medians of the seconds with ten frames or more (234 and 236 seconds); session totals from
`[3d] mesa close`.

| | upd13g, boot 124 | upd13k, boot 131 |
| --- | --- | --- |
| frames a second, median (p10 - p90) | 34 (26 - 42) | 28 (19 - 49) |
| `user_ms` a second / a frame | 398 / 11.7 ms | 488 / 17.4 ms |
| `kernel_ms` a second / a frame | 278 / 8.2 ms | 321 / 11.5 ms |
| `[3d] sleep sleep_us` a second | 169 ms (FIFO sleeps 144) | 22 ms (FIFO sleeps 0) |
| `[3d] driver submit_us` a second | 387 ms | 198 ms |
| `[3d] gpu busy_us` a second | 380 ms | 404 ms |
| BCI words a frame (session) | 46,600 | 55,600 |
| draws a frame | 47.3 | 73.5 |
| command-buffer submissions a frame | 10.2 | 22.4 |
| fences a frame | 7.9 | 19.6 |
| words a draw | 986 | 757 |
| BCI words a second (session mean) | 1.58 million | 1.71 million |
| store loop, profile samples a second | 56 in the loop + 82 in the clock calls + 12 in `cpu_point` = 150 | 125 in the loop |
| **store loop a word** | **95 ns** | **74 ns** |

### 2.1 The store loop did not double: 95 ns a word became 74

The directive's table compares the module's samples (58 against 120 ms a second). In upd13g the loop called
`ktime_cycles`, `ktime_tsc_per_ms` and, every 64 words, `cpu_point` between two stores; an uncached store that the
bus has not taken yet does not stop the processor at the store but a few instructions later, when its store
buffer is full, so most of the store's time was sampled inside those calls (buckets `c03ad6c0`, `c03ad680`,
`c0331e00` of the upd13g build). Loop and calls together were 150 samples a second for 1.58 million words. In
upd13k the calls are gone (`SAVAGE.dbg`: the loop is `hw_write_bci+0x50..+0x64`, all of it in the 64-byte bucket
`c100ad00`) and the same accounting gives 125 samples for 1.71 million words.

By window of 600 frames (`[3d] mesa frame=` records) the cost is 92 - 104 ns a word in upd13g whatever the scene
and 65 - 92 ns in upd13k. fx-q3cpu2 removed about 21 ns a word (about 36 ms a second), not the 60 - 80 its
estimate assumed: the estimate took the clock calls' samples for the calls' own cost.

### 2.2 Two prices for a word

In upd13k the cost of a word depends on how it reached the BCI. Per second, with the session's words split into
the words handed over from the deferred queue (`[3d] defer drained_words`) and the rest (words written directly in
front of an empty queue; the second's total estimated from `verify_us`, which sums to the close record's total
within 0.4 %), a least-squares fit of the loop's samples over the 256 seconds gives:

| words | cost | with the engine's busy share b of the second |
| --- | --- | --- |
| written directly | 55 ns | 62 - 12 b ns (5 - 95 %: -24 to -2) |
| handed over from the queue | 99 ns | 57 + 100 b ns (5 - 95 %: 59 to 142) |

Checks on subsets, without the fit: the 62 seconds with under 10 % of their words from the queue cost 50 - 58 ns a
word at any busy share (menus among them, at 48 frames a second); the 38 seconds with over 70 % from the queue
cost 77 ns at a busy share under 30 %, 86 at 30 - 45 %, 91 at 45 - 60 % and 131 above 60 %. By window, the cost
follows the queue's share of the words: 55 - 58 ns at 0 %, 65 at 24 %, 72 at 35 %, 78 at 46 - 53 %, 92 at 60 %.

So the hypothesis of the directive holds for the queue's words and only for them: a word handed over while the
engine works through a backlog costs up to twice the bus's price, and more the busier the engine is. A word
written in front of an empty queue costs the bus's price whatever the engine does. 142 of the session's 405
million words went through the queue; their excess over 55 ns is about 26 ms a second over the session and about
40 ms in the heavy windows: about 1 ms of a 36 ms frame.

What the logs cannot say is which mechanism holds the bus. Two candidates fit the figures:

1. The queue is really full for some stores. The hand-overs feed on the status page's word, which the chip
   rewrites only at a threshold crossing; if that update is late while stores follow each other without a gap,
   the feed writes through the crossing and the last words of every hand-over arrive at a full queue, where each
   costs the engine's time for one entry (X's `pci_retry` behaviour). The qualification measured the page's lag on
   an idle bus only.
2. The chip takes words more slowly while its engine renders with a backlog (its memory serves the engine and the
   overflow buffer together).

A share of the excess (an estimated 10 - 15 ns a word) is the queue's own: its words are read back from memory
the game's work has pushed out of the cache.

The new `[3d] store` record (section 4) separates the candidates on the trial machine: with the first, a few
bursts are very slow (`queue_stalled`) and the others cost the bus; with the second every burst of a hand-over is
slow alike (`queue_slow` close to the bursts) and nothing software does changes it.

### 2.3 Draws and submissions: the scene, not a lane

- Between upd13g and upd13k nothing changed in when Mesa submits: `git diff 7bef4623c 467ff09a3` touches
  `sdk/mesa/drivers/savage/savage.c` (the skipped vertex prefix, computed inside a submission) and
  `savage_wire.c`; `third_party/mesa-7.11.2` and `sdk/win32/opengl32` are unchanged. The kernel counts a
  submission per CMDBUF control, and it never asks for one (`partial=0`).
- A submission is one `savageFlushCmdBuf`; Mesa makes one for every `glScissor` (section 1), so their number
  follows the views a frame draws. Submissions a draw went from 0.22 to 0.31 and words a draw from 986 to 757:
  more and smaller pieces, as a view with many small models and a head-up display has.
- The game ran other code: the profile's `quake3.exe` bucket `0040b380` takes 11 samples a second in upd13k and is
  not among the 28 most frequent buckets of upd13g; upd13g holds 1200 consecutive frames of exactly 37,335 words,
  37.0 draws and 9.0 submissions (a still view).
- What a submission costs by itself is small: the windows' kernel time beyond their words leaves at most about
  40 us a submission, so twelve more a frame are about 0.5 ms.

The frame is longer by 6.3 ms (29.4 to 35.7 ms at the medians): the game and Mesa in user mode take 5.7 ms more,
the kernel 3.3 ms more for 19 % more words and twice the submissions, and the FIFO sleeps are 4.2 ms shorter
(fx-q3submit); the remaining 1.5 ms is outside the game's process. The kernel's cost a word fell from about 171 to about 137 ns (`control_us` without its waits). The
two sessions are not the same scene, and the lower frame rate of upd13k is the scene's.

## 3. Decision and change

The feed that does not wait (the deferred queue's hand-overs without a wait, and the direct feed in front of the
queue while it is active: `bci_budget.nowait`) takes its credit from the exact count instead of the status page's
word. `src/kernel/drivers/video/s3savage/owner.c` `fifo_space` and `fifo_send_budget`:

- One MM48C60 read gives the used entries (the register and rule of `savage_bci_wait_fifo_s4` and X's
  `WaitQueue4`; the path already serves the port when the status page is off). The room is counted down by the
  words written since, so no word is written on an older observation, and a new read is needed only when the
  counted room is gone.
- With the status page on, the room ends at `bci_threshold_hi`, the bound of the page rule. No word is written
  that either upstream rule would refuse; the 2560 entries above the threshold stay free.
- A burst is admitted whole (the faked-DMA page of 1024 words, or the rest of the words when shorter), as
  `BEGIN_BCI(n)` admits n. A queue at its bound is refused once and the words stay in the deferred queue: it is
  not fed entry by entry at the engine's pace.
- The credit read is not preceded by a delay: the burst written before it paces it.

Unchanged: every caller that waits (a ticket, a finish, a full queue, any client without the deferred queue,
qualification, 2D) keeps the page rule and its sleeps; the word order, the fences and tags, the page size, the
store loop and its safe point (R1), hang containment (`fifo_timeout` across the hand-overs), the status page for
the event tags. Mesa and the Linux savage DRM are untouched; `mesa_drm.c` is not edited.

Why this and not a threshold of our own: a low-water mark was tried and removed on the owner's decision
(fx-savageagp). Both rules used here are upstream's; the choice between them for a caller that must not wait is
the port's, and the exact rule is the one that cannot write into a full queue.

Evidence record, new, once a second (`savage3d_owner.c`, counters in `savage2d.h`, timed in `fifo_send_budget`,
two clock reads per burst of 256 words or more):

`[3d] store pid= direct_words= direct_us= direct_slow= direct_stalled= queue_words= queue_us= queue_slow=
queue_stalled= wait_words= wait_us= wait_slow= wait_stalled= bursts= max_us= exact_reads= exact_blocked=`

`direct`: the feed in front of an empty queue; `queue`: hand-overs that do not wait; `wait`: hand-overs that
wait. `slow`: bursts at 100 ns a word or more; `stalled`: at 400 ns or more (the chip holding the bus, or the
writer preempted at the loop's safe point; the classes are preempted alike). Nothing is decided from the record.

Cost of the change: `[3d] feed mmio_reads` rises by `exact_reads`, about one a submission and one a hand-over
(an estimated 700 - 1500 a second, 1 - 2 ms).

## 4. Expected effect at 1024x768x16

| | upd13g | upd13k | after (expected) |
| --- | --- | --- | --- |
| store loop a word | 95 ns | 74 ns | 58 - 74 ns |
| store loop a second (1.7 million words) | 150 ms | 125 ms | 100 - 125 ms |
| store loop a frame (55,600 words) | | 4.1 ms | 3.2 - 4.1 ms |
| frame at the median | 29.4 ms | 35.7 ms | 34.7 - 35.7 ms |
| frames a second, same scene as boot 131 | | 28 | 28 - 29 |

The range is the two mechanisms of section 2.2: the low end if the hand-overs' slow words are stores into a full
queue, no gain if the chip is slow whenever its engine renders. The record decides. The gain is at most about
1 ms a frame; the distance to 30 frames a second in the scene of boot 131 is 2.4 ms, and it is in the game's and
Mesa's user time and in the store loop's bus price (section 6).

## 5. Host tests

- `tests/host/savage_submit_defer_test.c` (in `test_mesa_savage.py`), new case `exact_credit` and model: the
  model chip rewrites status word 0 only at a threshold crossing and only in a gap between BCI stores
  (`threshold_page`, `page_gap_ns`: the model's assumption, not a measured chip figure) and holds a store it has
  no entry for until the engine frees one (`retry`). On the production owner:
  - a CPU-bound and a GPU-bound load of 8 frames: no store of a submission is held; the hand-overs without a wait
    cost the bus (`queue_stalled=0`, 110 ns a word in the model); the credit reads are bursts apart
    (`exact_reads * 64 <= words`); the BCI stream is word for word that of a chip with an exact page;
  - polls in front of a queue at its bound: each writes a whole page, the rest of the queue, or nothing; the
    queue never passes `bci_threshold_hi`; no store is held.
  **Fails on the old code**: it does not compile there (no `store`, `exact_reads`); with the old feeding rule
  under the new counters (the page word for every feed, one entry asked) the GPU-bound load has 148 held stores
  (146 ms), `queue_stalled=20` at 706 ns a word, and the poll case passes the threshold at every poll.
- The fx-q3submit cases of the same file run unchanged on the new rule (same streams, same sleep counts).
- `tests/host/test_kernel_latency.py` (the store loop under the presenter, R1) and the other suites: results in
  `build/codex/q3cpu3-report.md`.

## 6. Named, not changed

- **The bus price of a store, 55 ns.** At 1.7 million words a second it is about 94 ms, 3.1 ms a frame, with
  nothing between the stores any more. Lowering it means writing the BCI window through a write-combining
  mapping, which neither Linux ("Don't make MMIO write-cobining!") nor X does: a deviation, proposed to the owner
  in the report, not implemented.
- **The game's and Mesa's user time**, 17.4 ms a frame in the scene of boot 131. The profile's top lists replace
  about 300 (pages) and 360 (64-byte lines) samples a second, so about 130 ms of kernel time and most of the user
  time had no address; section 8 adds the record that attributes them.
- **Mesa's submission per `glScissor`** (section 2.3): upstream behaviour; about 40 us each.
- **The hand-overs that wait** keep the page rule. If `[3d] store wait_stalled` shows held stores there, the same
  exact rule can serve them (they would sleep instead of holding the bus).

## 7. To check on the trial machine

Quake III at 1024x768x16, a scene comparable to boot 131 (a match with the head-up display):

- `[3d] store`: `queue_us * 1000 / queue_words` against `direct_us * 1000 / direct_words` (boot 131, from the
  profile: about 99 against 55 ns). Close to each other: the held stores are gone. `queue_stalled` near 0 and
  `queue_slow` near the queue's bursts: the chip is slow while its engine renders (mechanism 2), nothing more to
  gain here. `wait_stalled` above 0: the waiting hand-overs hold the bus.
- `[3d] prof64` bucket of `hw_write_bci` (new address: name it with the new `SAVAGE.dbg`): from 125 samples a
  second towards 100 at the same words (`[3d] mesa frame=` words over the same frames: 74 ns a word in boot 131).
- `[3d] feed mmio_reads`: up by `exact_reads` (700 - 1500 a second expected); `shadow_reads` down.
- `[3d] queue fifo_max` and `fifo_avg`: now sampled by the credit reads; `fifo_max` at or under 30240 in the
  seconds without waits (`fence_sleeps=0`, `backpressure=0`).
- `[3d] defer`: `returns`, `drains`, `drained_words` as in boot 131; `dry` still near 0 of `checks` (the engine
  must not run out of work while words wait); `backpressure` not higher.
- `[3d] second frames`: 28 - 29 at the median in a comparable scene (28); not lower.
- Unchanged: `[3d] sleep fifo_sleeps=0`, no `[accel] savage 3d-hang`, no `event-late`, `[3d] mesa close ...
  error=0 rejected=0`, `[3d] mesa defer state=close ... dropped_words=0`, no `[audio] transport error-halt`.
- Visible: frame order, menus and pointer, level load, Alt-Tab and quit as before.

## 8. Round 2 (2026-12-05): every sample attributed, `[3d] prof-regions`

Lead's decisions on round 1: the exact credit rule with the status page on is accepted; the write-combining
mapping is not implemented (it goes to the owner); the profile gets a per-region sum.

- `src/kernel/core/lease_perf.inc`: the lease profile counts every sample of the game's process in an exact table
  of 4096 16-bit counters, one per 1 MiB of address space (8 KiB, static, no replacement, one increment a sample
  in the timer interrupt, no allocation). Once a second, after the existing records and only when the second has
  samples:

  `[3d] prof-regions pid= samples= exe= dll= gate= kernel= rest= top=RRR:COUNT,...`

  `top`: the 16 largest regions, RRR the address >> 20 in hex; `exe`: samples below 10000000; `dll`: up to
  7fdfffff; `gate`: the shared page and system-call gate at 7ffe0000; `kernel`: the rest; `rest`: the samples of
  the regions not printed. `exe + dll + gate + kernel = samples` and the printed counts plus `rest` are `samples`:
  nothing is replaced. A region is a module or part of one: the log's `[win32] module pid= name= base=` records
  give each DLL's region, the kernel image and the loadable modules (`[kmod] loaded ... ro=`) have their own.
- The window is cleared in place (`memset`) instead of through a temporary of its size.
- `apps/hwreport/log_schema.inc` regenerated with `scripts/gen_log_schema.py` for the two new records
  (`[3d] store`, `[3d] prof-regions`); `test_testerlogs` requires it current.
- `scripts/symbol_map.py` is unchanged: its `profile` command matches `[3d] prof` and `[3d] prof64` only and
  ignores the new record. Naming the regions from the module records there is a small follow-up.

Host test: `tests/host/lease_perf_test.c` (in `test_q3perf3.py` `test_accounting`): the first window's ten samples
by region and class; a window of 969 samples in 22 regions, where the page list replaces most of its pages:
classes exact, 16 regions printed largest first, `rest` exactly the others; no record for a second without
samples; other processes not counted; every line under 240 bytes. **Fails on the round 1 code** (no record).

To check on the trial machine: `[3d] prof-regions` once a second during a game; `exe + dll + gate + kernel`
equal to `[3d] prof samples`; `rest` small against `samples`. Reading for the next lane: the share of
`quake3.exe` (region 004), of each DLL region against the `[win32] module` bases (opengl32 and Mesa, user32,
msvcrt, wsock32), of the kernel image (c00 - c06) and of the Savage module (c10).
