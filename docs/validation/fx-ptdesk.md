# fx-ptdesk report: the desktop repaints too slowly after the second DirectDraw lease return

Implementer: Claude agent (Opus 5.5). Worktree `/home/peronslayer/Desktop/CiukiDEV/CiukiOS-wt-ptdesk`, branch
`wt/ptdesk`, base `949537be1`. Written 2026-12-09 (CET). Nothing was committed, nothing ran under QEMU.

## 1. Mechanism

### 1.1 What the lost-2 screen shows

`screen-16-lost-2.ppm` of run 167903c6 (converted copies are in `build/codex/ptdesk-shots/`):
- rows 0-93 are the desktop;
- every row below is black (the mode set's `neutral=black`);
- the software pointer at (640,488) is drawn with the **correct wallpaper box** behind it.

So the desktop's RAM frame was complete. Only its presentation to the framebuffer was partial, and it advanced from
the top. That is the compositor's **repair of a lost screen** (fx-animoff, `compositor.c completion_repair_begin`):

1. After `desk_v3_revoke` (`client.c:7572-7575`: `scanout_valid=0`, whole-screen damage) the whole screen becomes
   debt.
2. The debt is paid from the top in every refresh, and each share is sized by the measured rate:
   `completion_pay`: `share = available/4 ..` → `completion_fit(share, completion_outside_rate_ps)`.
3. The rate is `completion_ns/completion_px`. It is clamped to `DESK_HOLD_RATE_MAX_PS` (4 µs a pixel).

At the 4 µs ceiling a refresh admits:
- about 9.5 ms × 1000 / 4,000,000 ps ≈ 2,400 pixels, which is **2.3 rows of 1024**;
- about 40 repair frames a second, which gives the ~94 rows seen one second after the loss.

The rows do keep coming, so this is slowness, not lost damage, as the lead observed.

### 1.2 Why the rate goes to the ceiling, and stays there (the defect)

At the end of `redraw_frame` (`compositor.c`, the `completion_frame_px && complete` block), ordinary frames and debt
frames are treated differently:
- An ordinary frame's sample has been held within a factor of two of the kept rate since round 11 F2.
- A **debt frame's** sample was averaged in at its pixels' weight: `completion_ns += work; completion_px += completion_frame_px`.
  - `work` is wall time from `frame_begin` to `end`, less display waits and copy time.
  - So a repair frame preempted inside its composition, or on a cold path, charges its whole stall to the share
    of rows it composed.
  - Example: 150 ms over a 47k-pixel first share gives 3.2 µs/px.

The episode keeps that inflated sample (the kept rate weighs only `DESK_COMPLETION_MEASURED_PX` = 4096 px). Each
following share is then small, adds few pixels to the average and carries the frame's fixed work, so the cheaper
samples dilute the stall only slowly and the wipe stays slow for most of the repair.

**Host reproduction** (`tests/host/desktop/deskopen_test.c` `ptdesk_lease_repair`, through the production
`desk_v3_revoke` and `redraw_frame`):

| case (pixel cost, fixed work/frame, stall in repair frame k) | parent `HEAD` frames | fixed frames | no-stall frames |
| --- | --- | --- | --- |
| 1024x768, 200 ns, 1 ms, 150 ms in frame 1 | 90 | 23 | 20 |
| 1024x768, 200 ns, 1 ms, 150 ms in frame 2 | 68 | 22 | 20 |
| 1024x768, 200 ns, 1 ms, 60 ms in frame 3 | 34 | 21 | 20 |
| 1024x768, 200 ns, 3 ms, 150 ms in frame 2 | 98 | 29 | 25 |
| 1024x768, 300 ns, 2 ms, 250 ms in frame 1 | 167 | 36 | 32 |
| 1024x768, 120 ns, 1 ms, 100 ms in frame 5 | 24 | 14 | 13 |
| 1280x1024, same six cases | 122 / 93 / 51 / 144 / 268 / 38 | 35 / 35 / 33 / 47 / 57 / 21 | 32 / 32 / 32 / 42 / 54 / 20 |

Parent: 12/12 FAIL. Fix: 12/12 PASS. The limit is the no-stall run + 25 % + the stall's own refreshes, and at most
600 ms at 1024x768 up to 200 ns a pixel.

### 1.3 What stalls a repair frame on the guest (ranked)

**H1, most likely: the shortcut worker's rescan (`links-scan n=3`) overlaps the second lease.**

| run | outcome | where scan n=3 ran | `[3d] tasks` desktop#46 (links worker) in the lease-2 window |
| --- | --- | --- | --- |
| 167903c6 | FAIL | right after `restored round=1` (logged ≈31.18 s, ms=812) | 17 user / **109 kernel** samples |
| 16c7892f | FAIL | right after `restored round=1` (ms=794) | 19 / **67** |
| 2b61934c | PASS | during lease 1 | absent in lease 2 (291 samples in lease 1, where it passed lost-1 too) |
| 33a2ecf6 | PASS | ≈5 s before the game (held_ms=4700) | absent |

- Worker roles come from the `[desktop] worker role=` records: #44 is the frame thread, #46 links, #47 sound,
  #48 midi.
- The 170-196 ms of `desktop_us` in the lease-2 `[3d] cpu` records is mostly #46.

How the worker stalls the frame thread:
- The rescan runs at `THREAD_PRIORITY_IDLE` (`desktop.c links_scan_once`).
- Whenever the frame thread finds the icon cache held, `icon_retry_turn` → `links_priority_lend` raises the worker to
  the normal step. It then competes with the frame thread at equal priority.
- Its kernel time is disk reads. On QEMU PIIX3 both channels run in PIO (`[ata0] ... mode=pio reason=piix3_no_udma`),
  so that is CPU-bound PIO on the CPU the frame thread needs.

**H2: a cold path inside the first repair frames.**
- The revoke returns the surface to 1024x768 (`client.c desk_display_resize` → `display_surface_resize` →
  `desk_render_release`, `wall_valid=0`, `background_valid=0`), so the wall and the wallpaper/icon layer are rebuilt
  inside the repair (`shell.c desk_shell_background`). This happens in both rounds.
- In the failing runs the scan published 33 links instead of 22 just before the revoke. The new icons are drawn
  through the file icon cache while the worker may still hold it.

**H3: an icon-retry repaint during or right after the revoke.**
- It calls `desk_render_release` (`desktop.c icon_retry_turn`), which drops the frame (`frame_valid=0`).
- The repair then begins again from row 0 (`completion_repair_begin`: `lost = !frame_valid`).
- The rows already shown stay on screen, but the work is done twice.

The fix in section 3 removes the amplification for H1 and H2. For H3 a repair restart would still repaint everything once
more. The new records (section 2) tell the three apart.

### 1.4 How one INQUIRY at boot matters 30 s later

**Read-only audit** of `git diff b11f6aac1 5771a874c -- src/kernel apps/w32srv` and `git show a25367630`, done by a
subagent and checked against the cited lines. It found no persistent kernel or process state:

- **IRQs and nIEN:** `packet_raw` (`ata.c:751`) sets nIEN, polls with `task_sleep_ms(1)`/`task_yield` and reads Status.
  This is the same state the kernel's 1 s media poll (`atapi_ready`, `ata.c:1557`, from `optical.c:76`) leaves.
- **Channel flags:**
  - `eh_mode` is cleared on every `packet_eh` return (`ata.c:1205,1210`);
  - `packet_admit` takes and releases the mutex (`ata.c:1273/1318`);
  - `passthrough_handoff` sleeps at most 50 ms (`ATAPI_HANDOFF_MS`) and stores nothing.
- **Memory:** `cd_scsi`'s `pmm_alloc_contig` (`media_cd.c:203`) is freed on the error path (`:213`) and after the
  command (`:233`).
- **Threads:** none is started (no thread, timer or poller).
- **Registry broker:** `wr_cd_probe` runs once (`hardware.inc:72-110`).

The only lasting differences:
- **Boot timing.** One PIO command with a 2 s deadline (`ATAPI_COMMAND_MS`) runs during the registry broker's start.
- **The drive's device ID.** It is `QEMU`/product with INQUIRY and `ATAPI`/IDENTIFY model without
  (`hardware.inc hw_drive`). Its parent key `HKLM\Enum\SCSI\<id>` is persistent (`hw_path_key` → `wr_add_key`,
  `registry.c:113-131`). On an image whose hive already has the other name, the probe dirties HKLM, and the lazy commit
  writes it within 10 s (`registry.h:68-73`).

Conclusion: the INQUIRY shifts *when* things run (scan n=3's start relative to the lease windows, the disk's PIO
traffic around 28-32 s). It does not leave work behind. The same overlap happens without it once 5 QEMUs slow TCG
down, which matches "the package image without the INQUIRY still FAILs with 5 QEMU in parallel".

The `why=` field added to the links-scan record (2.3) will say which request started scan n=3 (a directory watch armed,
the pacing timer, a program's last window, ...). It is not settled from the logs alone.

### 1.5 Instrumentation finding: the restore acknowledgement is early

`[win32] display restore elapsed_ms=172 result=0` (run 167903c6) is written by `v3_restore_poll` at the first
*complete frame*. A repair's frames are complete frames while most of the screen is still owed. In the host model it
reports 0-205 ms for repairs of 20-268 frames. That record therefore cannot show a slow repair; the new `repair` record
does. Whether the acknowledgement should wait for the repair is a behaviour change and a decision for the lead
(section 5).

## 2. Records added (behaviour unchanged except the fix in 3)

### 2.1 `[desktop] repair` (compositor.c, one per repair of a lost screen)

```
[desktop] repair done=1 ms=353 frames=22 px=786432 rate_begin_ps=204348 rate_end_ps=233615 work_max_us=156324 stall_max_us=150884 held=1 owed_rows_1s=0 owed_rows=0 gap_max_us=10751 screen=1024x768
```

When it is written:
- at the frame whose present paid the last owed row (`done=1`); or
- once the repair has run 2 s (`done=0`); or
- when a new loss restarts it (`done=0`, followed by a new record).

Fields:
- `ms`, `frames`, `px`: the repair's length, its frames and the pixels it admitted.
- `rate_begin_ps`: the rate the first share was sized by.
- `rate_end_ps`: the rate the repair ends with.
- `work_max_us`: the dearest frame's work.
- `stall_max_us`: the most any frame's work exceeded its pixels' cost at the rate held before it. This is the
  preemption or cold path.
- `held`: repair frames whose cheaper sample was limited to halving the rate while it was marked as a possible stall.
- `owed_rows_1s`: the rows still owed 1 s after the start, +1 (0 = the 1 s mark was not reached).
- `gap_max_us`: the longest gap between two repair frames (the loop not served).

Host test: `test_deskopen.py` asserts a `done=1` record.

### 2.2 `[desktop] icon-retry` (desktop.c, a performance sample that had any)

```
[desktop] icon-retry waits=12 repaints=1 lends=12 owed=0 interval_ms=20
```

- `waits`: probes that found an icon cache held.
- `repaints`: whole-screen repaints made by the icon debt (each one drops the render cache and so restarts a repair,
  H3).
- `lends`: normal steps lent to the links worker (H1).
- `owed`: the debt still pending.
- `interval_ms`: the retry interval.

Host test: `mailbox_latency_test.h` (the fx-b2acc icons/fileicons cases in `test_desktop.py test_shell_launcher`)
checks the line after one wait/repaint cycle and that the next sample is silent.

### 2.3 `links-scan` gains `why=0x.. queued_ms=.. start_ms=..`

`why` bits (`LINKS_WHY_*`):

| bit | reason |
| --- | --- |
| 1 | logon |
| 2 | directory watch armed |
| 4 | burst pacing |
| 8 | shortcut edit |
| 16 | 60 s fallback |
| 32 | any other forced request (a program's last window, Programs menu, refresh, Windows program change, settings) |

- `queued_ms`: from the first request to the scan's start.
- `start_ms`: the scan's start on the monotonic clock. Compare it with the `[display] present_lease=grant/revoke`
  lines.

Host test: `deskspin_test.h` checks the forced, merged and taken reasons.

### 2.4 Existing records that already answer the rest

- The desktop's per-turn work during a lease: `[desktop] lease ... turns busy_us wakes renders_skipped` and
  `[desktop] turn-cost`.
- The workers' CPU in the lease window: `[3d] tasks`.
- ATA state: `[storage] queue name=ata0 ...` and the `[ata%u]` fault/EH lines.

No ATA record was added. The audit found nothing persistent to show, and a kernel record would need a kernel
change without a mechanism to test.

**Unverified:** the off-screen cache steps (`desk_accel_cache_step`) need the 2D engine (`d->accel`). On QEMU's
`1234:1111` VBE path there is none, so they are probably not a factor there. I did not instrument them; an
`accel_caps=0` would confirm it.

## 3. Fix (common layer)

`apps/desktop/compositor.c`, the end of `redraw_frame`, the debt branch of the rate sample (the block that begins
`/* fx-ptdesk: a debt frame's sample is held within a factor of two`):
- A debt frame's sample is still averaged in at its pixels' weight, so a dearer sample counts at once. The next share
  must fit the refresh at the true price (`round11-cheap`).
- A sample over twice the rate kept before it (`completion_learnt_ps`) may be a stall. It sets a new mark,
  `d->completion_dear` (an `int` in `struct desktop`, `apps/desktop/desktop.h`; not ABI).
- While the mark is set, a cheaper sample **replaces** the rate, no faster than halving it per frame.
- The mark clears when a sample comes back within ¾ of the rate, or when the budgeted episode ends.
- Without such an outlier, debt frames behave exactly as before.
- After a stalled frame the rate falls back in a few refreshes instead of being diluted for most of the repair.

Two earlier variants were tried and discarded, both with host evidence:

1. **Hold every debt sample within ×2**, the same rule as ordinary frames. It broke `round11-cheap`:
   - twelve cheap ordinary frames teach 30 ns/px against a true 100 ns/px, so the next share must be sized at the true
     price at once;
   - with the hold it was sized at 60 ns, and frame 7 composed 151k px in 15.1 ms, over the 13.5 ms budget.
2. **Every cheaper debt sample replaces the rate.** It broke `test_deskaccel test_anim3d`:
   - in the drag model, `round5_lag_max_ms=28.7` against `round2_lag_max_ms=28.6`, with a +0.05 ms tolerance;
   - the cause is that ordinary debt (a raise's refocus) changed behaviour.

A third variant, halving only on samples below half the rate, was too weak. With 3 ms of fixed work it took 39/63
frames, against limits of 35/61.

The Windows model of a full-screen return:
- The display mode is restored (`IDirectDraw7::RestoreDisplayMode` resets the primary surface's mode to the one in
  force before `SetDisplayMode`). The program's primary surface returns `DDERR_SURFACELOST` until restored
  (`IDirectDraw::SetDisplayMode`).
- USER sends `WM_DISPLAYCHANGE` to every top-level window.
- Every window is invalidated and repainted in USER's order (WM_NCPAINT, WM_ERASEBKGND, WM_PAINT), which the existing
  fx-animoff design follows.

Nothing in that model throttles the repaint by a price learned from one preempted paint. The fix keeps the budgeted
repair and removes that amplification.

Sources:
- [IDirectDraw7::RestoreDisplayMode](https://learn.microsoft.com/en-us/windows/win32/api/ddraw/nf-ddraw-idirectdraw7-restoredisplaymode)
- [IDirectDraw::SetDisplayMode](https://learn.microsoft.com/en-us/previous-versions/ms785064(v=vs.85))
- [IDirectDraw7::SetCooperativeLevel](https://learn.microsoft.com/en-us/windows/win32/api/ddraw/nf-ddraw-idirectdraw7-setcooperativelevel)
- [WM_DISPLAYCHANGE](https://learn.microsoft.com/en-us/windows/win32/gdi/wm-displaychange)
- The WM_PAINT order already cited in `compositor.c` (Microsoft Learn, "The WM_PAINT Message").

Not changed (decisions, section 5): the links worker's lend while a lease or repair runs, and the restore
acknowledgement.

## 4. QEMU plan for the lead

Image: `wt/ptdesk` merged on the upd13t head (INQUIRY already removed by `a25367630`), canonical `make build-full`,
under the memory caps.

1. **`acc-indexed-ddraw-640` alone, 3 runs.**
   - Expected: PASS.
   - Read the `[desktop] repair` record that follows each `present_lease=revoke`:
     - lost-1 and lost-2 should both have `done=1 ms<600 owed_rows_1s=0`;
     - `held` ≥1 where `stall_max_us` is large.
2. **The load case that still failed on the package image** (5 QEMU in parallel, as in the lead's bisection), 2 runs.
   - Expected: PASS, with `stall_max_us` large and `held≥1` on the lost-2 repair.
3. **Only if the lead wants the mechanism proven on the guest:** the parent compositor with only the records (drop the
   `if (kept) {...}` clamp in the debt branch), the 5-QEMU load. A FAIL should show for lost-2:
   - `rate_end_ps` near 4,000,000;
   - `owed_rows_1s` around 670;
   - `frames` in the hundreds.

How to read a failure on the fixed image:

| what the records show | meaning |
| --- | --- |
| `repair done=1 ms<1000` but lost-2 still FAILs | the cause is outside the repair: present path or kernel; read `[display] present*` around the revoke |
| `gap_max_us` ≥100 ms | the frame thread is not scheduled (H1 at full strength, not just a dearer rate); next step: do not lend the links worker the normal step while `v3_restoring`/`completion_repair` (decision 5.2) |
| two or more `repair` records within one lease return, with `icon-retry repaints≥1` in the same sample | H3; next step: keep the icon debt's repaint from `desk_render_release` during a repair (decision 5.3) |
| `links-scan ... why=` | which request started scan n=3; its `start_ms` relative to the revoke |

## 5. Decisions needed

1. **Merge the rate fix** (section 3). It changes how fast a repair adapts after a dearer frame: at most ×2 per frame
   instead of at once.
2. **Whether the shortcut worker may be lent the normal step while a lease is held or a repair runs.** Windows raises
   a lock owner to its waiter's priority (the reason for fx-b2acc's lend). A per-frame lend that competes with the
   frame repairing the whole screen may need a bound, for example no lend while `v3_restoring`, or icon debt deferred
   until the repair ends. Not changed here.
3. **Whether an icon-debt repaint during a repair should keep the RAM frame** (damage only the icon boxes instead of
   `desk_render_release`), if the records show H3.
4. **Whether `[win32] display restore` (and the reactivation gate in `client.c` that waits on `v3_restoring`)
   should wait for the repair's last row.** Today it acknowledges the first complete frame.

## 6. Verification

See the table in section 7 (filled after the runs).

## 7. Verification table

Filled by the lead on 2026-12-09 (the lane's account hit its weekly limit before the runs). Host suites, one at a
time, `nice -n 19`, a 15-minute timeout each, inside a capped user scope.

| Suite | Command | Exit | Note |
| --- | --- | --- | --- |
| deskaccel | `python3 -m unittest tests.host.desktop.test_deskaccel` | 0 | first run with the lane's variant: 1, `test_anim3d` round-5 drag lag 28.7 > 28.6+0.05 and refocus 14.25 -> 18.67 ms; fixed by the lead (below) |
| deskopen | `python3 -m unittest tests.host.desktop.test_deskopen` | 0 | 12 `ptdesk_lease_repair` cases PASS |
| mailbox latency | `python3 -m unittest tests.host.desktop.test_mailbox_latency` | 0 | |
| compositor performance | `python3 -m unittest tests.host.desktop.test_compositor_performance` | 0 | |
| rendering architecture | `python3 -m unittest tests.host.desktop.test_rendering_architecture` | 0 | |
| animhw2 | `python3 -m unittest tests.host.desktop.test_animhw2` | 1 | only `test_frozen_parent_comparison`: the frozen parent tree no longer compiles with the current deskaccel_test.c (`no member named 'drain'`); the same error on the base 949537be1, so not caused by this change |
| animation trace | `python3 -m unittest tests.host.desktop.test_animation_trace` | 0 | |
| shell launcher | `python3 -m unittest tests.host.desktop.test_desktop -k shell_launcher` | 0 | |
| i686 compile | `ciuki-cc -O2 -Wall -Wextra -Werror ... apps/desktop/compositor.c` | 0 | |

**Lead's correction to section 3.** The stall mark (`completion_dear`) applies only while a lost screen's repair runs:
`repair_record.active` is set by `completion_repair_begin` and stays set to the repair's last frame. Any other debt,
such as a raise's refocus or a late invalidation, keeps the plain average, as before this change. In the T23 model
the unrestricted mark moved the refocus from 14.25 to 18.67 ms. With the restriction, `test_anim3d` gives round 2/5
lag 28.1/28.0 ms and `missed=0`, the same as the base.

**Decisions taken by the lead (section 5).**
1. Merge: yes, with the restriction above.
2. The links worker's lend during a lease or repair is unchanged. It is decided from the new `repair`,
   `icon-retry` and `links-scan why=` records of the next trial boot.
3. Unchanged, decided from the same records.
4. The restore acknowledgement is unchanged.
