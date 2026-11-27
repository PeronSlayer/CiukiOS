# fx-hlperf — Half-Life: menu drawn wrong then composed, slow menu, slow load, in-game lag

Directive `docs/directives/fx-hlperf.md` (2026-11-24). Worktree `wt/hlperf` from integration `1f26524ed`.
Evidence: trial upd12t, `legacy/local/physical/upd12t/boot-000081-hl.log` (private, read only), hl.exe
pid 60, Savage 5333:8c2e, hardware GL (software_spans=0). Line numbers below are of that file. All results
here are host results; the T23 figures in the last section are expectations to verify on the next image.

Lead decisions received during the work (cross-session notes, 2026-11-24): the SetCursorPos warps (opcode 68)
belong to fx-wormsmouse (commit 17a09ee14, kernel lease route), not to this lane; items 1 and 2 accepted; the
registry change accepted with conditions (a)-(c), all met below.

## 1. Desktop traffic from hl.exe while it plays

### What the records show

`[desktop] lease` records in game, for example line 20591 (31 frames/s):

    holder_msgs=289 others=3 inputs=0 top=68:229,67:58,83:2 route=armed-cover turns=295 busy_us=849529
    wakes=input:0,ipc:290,timer:1,other:4 receives=1177 skipped=298 renders_skipped=295

