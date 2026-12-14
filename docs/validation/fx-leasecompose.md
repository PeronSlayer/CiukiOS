# fx-leasecompose — the desktop's composition over a paused lease

Directive `docs/directives/fx-leasecompose.md` (2026-12-04 21:20). Worktree `wt/leasecompose` from
`wt/hlblack3` 869b704f4. Written 2026-12-04. Host evidence only: no image, no QEMU, no hardware
access. The trial logs were read in place (private, never copied); only record names and numbers
are quoted.

**Status: the step at which the trial machine's composition stops is narrowed, not named.** The
host model presents when the kernel answers as its source says. Two defects of the same path were
found and fixed, and the composition now names its own stall while it is still open.

## 1. What the trial shows

Desktop 1024x768x32 (mode 280). Leases: 640x480x16 (mode 273), both boots.

| boot | composition | record |
| --- | --- | --- |
| 124 (upd13g) | 417502-419517 ms | `turn-cost window_ms=2002 turns=261 busy_ms=1166 ... frames=0` |
| 124 | 420995-421426 ms | `turn-cost ... turns=99 busy_ms=425 ... frames=0` |
| 122 (upd13f) | 1377983-1380400 ms | `turn-cost ... turns=205 busy_ms=1138 ... frames=0` |
| 122 | 1382578-1383696 ms | `turn-cost ... turns=143 busy_ms=832 ... frames=0` |
| 122 | 1389921-1431024 ms (41 s) | every 2 s: `turns=254..293 busy_ms=1058..1146 ... frames=0`, `turn-due ... heartbeat=281/0` |
| 122 | 1431677-1433289 ms | `turn-cost ... turns=257 busy_ms=930 ... frames=0` |

Read from these records:

- `frames` is `desk_frame_stats.frames`, counted at the end of every frame that got past the
  early returns of `redraw_frame`, complete or not (`apps/desktop/compositor.c`, the statistics
  block after the frame). `frames=0` for 41 s: no attempt got past them.
- 100-146 turns a second with the desktop busy for 53 % of the time. A refused frame is retried at
  the refresh rate at most (60 a second, `refused_frame_time`). Only one early return of
  `redraw_frame` left the frame deadline unchanged, so that the loop turned again after its 1 ms
  minimum: the first one, "the composition surface is not the leased mode's size yet, or the
  display query was refused" (`compositor.c:8464-8471` at 869b704f4). 3.8 ms of work a turn
  beside a program that uses half the CPU gives the 7 ms period of the log.
- `heartbeat=281/0`: the heartbeat was owed on every turn (`desk_heartbeat_owed`): a window
  animation stayed active for the whole composition (the dialog's opening motion, started without
  a click, waits for frames that never ran).
- No `desktop: present failed`, no `engine-recover`, no `stall` record: the outcome of each attempt
  was "nothing owed" (`return 0`).
- Both logs lost records while the launcher ran (boot 122: `[netlog] ... dropped=354017` of
  566871): the absence of a record in them proves nothing.

So the trial is consistent with the first step, and with nothing after it. Why that step never
passed is in no record: `display_poll` (`apps/desktop/desktop.c:2451`) has to create a surface of
the leased mode's size, and each of its exits was silent.

## 2. Research

### 2.1 Windows 98: a window over a full-screen program

- Microsoft Learn, `ChangeDisplaySettings`
  (<https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-changedisplaysettingsa>):
  "changes the settings of the default display device to the specified graphics mode";
  `CDS_FULLSCREEN`: "The mode is temporary in nature"; "When the display mode is changed
  dynamically, the WM_DISPLAYCHANGE message is sent to all running applications". A program that
  sets its mode this way (Quake III and its OpenGL drawable, a launcher that draws with GDI) has
  changed the mode of the one desktop: every window, a system dialog included, is drawn by GDI on
  that screen at that size. This is what the composed lease does: the desktop takes the leased
  mode's size and draws all of it.
