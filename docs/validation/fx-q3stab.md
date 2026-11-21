# fx-q3stab: description-slot panic, program end of a lease holder, "No more processes"

Directive `docs/directives/fx-q3stab.md`, base `wt/beta-img53L` (9b2bf3906), worktree `wt/q3stab`, 2026-11-21.
Host evidence only (no QEMU, no image). The trial-machine checks are listed at the end; the commands and exit
codes are in `build/codex/q3stab-report.md`.

## Trial evidence (image d44cde08, upd12l)

Read in place (private, not copied): netlog `legacy/local/physical/unknown/net/boot-000048-d44cde08-*.log`,
reports `legacy/local/physical/upd12k/games-q3-agp0*`, `games-q3-agp1*`, the lead's
`build/lead-scratch/q3-auto.sh` and `q3-auto.out`.

| Record | Reading |
| --- | --- |
| last two lines, `probe=panic ... eip=c050bfb2 cr2=00000000 task=storage-writer`, `eax=0 ebx=c0b6af54 esi=7e edi=c0b7f9f8` | `identity_change` (vfs.c), compiled with the kernel flags: `esi` counts down from 128 (`movl $0x80,%esi` ... `decl %esi`), so the slot is **2** (not 126); `ebx` = `&descriptions[2].stream`, `-0x24(%ebx)` = `refs` != 0, `-0x30(%ebx)` = `node` = 0, `cmp %edi,(%eax)` = `node->volume == vol` |
| `[storage] barrier task=storage-writer#15 ... bytes=4096` every ~250 ms | the storage writer appends the log: every append is a FAT write whose `identity_changed(FAT_ID_WRITE)` walks all 128 slots inside a VFS_IO window (namespace released) |
| `end task timeout pid=17 window=5` 5 s after the old driver's End Task, then `present_lease=revoke ... result=-16` twice, `0` after `savage-ddx step=leave_vt` | the revoke's mode change met the game's entered 3D job (`mode_refused step=admission ... accel_inflight=1`) and was retried until a gap |
| no `window ... state=closed` for pid 17/19, `quit_timeout` | Quake III never processed a close (its WM_CLOSE appends `quit` and DefWindowProc destroys the window: source below) |
| `ciuki-areatest: capture: No more processes`, report `shot_err=11 shot_failed=1` | **not** process exhaustion: `apps/sshd/shell/screenshot.c` prints `ciuki_strerror(errno)` of `DISPLAY_GET_CAPTURE`; 11 = EAGAIN, which newlib words "No more processes"; the capture's `fbdev_capture_rows` answers -EAGAIN when `present_begin` finds the presenter busy (the full-screen game's frame) |
| sessions at lines 19008/19758: `Pubkey auth succeeded` then `Exit ... Exited normally` ~2 s later, no `User ... executing` | Dropbear logs `executing` before any spawn (`svr-chansession.c` `sessioncommand`), so no exec request was handled; "Exited normally" is `svr_remoteclosed` (EOF on the socket, `svr-session.c`). The lead's `t23.sh` calls (`setagp 1`, `ciuki-reboot`) printed nothing within their `timeout 30`: the server saw EOF while the client saw no close. No spawn failure is in the evidence. |

## Research (primary sources)

| Source | What it says | Used for |
| --- | --- | --- |
| id Software, Quake III Arena GPL source, `code/win32/win_wndproc.c` `MainWndProc` (github.com/id-Software/Quake-III-Arena) | `case WM_CLOSE: Cbuf_ExecuteText(EXEC_APPEND, "quit"); break;` then `return DefWindowProc(...)`; `WM_SYSCOMMAND` only swallows `SC_SCREENSAVE`; no Alt+F4 handling | a close that reaches the window procedure ends the game within a frame; Alt+F4/SC_CLOSE go through DefWindowProc |
| same, `code/win32/win_main.c` `Sys_GetEvent` | `while (PeekMessage(&msg,NULL,0,0,PM_NOREMOVE)) { if (!GetMessage(...)) Com_Quit_f(); ... DispatchMessage(&msg); }` every frame | the game pumps its queue each frame, also while rendering |
| Dropbear 2026.94 (`build/external/dropbear-2026.94/src`) `svr-session.c` `svr_remoteclosed`, `svr-chansession.c` `sessioncommand`, `common-channel.c` `check_close`, `common_recv_msg_channel_data` | "Exited normally" = remote closed; `executing` is logged before the command starts; a session channel closes after its fds reach EOF and `exit.exitpid != -1`; data to a closed `writefd` is dropped | reading the two sessions; the spawn-failure report (stderr + exit-status) |
| POSIX `<errno.h>`, newlib `strerror.c`, Microsoft DirectDraw surface loss, `TerminateProcess` | see `build/codex/q3stab-report.md` (quoted with URLs) | EAGAIN wording; Windows takes exclusive mode back and the program's calls report `DDERR_SURFACELOST`; End Task = TerminateProcess |
| Windows 98 Resource Kit (`build/rskt/wrkc25_5.htm`), fx-endtask's research (`docs/validation/fx-endtask.md`) | Close Program / End Task; the "not responding" dialog bound to its process | unchanged here: the dialog's End Task is `terminate(pid, SIGKILL)` (`client.c` `desk_end_task_choice`) |

