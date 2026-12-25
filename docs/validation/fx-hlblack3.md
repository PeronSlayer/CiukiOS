# fx-hlblack3 — a full-screen GDI program on the resident primary: pointer, dialogs, speed

Directive `docs/directives/fx-hlblack3.md` (2026-12-04 19:10). Worktree `wt/hlblack3` from
`wt/beta-img53L` 7bef4623c (package upd13g). Written 2026-12-04/05. Host evidence only: no image,
no QEMU, no hardware access. The trial log was read in place (private, never copied); only record
names and numbers are quoted.

Owner decision (2026-12-04 19:09): the resident-primary path is completed; full-screen GDI windows
do not return to the copy path of upd13c.

## 1. What the trial shows (package upd13g, boot 124, launcher = pid 28, 640x480x16)

| record | meaning |
| --- | --- |
| `[display] lease-cursor-hw ... hw_shapes=1 hw_shows=1 hw_moves=0 hw_tracked=0 ... final=hw ptrack=476/1682/0/0/9` | the hardware cursor was loaded and shown once and never moved; the motion-time tracker counted 1682 motions since boot and made 0 moves and 0 refused moves |
| `[input] lease cursor ... motions=680`, `[desktop] lease ... inputs=0 ... route=armed-cover`, `[desktop] lease-pointer ... moves=0 tracked=1` | the mouse was routed to the program in the kernel; the desktop read no motion and sent no move |
| `[cpu] task=pointer#80 class=0 base=24` in every sample, no `[pointer] track` record in any trial log | the tracker's task exists and never ran |
| `present_lease=compose pid=28 ... desktop=1` (417502 ms), `gdi-primary-leave`, `gdi-refused-partial error=11`, `gdi-desktop-composes result=1`, `[desktop] turn-cost window_ms=2002 turns=261 ... frames=0 ... composite_ms=0 present_ms=0`, `present_lease=compose ... desktop=0` (419517 ms) | the quit confirmation (`#32770`, owned by the launcher) made the desktop take the screen; the desktop presented no frame for the 2 s the dialog was open. The same in upd13f (boot 122), four times: `frames=0` each |
| `present2d method=flip ... row=480`, every later `present ... path=resident ... bytes=0` | the lease's picture lives in rows 480-959; row 0 was written by nobody after the mode set (`transition ... neutral=black`) |
| `[3d] ops pid=28 ... 65535.2:8427/198` (7900-10360 calls, 155-204 ms, every second of the menu) | `CIUKI_SYS_DEBUG_WRITE` (native call 2): 36510 `[user32] show hwnd=... ` records received in 15 s, two per turn of the launcher's idle loop, and 2223 `netlog-recv gap` notes for about 59500 lost records |
| `[3d] ops pid=28 ... 65535.4:286/747` (280-320 calls, 700-890 ms blocked, every second of the menu) | `CIUKI_SYS_SLEEP_MS` (native call 4): a thread of the launcher slept 1 ms about 300 times a second |
| `[3d] tasks ... g:hl.exe#129:433/238 ... g:hl.exe#133:76/18` down to `#133:1/4` | the main thread used 430-490 ms of CPU a second, the animation thread 1-76 ms |
| `present-cadence ... gaps=2 min_us=719202 avg_us=1658628 max_us=2598054` | one frame every 0.7-2.6 s in the menu (64 ms during the intro videos) |
| `[user32] empty-peek ... peeks=9710 empty=9584 ... yields=0 ... work_us=498138` | 4800 empty `PeekMessage` calls a second, none yields |
| `[accel] savage flip row=480 ... mm81c0=00000000 mm81c4=00096000 read=0` | MM81C4 holds the page's address; MM81C0 reads 0 after the upstream write of `0x80000000` (bit 31 is not read back). The owner saw the menu, which only ever existed in rows 480-959: the display start works on the panel |
| `present_lease=grant` at 402304 ms after `syscall-slow ... Display op=513 action=1 ... ms=576`; `first-frame ... ms=455 path=resident` | 0.6 s of mode set and 0.45 s to the first frame (accelerator start after the mode set, `savage ready us=121110`, and the 250 ms grace period) |