- Microsoft Learn, `IDirectDraw7::SetCooperativeLevel`
  (<https://learn.microsoft.com/en-us/windows/win32/api/ddraw/nf-ddraw-idirectdraw7-setcooperativelevel>):
  `DDSCL_FULLSCREEN`: "The exclusive-mode owner is responsible for the entire primary surface. The
  GDI can be ignored"; `DDSCL_NOWINDOWCHANGES`: "DirectDraw is not allowed to minimize or restore
  the application window on activation". An exclusive DirectDraw program that loses the activation
  is minimised and the desktop's mode returns (Wine 10.0 `dlls/wined3d/swapchain.c`
  `wined3d_swapchain_activate`, already the source of `desk_v3_lease_minimize`,
  `apps/desktop/client.c`). A dialog of another program therefore appears on the restored
  desktop, not over the game.
- Microsoft Learn, `IDirectDraw7::FlipToGDISurface`
  (<https://learn.microsoft.com/en-us/windows/win32/api/ddraw/nf-ddraw-idirectdraw7-fliptogdisurface>):
  "make the GDI surface the primary surface so that normal windows, such as dialog boxes, can be
  displayed in full-screen mode". The program's own dialog over its exclusive screen is drawn by
  GDI on the same primary (fx-hlblack3's `lease_holder_presents`).
- This is the Windows 95/98 model (one USER, one GDI, one display driver); nothing is taken from
  the NT display driver model.

### 2.2 Our implementation

- `apps/desktop/client.c` `desk_v3_present_update`: a visible window above the leased drawable
  that USER cannot show pauses the lease (`W32_DISPLAY_COMPOSE`, `apps/desktop/win32_presenter.c`).
- `src/kernel/core/display_present.c` `compose`: the mode and the tuple stay; the desktop's display
  grant is resumed (`grants_display_suspend(false)`), the lease's requests answer `EAGAIN`.
- `src/kernel/proc/grants.c` `grant_display_info`, `src/kernel/core/display.c` `display_query`:
  both report `fbdev_get()`, the leased mode. `grant_present` clips the surface to it.
- `apps/desktop/desktop.c` `display_poll`: while composed, on every turn, reads the change counter
  and the mode inventory and, when the framebuffer's size is not the composition surface's, creates
  a surface of that size, maps it, releases the old one and lays the session out again
  (`desk_display_relayout`).
- `apps/desktop/compositor.c` `redraw_frame`: returns before anything else while the framebuffer's
  size is not the surface's.

Read against its source, the kernel refuses none of these calls during a composition: the grant
is not suspended (the `grant_suspend result=0 reason=drained` record at each composition's end
shows it was not suspended before), the framebuffer is live, the inventory query has no lease
condition, a 640x480 surface needs 300 pages. The refusal seen on the trial machine is therefore
not explained by the source.

### 2.3 What the host model never ran

`presenter_desktop_info` (`tests/host/display_present_test.c:798`, the adapter of
`tests/host/desktop/v3_test.c`) answers 800x600 for the whole lease, the desktop's own size, and
`display_poll` is not part of that harness. The step in which the composition surface follows the
leased mode had no host test, and no QEMU or trial run before upd13f (no log before boot 122 has a
`present_lease=compose` record).

## 3. The model, and what it found

`tests/host/desktop/leasecompose_test.h` (in the production `desktop.c` harness,
`shell_launch_test.c --leasecompose`): the production turn (`desktop_turn_heartbeat`,
`display_poll`, `desk_scene_reconcile`, `desktop_turn_frame`, `desktop_pause_ns`) in virtual time
against a kernel model of the display grant: suspended while the lease presents, resumed while the
desktop composes, reporting the leased mode, with the change counter, surfaces by number and a
present that records which surface and rectangle it was given.

| case | 869b704f4 | this lane |
| --- | --- | --- |
| lease 640x480x16, 640x480x32, 640x480x8, 800x600x16, 1024x768x16 over a 1024x768x32 desktop, a dialog opening in the turn that starts the composition | the surface follows, the whole screen is presented in the first frame, 20 turns in 2 s | the same |
| the surface cannot follow (no pages for it) | **2000 turns in 2 s, `frames=0`, no record** | 27 turns, one `lease-compose-stall ... size_wait=13 ... size=1024x768 fb=640x480 ... poll=surface-create poll_error=12`; presents within 300 ms of the memory's return |
| the display refuses the composed frames (`EBUSY`) | 121 whole-screen frames composed and refused in 2 s, the refused-frame wait never reached | 26 (8 at the refresh rate, then one every 100 ms), one stall record `frames=12 ... error=16` |
| the pointer query refuses | 121 turns in 2 s | 26, one stall record `pointer_refused=12` |

The second row is the trial's signature: a turn every millisecond, no frame, no record.

## 4. Causes found and fixed

1. **A composition that cannot follow the leased mode stalled without a trace**
   (`apps/desktop/compositor.c:8464-8471` at 869b704f4). The early return left the frame deadline
   where it was and reported "nothing owed": a turn every millisecond, no refused-frame count, no
   record, no display watchdog, for as long as the composition lasted. Now the first such attempt
   of a composition leaves the frame due (the turn after the resize presents at once, as before)
   and every later one is a refused frame (`refused_frame_time`).
2. **`display_poll` ended the refused-frame wait on every composed turn**
   (`apps/desktop/desktop.c:2463` at 869b704f4). The line means "the display changed hands"; the
   counter test before it is skipped while composed, so it ran every turn and no refusal of a
   composed frame ever reached the 100 ms retry. Now once for each value of the counter, and when
   the poll adopts the display (resize, new generation). Outside a composition the only difference
   is a display whose counter changed before its grant answers again: its frames now reach the
   100 ms retry instead of being retried every turn; the poll that adopts it makes the frame due.
3. **Nothing named the step.** `desk_lease_compose_record` (fx-hlblack3) writes when the
   composition ends. `[desktop] lease-compose-stall` is written while it is open, 500 ms after its
   start if it has presented nothing, again every 2 s (at most 8 records), with the counters, the
   surface's and the framebuffer's sizes, the last errors and the step at which `display_poll`
   ended.

Not changed: the kernel, every family driver, USER, the wire protocol, the ABI, the decision of
when a lease is composed.

## 5. Every family

The three changes are in the desktop (`compositor.c`, `desktop.c`), above the display driver
interface: no family code runs differently. The model covers the 16-bit, 32-bit and indexed
leases and three sizes. The kernel's composition handover on each family's driver model is
`tests/host/test_presenter_display.py` (`test_resident_primary_families`, unchanged).

## 6. Open, and decisions for the lead

- **The step on the trial machine.** Section 7, record 1.
- **Containment (not implemented, a decision).** A composition that presents nothing for a bound
  could be ended by the desktop. Two forms: (a) revoke the lease, as for a deactivated exclusive
  DirectDraw program in Windows 98 (2.1): the desktop's mode returns and the window is shown
  there; USER's reaction to a revoke while its program keeps the activation was not verified on
  the host, and a program that asks for its mode again at once would alternate; (b) resume the
  lease: the program's picture returns, the window stays unseen. Neither is in this lane.
- **The window animation of a composition that presents nothing never ends** when it was started
  without a click (`apps/desktop/client.c` `desk_animation_tick`: the liveness bound of a
  preparing hold needs `click_ns`). It makes the heartbeat due on every turn (`heartbeat=281/0`).
  It ends with the first frame; left as found.
- **The adapter of `v3_test.c` still answers the desktop's size** during a lease.

## 7. Records to check on the trial machine

Open a system dialog over a full-screen program (or Quake III's error console, or a dialog of an
8-bit program).

1. `[desktop] lease-compose-stall ms= turns= frames= info_refused= size_wait= pointer_refused=
   fence_wait= no_damage= size=WxH fb=WxH info_error= error= due= damage= refused= anim=A/H/P
   poll=STEP poll_error=E`. It must not appear. If it does, it names the step:
   - `size_wait>0` with `poll=surface-create` or `surface-map` and `poll_error`: the kernel
     refused the composition surface (12 no memory, 23/24 descriptor tables);
   - `poll=query`, `info`, `read`, `mismatch` or `limits`: that call of `display_poll`;
   - `info_refused>0` with `info_error`: the framebuffer query of the frame (16: the grant is
     still suspended);
   - `frames>0` with `error`: the frames ran and their present was refused;
   - `pointer_refused` or `fence_wait`: that step.
2. `[desktop] lease-compose ms= turns= frames= presents= ...` at the composition's end with
   `presents>0` and `size=` the leased mode's size.
3. `[desktop] turn-cost` during the composition: `frames>0`, and fewer than 60 turns a second when
   nothing moves.
4. `[display] present_lease=compose-home ... result=0` before `present_lease=compose ...
   desktop=1` on a resident lease (fx-hlblack3).