## 1. Description-slot panic

### Why the walk was unsafe

`identity_change` claimed: "The caller reserves this volume through publication. Description slots on it cannot
close/reopen until this callback has returned." The walk, however, reads `d->node->volume` of **every** slot of every
drive to find the ones on its volume, while it runs with namespace released (VFS_IO window). Slots of other drives,
and on its own drive a private reader's final release (read path: `refs++`, namespace dropped, `release_description`
with no reservation), change meanwhile. The kernel holds preemption off while an `fs_lock` is held and IRQ returns to
kernel mode never call `schedule()` (`arch/trap.c`), so on this uniprocessor only a state that survives a blocking point
is visible to the walk: a slot with `refs != 0` and `node == NULL` is such a state, and the code had one producer of it,
a release of a slot whose `refs` was already 0 (`else d->refs--` -> UINT_MAX, node NULL; never reused, every walk
dereferences it).

### Audit of the writers (who can release a slot it no longer owns)

| Path | Before | After |
| --- | --- | --- |
| `open_claim` (DOS/legacy create, truncate, LFN access date) | `t->handles[h]=d` published **before** the create/truncate/access-date transactions, which drop namespace (turn waits, `wait_unturned`); the undo cleared `d` and decremented the node whatever other reference existed; the success path re-wrote `d->node` and `t->handles[h]` even if the slot had been freed (a teardown's close) and reused | the open owns the description's single reference until it completes; the handle is published at the end (lowest free handle, never over one that appeared, `-EBADF` if the table was destroyed); the undo is `release_description` (drops only its own reference; a transaction pin finishes the release; final-close callbacks run as for a close) |
| `release_description` | `refs==0` -> `refs--` (UINT_MAX, node NULL) | refused and counted (`site=release`, `-EBADF`), slot unchanged; a live slot without a node is reclaimed |
| final release, network release, `ro_open`, network open | `memset(d)` / `memset(node)` / `*desc=(...)` under namespace only | `description_publish` / `description_retire`: the 0 <-> live transition of `refs` and `node` (and the node's clearing) in one `identity_lock` section |
| `identity_change`, `vfs_identity_expire` (the walkers that run without namespace) | `d->refs && d->node->volume==...` | `descriptions_cancel`: under `identity_lock`; a live slot without a node is skipped, counted once per slot and reported (`[storage] vfs_description fault count= slot= refs= site= task= op=`) |
| other walkers of `descriptions[]` / `nodes[]` (`open_claim`/`ro_open` share checks, transaction pins, `node_busy`, `px_share_locked`, `open_holder`, `dos_file_volume`, `vfs_table_destroy`, mount/partition busy checks) | under namespace; pointer comparisons or nodes only | unchanged (correct under the namespace lock) |

Lock order, recorded in `vfs.h`: namespace -> `identity_lock` -> cache lock (`cache_stream_cancel`); `cache.c` never
takes `identity_lock`, and `identity_lock` is still never held across I/O or namespace acquisition.

### What is and is not proven

- The exact trial state is reproduced and survived: host case 1 plants slot 5 with `refs=UINT32_MAX node=NULL`; the
  original `vfs.c` (HEAD) faults in `identity_change` at `vfs.c:1404` under ASan (the trial's line), the new code
  skips, counts and logs it.
- The open/teardown interleaving (host case 2) on the original code does not corrupt (teardown waits for the other
  process's transaction lifetime, then the open returns handle 0 into the destroyed table); with the new code the
  teardown is prompt and the open fails `EBADF` with every slot and node free.
- Which path produced the trial's slot 2 is not identified from the log (no record names it). The fault record now
  names the slot, its `refs`, the walk or release site, the task and its tagged operation, so the next occurrence
  identifies its producer instead of panicking.

## 2. Program end of a full-screen lease holder

| Item | Finding | Change |
| --- | --- | --- |
| WM_CLOSE / SC_CLOSE to the lease window | desktop `request_close` queues `DESK_CLOSE_REQUEST` (held, never dropped, when the transmit queue is full); user32 posts `WM_SYSCOMMAND SC_CLOSE` to the owner thread; our `DefWindowProc` sends `WM_CLOSE` for SC_CLOSE and destroys on `WM_CLOSE`; Quake III pumps every frame. One loss point: user32's deferred-event queue refused **any** non-edge event, the close request included, once 256 events were queued (`u32_fail(1816)`, silent) | control events (close request, closed, focus, configure, lease...) get the reserve that key edges have; a refusal is logged (`[user32] shell event refused opcode= window= queued= refused=`); `[user32] close phase=request|declined-noclose hwnd= lease=` and `phase=declined-by-program` record each close and its outcome in the game process |
| End Task after the dialog | the "not responding" dialog's End Task is `d->terminate(pid, SIGKILL)` (TerminateProcess) | unchanged; the self-test does not answer that dialog (decision below) |
| lease revoke -16 while the holder renders | a mode change (every revoke) refused at once when `accel_inflight` (the game's entered 3D job); retried with backoff (50/100/150 ms, then 1 s) until a gap | `change_begin` waits for the job in flight, at most `FBDEV_INFLIGHT_BOUND_MS` (500 ms), while new 3D jobs (`fbdev_render3d_enter`) and preparation pins are refused and `fbdev_render3d_interrupted()` is true (Mesa platform waits end with -EINTR); a change asked by the claim's own task (inside its yield, `grants_display_yield`) is refused at once as before (`inflight_owner`, set with `accel_inflight`); recorded `[display] mode_inflight_wait waited_ms= sleeps= bound_ms= result=drained|timeout` |
| termination of a rendering holder | process exit -> `display_present_process_exit` -> revoke; the display worker retries a pending restore every <=1 s; a job never outlives its own bounds (slices, the engine's hang reset) | the revoke now drains the dying holder's last job instead of losing the race to it |

## 3. Exhaustion

- Process table: `CIUKI_PROCESS_MAX` 64, threads 64 a process. No record of the trial shows a refused process or
  thread creation; the "No more processes" line is the screenshot capture's EAGAIN (table above). The limit is not
  changed (an ABI constant; decision below).
- Capture during a full-screen game: `display_capture_system` waits for a gap between the game's frames (1 ms
  sleeps, at most `CAPTURE_BUSY_MS` = 500 ms a capture) instead of failing at the first busy band; recorded
  `[display] capture presenter_waits= ms= result=`.
- Wording: `ciuki_dstrerror` (English) gives EAGAIN as "Resource temporarily unavailable" (POSIX's meaning; the
  Italian table already said "Risorsa temporaneamente non disponibile"); newlib's "No more processes" misled
  fx-desk-threads and this directive.
- SSH: a session whose shell cannot be started now gets `<shell>: cannot start the session: <reason>` on stderr and
  exit status 127 (Dropbear port `ciuki_command_failed`), instead of a bare channel failure. The trial's two sessions
  never reached that point (no exec request handled).
- Self-test: a game check whose executable still has a running instance (process list, `at_game_process_is`) is not
  started: `previous_instance_running`, figure `running_pid` (`apps/areatest/games.inc`, `scripts/test/t23_games.py`,
  `docs/design/area-selftest.md`).

## Host verification

See `build/codex/q3stab-report.md` (commands, exit codes). New cases: `tests/host/fs/test_description_slots.c`
(group `description-slots`, focused `host_fs_tests.sh --description-slots`), `tests/host/fbdev_test.c`
`render3d_drain_tests`, `tests/host/display_capture_system_test.c` `check_busy_capture`,
`tests/host/areatest/model_test.c` (`at_game_process_is`), `tests/host/l10n/test_gaps.py` (EAGAIN),
`tests/host/test_sshd.py` (patch content).

## Decisions needed (lead/owner)

1. **Self-test End Task in the dialog.** Windows 98's user answers "This program is not responding" with End Task
   (TerminateProcess). The driver does not (its key goes to the focused window and the window list has no internal
   dialogs); a game that ignores the close stays (`quit_timeout`), now without starting a second instance. Answering
   it needs a desktop AREATEST query of the focused internal dialog's kind (a protocol change in fx-endtask's area).
2. **Process limit.** No evidence of exhaustion; `CIUKI_PROCESS_MAX` (64) stays. Raising it is an ABI change
   (`abi.h`, the process list records, `ciuki_proc_list` buffers).

## What the lead must check on the trial machine

1. Quake III self-test (`ciuki-areatest run only=games.q3`): BOOT.LOG shows `[user32] close phase=request hwnd=...
   lease=1` in the game when Alt+F4/End Task is sent, and either the game's window closes (`window pid=N ...
   state=closed`) or `[user32] shell event refused` / `close phase=declined-by-program` names why not.
2. `present_lease=revoke ... result=0` at the first attempt when the desktop takes the screen back from a rendering
   game, with `[display] mode_inflight_wait ... result=drained` (tens of ms); no `mode_refused ... accel_inflight=1`.
3. Screenshots during gameplay: no `capture: ...` error, `shot_err` absent; `[display] capture presenter_waits=`
   small.
4. No `[storage] vfs_description fault` record during a long session; if one appears, its `site=`, `task=` and `op=`
   name the path for the next fix.
5. Two runs of a game check in a row with the first left running: the second fails `previous_instance_running` with
   the first's pid.