The package of 2026-12-02 (upd13c, boot 113), on which the owner played, has no `[user32] show`
record, an empty `PeekMessage` that yielded, and no desktop composition during the launcher.

## 2. Research

### 2.1 Windows 98: one screen surface, the pointer at interrupt time

- Microsoft Learn, `IDirectDraw7::GetGDISurface`
  (<https://learn.microsoft.com/en-us/windows/win32/api/ddraw/nf-ddraw-idirectdraw7-getgdisurface>):
  the GDI surface is "the surface memory that GDI is treating as the primary surface". A
  full-screen program that sets the mode and draws with GDI has one screen surface; its dialogs and
  message boxes are ordinary windows GDI draws there. No other owner takes the display.
- Windows 3.1 DDK, display drivers, `MoveCursor`
  (<https://dos-help.soulsphere.org/ddag31qh.hlp/MoveCursor.html>): "called at mouse-interrupt
  time, outside of the main thread of Windows processing". Windows 95 DDK, "Cursor Support"
  (<https://techshelps.github.io/MSDN/WIN95DDK/HTML/S2807.HTM>). The pointer follows the mouse
  whatever the program does.
- Microsoft Learn, "Priority Boosts"
  (<https://learn.microsoft.com/en-us/windows/win32/procthread/priority-boosts>): "when a wait
  condition for a blocked thread is satisfied, the scheduler boosts the priority of the thread".
  A thread that waited for a synchronisation object runs when the object is released, before a
  compute-bound thread can take the object again.
- Wine 10.0, `dlls/ntdll/sync.c` (`RtlpWaitForCriticalSection`, `RtlpUnWaitCriticalSection`,
  <https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/ntdll/sync.c>): a critical section's
  waiters block in the kernel and are woken at the release. USER's state is under such a section.
- This is the Windows 95/98 model (one USER, one GDI, one display driver). Nothing here is derived
  from the NT NTVDM or the NT display driver model.

### 2.2 The Savage hardware cursor and the flipped scanout (xf86-video-savage 2.3.9)

`third_party/xf86-video-savage-2.3.9/upstream/src/savage_cursor.c`
(<https://gitlab.freedesktop.org/xorg/driver/xf86-video-savage/-/tree/xf86-video-savage-2.3.9>):

- `SavageHWCursorInit` (100-156): `CursorKByte = videoRam - 4`, the last 4 KiB of video memory.
  The resident rows end far below it (640x480x16: row 2048 x 1280 bytes = 2.5 MiB of 14.8 MiB).
- `SavageLoadCursorImage` (196-226): CR4C/CR4D = the image's address in KiB, 1024 bytes copied.
- `SavageSetCursorPosition` (228-293): CR46/CR47 (x), CR49/CR48 (y), CR4E/CR4F (offsets), then a
  read and rewrite of CR46. The position is in CRTC display coordinates; the only frame term is
  `frameX0`'s granularity (0 here: the flip moves whole rows, x = 0).
- `SavageShowCursor` (158-172): CR45 bit 0.
- The disabled `SavageUseHWCursor` (82-98, 145-151): "AGD: HW cursor seems to work fine even with
  expansion".

The cursor is an overlay of the controller, independent of the primary stream's address
(`SavageDoAdjustFrame`, `savage_driver.c` 4062-4123, MM81C0/MM81C4): a display-start flip does not
move or hide it. Nothing in the Savage sequence is changed by this lane.

### 2.3 Our implementation, as found

- `src/kernel/drivers/pointer_track.c` (fx-t31-ui): motion at interrupt time is given to a kernel
  task, `mover_main`, which calls `fbdev_cursor_track`. `src/kernel/core/task.c` 1189-1226
  (`task_alloc`): a created task is `T_BLOCKED` and on no queue; `task_start` (1286) queues it.
  `pointer_track_publish` (line 140 at 7bef4623c) created the task and never started it.
- `apps/desktop/client.c` `desk_v3_present_update` (6813 at 7bef4623c, fx-u13glerror, upd13c): any
  visible window above the leased drawable pauses the lease, the holder's own included.
  `src/kernel/core/display_present.c` `compose` (2407): `resident_forget`, then `flip_stop`, which
  shows row 0.
- `sdk/win32/user32/display.c`: USER's exclusive GDI presenter composes every visible top-level
  window of the holder onto a 16/32-bit lease (`gdi_compose`), each kept in video memory since
  fx-hlaccel round 2 (`resident_windows_update`); `apps/desktop/input.c` `lease_cover_why` already
  says so ("only that program's windows are shown on it ... USER's exclusive GDI presenter for its
  own dialogs"). The two lanes (fx-u13glerror in upd13c, fx-hlaccel in upd13d) were never run
  together on a dialog: the desktop took the screen first.
- `sdk/win32/user32/runtime.c` `u32_lock` (88-110 at 7bef4623c): a compare-and-swap on the owner
  word, and `pause(1)` (a 1 ms sleep) when it is held. `messages.c` 833-836 (fx-hlaccel): an empty
  `PeekMessage` no longer yields.
- `sdk/win32/user32/windows.c` 1822-1830 (fx-fslife, 2026-12-03): one `[user32] show` record for
  every `ShowWindow` of a top-level window.

## 3. Causes

1. **The pointer.** The tracker's task was never started (`pointer_track.c:140`). No trial log has
   one move. With the mouse routed to the program the desktop reads no motion, so nothing moved the
   hardware cursor: it stood where the desktop's pointer was when the lease began, clamped to the
   640x480 screen (at its right or bottom edge one pixel of it shows when the launcher was started
   from an icon outside that area). Since fx-t31-ui every pointer between desktop frames has
   depended on a task that does not run.
2. **Dialogs.** The quit confirmation is a window of the holder above its drawable: the desktop
   paused the lease (`client.c:6826-6833`). The kernel forgot the resident storage and showed row
   0, which held the black of the mode set (`display_present.c:2417-2423`). The desktop then
   presented no frame in the leased mode (`frames=0`, six compositions in two boots). The step at
   which its frame stops is not in any record; every early return of `redraw_frame`
   (`compositor.c` 8423-8520) is silent.
3. **Speed, and the menu that completes late.** The launcher's idle loop calls
   `ShowWindow(main, SW_SHOWNORMAL)`, `ShowWindow(game, SW_HIDE)` and `PeekMessage` about 4800
   times a second.
   - Each `ShowWindow` wrote a log record through a system call while holding the USER lock: 8400
     calls and 200 ms a second, and a log that lost three records in five.
   - The loop holds the USER lock at nearly every instant. The animation thread (comctl32
     `SysAnimate32`, the menu's logo) polls for it every millisecond and loses: 300 sleeps and
     700-890 ms a second, 1-76 ms of CPU, one frame every 0.7-2.6 s. The same lock serves every
     paint of another thread. Until upd13c the empty `PeekMessage` yielded with the lock released.
4. **The first second.** Mode set 0.58 s, then 0.45 s to the first frame (accelerator start and
   the grace period). Not changed here; see section 6.

## 4. Fixes

### 4.1 The pointer follows the mouse (`src/kernel/drivers/pointer_track.c`)

`pointer_track_publish` starts the task it creates. The mover's body, its lock (the presenter),
its checks and `fbdev_cursor_track` are unchanged and were host-tested since fx-t31-ui; this is
their first execution on any machine. Every family with a hardware cursor is served by the same
call (`accel_ops.cursor_move`); a lease's software pointer by `lsc_track`.

Class audit: `task_create_kernel` without `task_start`. Four more workers are created and never
started; they are outside the display and were left as found (section 6).

### 4.2 The holder's own windows stay on the leased screen (`apps/desktop/client.c`)

`lease_holder_presents`: a window above the drawable does not pause the lease when it belongs to
the holder (a Win32 client, not an internal or GPU window), the lease is 16 or 32 bits deep and is
not a `ChangeDisplaySettings` mode, and the drawable is the lease's own window, not a GPU or
borrowed drawable. USER composes it, as it did until upd12z. The mouse route ends while such a
window is active and the desktop's own input and `CURSOR_MOVE` serve it (`input.c`
`lease_route_why`, unchanged).

Unchanged, the desktop still composes: a CDS mode with an OpenGL drawable (Quake III's error
console, fx-u13glerror), an 8-bit lease (USER leaves those to the program's palette), another
process's window, a system dialog, a hidden or minimised drawable. This narrows the lead decision
of fx-u13glerror for one case and is reported as such.

### 4.3 The picture survives a composition (`src/kernel/core/display_present.c`)

`compose(first)` copies a resident primary that lives in the offscreen rows to row 0 (one engine
copy, the operation `resident_frame_home` uses) before it forgets the storage and shows row 0.
Record: `[display] present_lease=compose-home pid= token= row= result=`. Not under software gamma.
Every family: a family without a display start already copies each `SHOW` to row 0.

### 4.4 What the composed desktop does (`apps/desktop/compositor.c`)

`desk_lease_compose_record`: one record when a composition ends,
`[desktop] lease-compose ms= turns= frames= presents= info_refused= size_wait= pointer_refused=
fence_wait= no_damage= size=WxH`, counting where each frame attempt ended. No behaviour changes.

### 4.5 The USER lock is handed over (`sdk/win32/user32/runtime.c`)

A release with a waiter stores a hand-off mark instead of 0. A thread that was already waiting
takes it; a thread that arrives and finds that hand-off pending (the releaser coming back) waits
for the next one. Without a waiter a release is one more atomic load: a single-threaded polling
loop pays nothing and never yields, so fx-hlaccel's decision stands. A waiter that died is outlived
after 16 polls. `u32_suspend` releases the same way.

### 4.6 One record per change (`sdk/win32/user32/windows.c`)

`[user32] show` is written when the (window, command, visibility) differs from the last record of
that window (four windows remembered).

## 5. Every family

- 4.1, 4.2, 4.4, 4.5 and 4.6 are above the driver interface.
- 4.3 uses `CIUKI_PRESENT2D_COPY`, which every resident provider implements; the family gate
  `test_resident_primary_families` runs the production presenter against each provider's model.
- The software pointer on a flipped resident primary was audited: it is drawn on the shown page
  (the render3d scanout record makes `lsc_shown` answer the flipped plane). The new host case
  proves it on the unchanged code.
- The hardware cursor against a flipped page: 2.2. The other families' cursor code was not changed.

## 6. Open

- **The desktop's composition in a leased mode shows nothing on the trial machine** (`frames=0`).
  It still serves CDS/OpenGL leases, 8-bit leases and system dialogs. 4.4 names the step at the
  next trial.
- **Four kernel workers never start**: `gameport` and `joystick-settings`
  (`src/kernel/drivers/gameport.c` 485, 488), `floppy` (`floppy_platform.c` 131; the trial log has
  no `[floppy] result=` record) and `lpt-pnp` (`lpt.c` 265). Starting them runs hardware probes for
  the first time; a lane of their own.
- **The first second** of a lease (mode set and accelerator start).
- **`PeekMessage` costs 51 µs when empty** (`work_us=498138` for 9584 calls).
- **A halted USER presenter** (`gdi-halted`) leaves a holder's dialog to nobody under 4.2.
- **MM81C0 reads 0**: the picture was seen from rows 480-959, so the flip works; the readback of
  bit 31 is not evidence either way.