and line 20590, the same window's turn costs: `turns=295 busy_ms=770 ipc-recv=252ms/584 heartbeat=175ms/295
w32-poll=55ms/295 input-settings=47ms/295 frames=0`. Over the 80 s of play: 8261 holder messages
(~103/s), `[3d] cpu ... desktop_us` average 235 ms/s (up to 319 ms/s), `[3d] tasks` desktop#51 386 ms of CPU
in the 31 frames/s second (line 20580) against 484 ms for the game thread. Every desktop turn was woken by IPC,
and none rendered anything (renders_skipped = turns).

Opcodes (`apps/desktop/protocol.h`, enum desk_v3_opcode from 64):

| opcode | name | source in user32 | rate in game |
| --- | --- | --- | --- |
| 68 | `DESK_V3_WARP` | `SetCursorPos` (`sdk/win32/user32/input.c`) | ~4 per frame (229/2 s at 31 frames/s) |
| 67 | `DESK_V3_POINTER` | `pointer_request`: `ClipCursor`, `SetCapture`, `ReleaseCapture`, `CiukiUserInputPointer` | ~1 per frame (58/2 s) |
| 83 | `DESK_INPUT_SETTINGS` | `u32_settings` | 1 per second |

Both 67 and 68 go through `u32_wire`, which waits for the desktop's `DESK_V3_RESULT`, sleeping 1 ms between
pumps. Each round trip therefore costs the desktop a full turn (2.5-2.9 ms on the 700 MHz CPU: receive,
heartbeat, w32-poll, settings and report on every turn), and blocks the game thread until that turn ends.
hl.exe's main thread was blocked 217-257 ms a second in game (`[win32] activity ... blocked_ms=`).

Half-Life's GoldSrc client (HL SDK `cl_dll/inputw32.cpp` IN_Accumulate/IN_MouseMove) reads GetCursorPos and
recentres with SetCursorPos each time the engine accumulates input, several times a frame, with or without
motion. hl.exe (the launcher hosting hw.dll) imports ClipCursor, SetCapture, ReleaseCapture and ShowCursor;
hw.dll imports GetCursorPos/SetCursorPos and exports IN_UpdateClipCursor (imports read with `objdump -p` from
the private install copy, never copied into the tree). The 1-per-frame POINTER is the same clip rectangle set
again every frame: user32 sent every non-NULL ClipCursor to the desktop, unchanged or not.

Windows 98 sends none of this to a shell process: the cursor position and the clip rectangle are USER's own
state (Windows 98 Resource Kit, chapter 28 "User": the raw input thread and USER keep the input state; no shell
in between). Wine 10.0 (`build/external/wine-10.0`): `server/queue.c` set_cursor_pos clamps the position to
the clip and queues a WM_MOUSEMOVE at it, merged into a trailing one (merge_mousemove); set_clip_rectangle
stores the rectangle and warps the cursor only when it lies outside; `dlls/win32u/input.c` NtUserSetCursorPos
moves the hardware pointer only when the position changed, NtUserGetCursorPos reads the shared position.

### Change

- Opcode 68: covered by fx-wormsmouse (17a09ee14): SetCursorPos/GetCursorPos act on the kernel lease route
  while a full-screen holder is routed, and no `DESK_V3_WARP` is sent. This lane first implemented the same
  thing and dropped it on the lead's note; nothing of it remains in this diff.
- Opcode 67 (this lane): `sdk/win32/user32/input.c` `pointer_wire` keeps the last pointer state the desktop
  confirmed (window wire id, generation, the 20-byte payload). An identical request is answered locally, as
  Wine's server stores the same rectangle and moves nothing. The desktop answers every accepted POINTER
  request with `DESK_V3_POINTER_STATE` carrying the new flags just before its RESULT (`apps/desktop/client.c`:
  desk_v3_pointer_release, then the new state), and sends one whenever it changes or releases a window's
  pointer state itself (focus loss, Alt+Tab, shell overlays, revoke). Every POINTER_STATE read from the
  channel (`sdk/win32/user32/desktop.c` event_dispatch_desktop, in channel order, before any deferral to the
  window's thread) forgets the confirmation and is remembered. A request is confirmed only when, once its
  RESULT is in, the newest state read names its window with its flags. A release that the same channel
  drain read after the RESULT therefore leaves it unconfirmed, and so does a desktop that does not echo. A
  refused request confirms nothing. The key changes with the window's wire id/generation (reconnection,
  recreation) and with its position (the payload is client-relative).

With both lanes merged, hl.exe's per-frame desktop traffic is zero. What remains is DESK_INPUT_SETTINGS once a
second and real state changes (ShowCursor visibility crossings, a new clip rectangle, focus).

### Tests

`tests/host/win32/user32/user32_test.c` (production USER, fake desktop answering like client.c: POINTER_STATE 0
then the new flags before the RESULT): ClipCursor of the same rectangle six times sends one POINTER; another
rectangle and back each send; a desktop release (POINTER_STATE 0) makes the next identical request go out
again; a release read right after the RESULT leaves the request unconfirmed (the next identical one is sent);
a refused request confirms nothing; without the echo every request is sent; ClipCursor(NULL) as before.
Line `PASS fx-hlperf USER: a repeated ClipCursor is not sent until the desktop changes the pointer state ...`,
required by `tests/host/win32/user32/test_user32.py`.

## 2. In-game frame time: CPU, desktop, driver, GPU

### What the records show

The 31 frames/s second (lines 20576-20599): `[3d] cpu game_us=531066 desktop_us=301344 display_us=6350`;
`[3d] driver control_us=39173 submit_us=24473 fence_poll_us=101 fifo_wait_us=0`; `[3d] control event_wait_us=259
verify_us=14441`; `[3d] gpu busy_us=1010501 window_us=1010502 wait_us=101 bound=gpu`; `[3d] feed busy=0
queued=0 idle=0 ... shadow=1`. The heavier 13 frames/s seconds (line 20214 on) show hl.exe#146 589+114 ms of CPU,
desktop 176 ms, control_us 96 ms (submit 61 ms, verify 35 ms), the same 100 % "gpu busy" and fence waits of
0.1 ms.

Attribution per frame at 31 frames/s (32.3 ms): game thread 15.6 ms (user 12.5, kernel 3.1, of which the
Linux DRM verifier and fake-DMA PIO 1.3 ms), desktop 12.5 ms (all of it the per-frame round trips above),
display worker 0.2 ms, the rest other tasks and idle. The CPU waited for the GPU 101 us a second, and no
status read ever found the engine busy. The GPU is not the limit: the frame rate is set by the CPU, and the
desktop takes 30-40 % of it.

`bound=gpu` was an artifact of our estimator (`src/kernel/drivers/video/s3savage/owner.c`, fx-savage16).
gpu_ring_queued extended an open proof to the time of every new batch ("seen = now"), although queueing a
batch proves nothing about the time since the previous proof. On the T23 the transport reads the DRI shadow
status page (shadow=1), so no queue-count read (gpu_queue_read) ever closed the proof. Each frame queued its
batches before its next ring read, so the proof ran continuously and busy_us followed window_us.

### Change

`savage2d.h`: each ring entry records `queued_us`. `owner.c`: gpu_ring_queued opens a proof only when none is
open and never extends one. gpu_ring_read continues a proof only when the oldest pending batch was already
queued at the previous proof point (the engine runs batches in order, so it held that batch the whole time);
otherwise it closes the old proof and opens one at that batch's queue time. busy_us stays a lower bound, as
fx-savage16 defines it. Nothing in the command path, the Mesa savage driver or the Linux DRM sequence changes
(rule 3).

### Tests

`tests/host/savage_cob_test.c` shadow_estimate: the production owner on the timed bus/GPU model with the shadow
status page and the trial's thresholds (hi 30240, lo 27680), one-frame-in-flight presentation. `hl_like`
(3 ms GPU, 26 ms CPU a frame): `busy_us=0 true_busy_us=60019 window_us=403374 bound=cpu`. `gpu_bound`
(90 ms GPU): `busy_us=930019 = true_busy_us bound=gpu`. Built against the previous owner.c (fixture include
pointed at `git show HEAD:...owner.c`), hl_like gives `busy_us=403374 window_us=403374 bound=gpu` and fails both
checks: the trial's artifact reproduced. The existing gpu_estimate/overlap/sleep/sync/feed models are unchanged
and pass.

## 3. The launcher menu "drawn wrong at first, then composed"

### What the records show

The menu is the launcher's GDI dialog (class HalfLifeLauncher, owner-drawn Buttons and Statics) on the GDI
primary lease (`[user32] display phase=gdi-primary`, 640x480x16). The GDI presenter presents it periodically
(`present at=periodic path=flip-damage`, ~15 Hz, lines 17092 and 17222). The lease's first frame (line 16601,
`present_lease=first-frame ... path=flip`) came after the composed launcher window, before the intro AVIs. The
order of the first frame is not the problem.

After the second intro AVI is destroyed (line 17074), the launcher shows its buttons and draws them one by one
(WM_DRAWITEM, `[user32] ownerdraw` lines), interleaved with string-table loads from HL_Res.dll and a batch of
256 registry RPCs that waited 362 ms (line 17131). The main thread was blocked 791 ms in that second
(line 17148, WaitOnAddress: the process's registry transport lock, FastPebLock, and USER). The first pass took
about 2.5 s (859.5 to 862 s): the periodic presents showed it half done and with the placeholder captions
("IDS_MAIN_..."). Then the launcher localises its captions and the second pass redraws all ten buttons at once
(the lines before `api=CreateDialog title="Half-Life" ... result=pending`, line 17239). On Windows 98 the same
two passes take a few milliseconds, so the intermediate state is never seen.

### Change

The cause is the cost of the first pass, and its dominant part is ours: the registry round trips (item 4).
No presentation deferral was added. GDI draws immediately on Windows 98, and a "present only complete
frames" rule for GDI would be invented behaviour. Of the rest, the string loads are local; the AVI and
SysAnimate32 threads are listed as a remaining gap.

## 4. The slow load

### What the records show

New Game to the first playable frame: about 896 s (click) to 932.6 s, of which the difficulty dialog until
904.6 s and the level load 914-932.6 s (19 s). Costs in the load:

- registry: 10 batches of 256 RPCs in the load (lines 19235-20165), 5 s of waiting for the game thread
  (586+759+773+672+346+358+353+380+382+381 ms). In the whole session there were 16 batches (4096 RPCs, 6.9 s).
  The process cache answered 0-8 of 256 value reads (`registry-cache:256.hits:`, lines 19335, 20163). In the
  load ~2560 RPCs carried only ~768 value reads (3 registry-cache records), the 3:1 shape of
  RegCreateKeyEx/RegQueryValueEx/RegCloseKey per value. That is the Quake-engine Sys_GetRegKeyValue pattern,
  and hw.dll imports RegCreateKeyExA.
- CD: a 4 KiB read of the CD-ROM took 2.8 s (`D:\n5.tmp` CD check, lines 18109 and 18153, `vfs_hold drive=D
  ms=2803`), and a native call 69 (DEVCTL) blocked 2.4 s at engine start (line 18874; the CD again, MCI CD
  audio). That is drive spin-up: hardware, not ours.
- files: 722 opens, 393 reads, 460 seeks, 265 stats in 4 s (`file-cost-window`, 1.5 s), CPU in user mode for
  the rest (model and texture loading).

Why every value cost three RPCs: ntdll's handle cache (fx-hlmode, `registry_handles.h`) retained only
W32R_OPEN. RegCreateKeyEx is W32R_CREATE, and the broker (`apps/registry/broker.c` win32_dispatch) treated
every CREATE as a mutation: its publication barrier bumped the cache stamp of every process, even when the key
existed and nothing changed. So no read cache hit either.

### Change (lead decision: accepted with conditions (a)-(c))

- Broker: a CREATE is dispatched exactly as before (same access checks, same reply, REG_OPENED_EXISTING_KEY =
  disposition 2 for an existing key: Microsoft Learn, RegCreateKeyEx; `apps/w32srv/registry.c` walk). It is
  published after its dispatch and before its reply, unless it opened an existing key without error. The
  broker serves one request at a time, so no reply can carry the new key before the stamp changes, and a
  reader's cache check in between sees the registry of just before. Any error is published as before (a
  failed create may have added intermediate keys, as the reserved-key test shows).
- ntdll: a CREATE answered with disposition 2 is retained like an OPEN (same request bytes, same publication
  stamp, the replay says "opened" again). A CREATE that made the key is not retained.
- Record: `[win32] load check=registry-ops:256.create:C.open:O.query:Q.set:S.close:X.other:R.rpcs:B
  module=ntdll.dll` every 256 key requests. It names the calls and how many needed the broker; the trial's
  `registry-rpc` record could only count RPCs.

Condition (b), invalidation. A retained handle or cached read is used only while the publication stamp is the
one it was stored under. Every published change bumps the stamp: SET, DELETE_KEY, DELETE_VALUE, a CREATE that
adds or fails, W32R_HIVE load/unload/replace, native root writes, restart-journal steps (rb_registry_step,
rb_remove_values) and ACCOUNT publications. The endpoint generation and service teardown disable it (kernel
`CIUKI_SECURITY_REGISTRY_CACHE_QUERY`). This is stronger than "touching the key or an ancestor": any
publication invalidates every entry. W32R has no rename or security-change operation. A process's identity
does not change during its life. The one hive change that does not publish, a user-profile mount/unmount
(broker trim_mounts), cannot strand a retained handle: a retained link or a held handle keeps the mount in
use (mount_in_use). This process's own RegDeleteKey publishes. Its RegCloseKey of a replayed handle makes that
handle invalid at once (`fx-hlmode` behaviour, tested), while the retained broker handle stays for the next
identical open. A miss always goes to the broker.

### Tests

`tests/host/win32/service_transport_test.c` (production ntdll client, broker and w32srv registry):

- 1000 RegCreateKeyEx/RegQueryValueEx/RegCloseKey cycles of an existing key: 0 broker RPCs (3000 before; on
  the old broker the check fails).
- the registry-ops record: `registry-ops:256.create:85.open:0.query:85.set:0.close:86.other:0.rpcs:0`.
- a created key answers "created" once, then "opened", retained.
- condition (c) 1: a value read through the retained create, the key deleted by another process (pid 999,
  through the cache fence), then the create: a new key made at the broker, the old value never answered.
- this process's own RegDeleteKey: the next create reaches the broker.
- condition (c) 2: a restart-journal change of the hive (rb_registry_step, fx-instacc) while the create and
  its value read are retained: both reach the broker and read the new value. A W32R_HIVE REPLACE goes through
  the same mutation fence in win32_dispatch; it is not driven here, because it needs handed-over hive files.
- condition (c) 3: HKLM\Software\CiukiOS\Restart (wr_reserved_key) refused with 5 on every create, each a
  broker RPC, also relative to a retained handle of its parent.

`tests/host/security/test_win32_broker.py` (12 tests, including the dead-client CREATE case whose comment now
says where the publication happens) passes.

## 5. Quit with Alt+F4 (lead's note)

The self-test's quit phase (log lines 24041-24681, appended to the boot log after the first read) asked the
window to close twice: `[user32] close phase=request hwnd=39033 lease=1`, then `close phase=declined-by-program
hwnd=39033 message=274 lease=1` (lines 24160-24161, 24467-24468). hl.exe lived on until the self-test killed it
(`[win32] exit pid=60 ... reason=killed`, line 24681).

The desktop's close request (title button, Alt+F4, task button Close) reaches the program as Windows'
WM_SYSCOMMAND SC_CLOSE (T23 c42f556e, `sdk/win32/user32/desktop.c` DESK_CLOSE_REQUEST). Half-Life's own window
procedure ignores it. The "Half-Life" class (hl.exe RegisterClassA at 0x45df03, lpfnWndProc 0x45b910, class
name at 0x4bcf7c) handles WM_SYSCOMMAND at 0x45bbc0. wParam 0xF060 (SC_CLOSE) or 0xF140 (SC_SCREENSAVE) returns
0 without DefWindowProc (0x45bbc7-0x45bc20); other commands go to DefWindowProc. WM_CLOSE (0x45baf1) only queues
the engine command "quit prompt\n" (string at 0x4bfce0), the in-game quit question. (Disassembly of the private
install copy with `objdump -d`; nothing copied into the tree.) On Windows 98 the same message reaches the same
procedure (Alt+F4 becomes SC_CLOSE only through DefWindowProc, Microsoft Learn WM_SYSCOMMAND), so Half-Life does not quit
on Alt+F4 or the taskbar's Close there either; one quits from the game's menu or console. The
"declined-by-program" record is therefore the Windows behaviour, and the OS needs no change here. The self-test
case `games.hl.newgame` should quit the way a player does (Esc, Quit, or the console `quit`), not by a close
request; that case belongs to the self-test lane.

## 6. Verification

See `build/codex/fx-hlperf-report.md` for the command table with exit codes.

## Expected T23 records (next image with fx-wormsmouse and this lane)

- `[console] [desktop] lease ... holder_msgs=` in game: about 2-4 per 2 s (only `83:` and real changes), from
  120-310; `turns=` and `busy_us=` down accordingly; `[3d] cpu ... desktop_us=` under 30 ms/s, from 150-320.
- hl.exe main thread `[win32] activity ... blocked_ms=` in game well under 100 ms/s, from 217-257.
- `[gl] second frames=`: the desktop's 12.5 ms per frame returns to the game. Expect about 45-55 frames/s in
  the scene that ran at 31 (game 15.6 ms a frame plus ~3 ms of others), and 15-18 in the 13 frames/s scene
  (there the game thread itself takes 54 ms a frame: Mesa's software TnL and the DRM verifier).
- `[3d] gpu ... bound=cpu` with busy_us a small fraction of window_us in those scenes; bound=gpu only when the
  CPU waits for fences (`wait_us`) and reads find the engine busy.
- `[win32] load check=registry-ops:256...` names hl.exe's calls; in the load, `rpcs:` far below 256 and
  `registry-cache:256.hits:` near 256. The level load is expected about 4-5 s shorter (~19 s to ~14 s), the
  menu's first paint about 0.4 s shorter or more; CD spin-up waits (`vfs_hold drive=D`) stay.
