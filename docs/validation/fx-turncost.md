# fx-turncost — the desktop's fixed cost per turn and USER's empty PeekMessage cost

Directive `docs/directives/fx-turncost.md` (2026-11-24). Worktree `wt/turncost` from integration `3638b9788`.
Evidence: trial upd12t, `legacy/local/physical/upd12t/boot-000081-hl.log` (private, read only; build
`1059aff48229`), hl.exe pid 60. Line numbers below are of that file. Every figure measured here is a host
figure; the T23 figures in section 5 are expectations for the next image.

## 1. The desktop's turn under a lease (trial)

Lines 21886-21887, Half-Life in game (a typical 2 s sample of the 80 s of play):

    turn-cost window_ms=2004 turns=226 busy_ms=582 ipc-recv=186ms/431 heartbeat=113ms/226 w32-poll=39ms/226
              input-settings=35ms/226 frames=0
    lease     holder_msgs=214 others=2 top=68:169,67:43,83:2 turns=226 busy_us=632773
              wakes=input:0,ipc:215,timer:2,other:9 receives=893 skipped=237 renders_skipped=226

226 turns, 215 of them woken by hl.exe's requests alone; none composed anything; 2.6 ms of desktop time a
turn. The record's marks (desktop.c `turn_mark`) charge the time from one mark to the next, so each name
covered more than its function:

| mark (trial) | what it covered | per turn |
| --- | --- | --- |
| `ipc-recv` (431 = 2 a turn) | the receive system call; after a receive that found nothing, `desk_flush` of that transport (the replies) and the rest of the 320-slot client loop, which called `desk_receive_turn` for every slot, open or not: `desk_flush` of a free slot reads 5-8 fields of its record; and `desk_flush` of every open transport scanned all 320 slots for owned windows | 0.82 ms |
| `heartbeat` | `desk_heartbeat` (8 client-table scans: lease liveness, alert flashes, silent/busy transports, PINGs, close timeouts x2, tooltips, launch placeholders; the presenter's ownership query, a system call), the mixer's sound events (a `MIXER_GET_SOUND` devctl), the second input drain, the watchdog publication | 0.50 ms |
| `w32-poll` | `desk_w32_poll`: the crash-report query (`W32_REPORT_NEXT`), the console watch read, clocks, worker-result mailboxes | 0.17 ms |
| `input-settings` | `input_settings_apply` (a 48-byte comparison) and the frame decision after it (scene reconcile, frame due, the skipped lease frame, watchdog publication) | 0.15 ms |

The client table: `DESK_CLIENTS` is 320 (`protocol.h DESK_CLIENT_SLOTS`), `sizeof(struct desk_client)` 5520
bytes in the i386 host model (1.77 MB), and the fields the scans read lie at offsets 4 (`channel`), 72
(`v3_peer`), 108, 1468 (`v3_busy`), 3896 (`awaiting_frame`), 4816 (`version`), 5016 (`gfx_pending`).
Every slot a scan visits is another 4 KB page and another cache line. The T23's P6-family CPU has a 64-entry
data TLB for 4 KB pages and a 256-512 KB second-level cache, and hl.exe runs between two desktop turns, so a
scan of 320 slots is 320 TLB misses and 320-1000+ cache misses (fx-scperf round 2 found the same in USER:
512 window records of 4.4 KB, "one cache line and one TLB entry per slot").

Windows 98 does none of this per delivered message: input reaches each thread's queue from USER's raw input
thread (Windows 98 Resource Kit, ch. 28 "Core System Components": "Windows 98 uses an asynchronous input
model ... the interrupt handler converts these interrupts to messages and sends the messages to a raw input
thread area, which in turn passes each message to the appropriate message queue"; ch. 25: each Win32
application has its own message queue), and the shell's checks are timers: hung windows after 5 s without
reading input (Microsoft Learn, `IsHungAppWindow`), the screen saver after `SPI_GETSCREENSAVETIMEOUT`.

## 2. Desktop changes

**When the fixed services run** (`apps/desktop/turn_due.h`, header-only, used by `desktop.c main()` and by
the host replay). A service runs on a turn unless all of these hold:

- the poll that ended the previous sleep found only client channels ready, readable or writable
  (`desktop_wake_ipc_only`): input, a timer, a worker completion, a watch (mixer, session, network,
  shortcut folders, console, listener, spooler, SerialKeys) or a hang-up/error/invalid descriptor on a
  channel are full wakes;
- no deadline the previous sleep was planned for has come (`desk_turn_due_sleep` records it; every
  deadline of `desktop_pause_ns` is one: PINGs, busy and close verdicts, session steps, saver and monitor
  idle times, alert flashes, tooltip steps, the lease's 2 s turn, mailbox retries...);
- nothing is owed that must be handled at once: `desk_heartbeat_owed` (client.c, O(1)): no shell or a
  gate desktop (every turn, as before), a lease to revoke or reconcile (state 2/3), a reactivation, a
  restore, a session, MS-DOS mode or shutdown sequence, an animation, a lease state that changed since the
  heartbeat's last run; `desk_w32_poll_owed` (win32_native.c, O(1)): a pending accept or no listener, a
  start in progress (AppStarting feedback), a launch, console or restart result, a shutdown or session
  sequence, a w32srv to restart; the reap: a shutdown or session;
- it ran less than 100 ms ago (`DESK_DUE_PERIOD_NS`).

Every service of a turn decides on the turn's own clock (`desk_turn_due_begin`): decided on their own later
readings, one service's period ended between them and the services' deferrals interleaved (first host
replay: 15 heartbeats a second instead of 10). A deferred service runs on the first client turn after its
period while traffic continues; when traffic stops the sleep ends at twice its period
(`desk_turn_due_next`), so deferred work is never later than 200 ms and a stream of client wakes adds no
timer wakes (a 100 ms bound added ~10 timer turns a second in the replay).

Services gated: the heartbeat with the mixer's sound events (`desktop_turn_heartbeat`), the Win32 poll
(`desktop_turn_w32`), the second launch-completion pass and `waitpid` (`desktop_turn_reap`). Not gated (they
are per-turn by nature or cheap): input, the IPC stage, the shell services, the frame decision, the late
input drain, the pointer and lease-route ticks.

**Scans removed** (same results):

- the IPC stage (`desktop_receive_clients`) skips slots without a channel: `desk_receive_turn` only
  flushed them, and `desk_flush` of such a slot does nothing (`desk_drop_client` clears the record; nothing
  is queued without a channel, `desk_queue`);
- `desk_flush` scans the table for an anchor's owned windows only while one holds a state reply
  (`owned_owed`, set by `owned_queue`, the only place an owned slot's reply is left pending); a scan that
  stops at a refilled ring leaves it owed;
- `desktop_watchdog_work` does not scan under a lease (its answer was forced to 0 there); in the trial the
  lease kept damage, so that scan did not run: no T23 gain is claimed for it.

**Attribution.** New marks: `ipc-flush` (after a receive that found nothing: the transport's replies and
the client loop), `sound-events`, `input-late` (second drain and watchdog publication), `frame-prep` (the
frame decision, apart from `input-settings`), `reap`, `pause` (the work between the services and the poll:
offscreen-cache step, late input, pointer/lease-route ticks, `desktop_pause_ns`, the poll set; the sleep
itself is still not charged). `busy_ms` therefore now includes `pause`. A new record, with the turn-cost
record or in any 2 s sample with 50 or more client-only turns:

    [desktop] turn-due window_ms= turns= ipc_only= heartbeat=runs/skips w32=runs/skips reap=runs/skips

The existing records are unchanged in format; a heartbeat, Win32 poll or reap that runs keeps its records.

## 3. USER's empty PeekMessage

Wine 10.0 (`dlls/win32u/message.c`): `peek_message` makes no server request when `check_queue_bits` finds in
the shared queue that nothing is pending, unless the last real `get_message` is 3000 ms old;
`check_for_driver_events` processes driver events at most once per 1/8000 s; `NtUserPeekMessage` on an empty
queue runs `flush_window_surfaces(TRUE)` and `NtYieldExecution()`. Our USER already made no `W32_MESSAGE` call
on an empty peek of a latched GUI process (fx-q3msg) and yields once (fx-hlplay, fx-scperf round 2:
`W32_S_YIELD_PROCESS`, which returns at once unless a thread of the same process is ready). What remained was
USER's own work, the client-side analogue of Wine's server-side paint and timer bits:

- `u32_mark` scanned the windows twice (this thread's paint, then the other threads'): one pass now, same
  predicates, same MARK calls in the same order;
- `peek_message` then scanned the windows again for its paint selection and the timers for its timer
  selection: not when `u32_mark`'s answer stands (no sent message processed, the USER lock not released
  since its scan: `u32_suspends`, counted in `u32_suspend`) and it found no paint and no due timer;
- the empty peek's flush (`u32_flush_now`) called `IsWindowVisible` (a parent walk) and `IsIconic` for every
  window: a window with no update, no scroll and no DC to harvest is skipped first;
- the pump's PING loop called `u32_tid()` (a backend call) per window slot: once;
- the dialog-hidden check (every 500 ms on a `PM_NOREMOVE` idle peek) scanned all 512 slots: the slots in
  use;
- `lease_input_drain` (every pump of a program on the kernel's mouse route) scanned the windows for an
  active lease before reading the queue page's "a routed record waits" bit: the bit first (both are plain
  returns).

The yield is Wine's and stays. Host cost of one empty `PeekMessage` with Half-Life's launcher windows (29),
`test_production_user32` (ASan/UBSan build): 1531 ns at the base revision (`build/codex/turncost-baseline-
user32.log`), 1051-1120 ns now; with the loops forced over all 512 slots 5223 -> 3350 ns; 1 kernel call and 1
yield per peek before and after.

**Record** (`messages.c peek_account`, per process, 2 s windows of the process's clock, written when the
window had 200 or more empty `PeekMessage` calls, at most 300 a process):

    [user32] empty-peek pid= window_ms= peeks= empty= polls= yields= calls= work_us= yield_us= max_us=

`peeks`: `PeekMessage` calls; `empty`: those that found nothing; `polls`: empty internal peeks (GetMessage,
modal loops); `calls`: `W32_MESSAGE` calls made by the empty `PeekMessage` calls; `work_us`: their time in
USER before the yield; `yield_us`: their time in `W32_S_YIELD_PROCESS` (the kernel call and any thread of the
process it let run); `max_us`: the longest single one. Time-stamp counter converted with the window's own
milliseconds.

**Trial profile of the menu loop** (lines 17650-17744, menu-wait; six `[3d] prof` records, 5755 samples,
4299 in user mode): hl.exe made ~5,700 system calls a second; thread 99 (the launcher's MFC idle loop) ran
470-480 ms a second in user mode. Mapped with the DLL layout of the same day's builds (worktree builds of
02:54 and 06:00, `ntdll` 0x70000000-0x7004d000, `gdi32` 0x703b0000-0x7044c000, `user32` 0x70450000-
0x70891000; the trial build's own symbol map was not kept), the ten hottest pages of each record give
user32 19.8 % of all samples, gdi32 19.4 %, ntdll 14.9 % (one 64-byte line, `__chkstk` in the 02:54 map:
stack probes of frames above 4 KB; Wine's DIB primitives `convert_to_8`/`blend_rects_*` have 36 KB frames).
Function names inside user32 and gdi32 from that map are not reliable for the trial build and are not
claimed. The new record measures the empty peeks' share on the T23 directly.

## 4. Host verification

See `build/codex/fx-turncost-report.md` (commands, exit codes). The replay (`tests/host/desktop/test_turncost.py`,
`turncost_test.h`) drives `desktop.c`'s own turn functions in `main()`'s order (the footprint build includes
`desktop.c`), at 150 client wakes a second in real time, with an 8 MB working set touched between turns (the
game evicting the desktop's lines): once as the previous loop ran a turn (every service every turn, every
slot through `desk_receive_turn`, every flush scanning for owned windows) and once now. Source checks tie
`main()` to the same functions. Typical host result (ASan/UBSan, -O1):

| | before | after |
| --- | --- | --- |
| busy per turn | 51.8 us | 18.1 us |
| `ipc-flush` | 27.5 us | 3.2 us |
| `heartbeat` (amortised over all turns) | 9.96 us | 0.90 us |
| heartbeat / Win32 poll / reap runs in 4 s | 600 / 600 / 600 | 40 / 40 / 40 (at most 106 ms apart) |
| timer wakes added | - | 0 under traffic; 200 ms after the last run when it stops |

## 5. Expected T23 records (next image)

Same traffic as lines 21886-21887 (215 client wakes per 2 s under Half-Life's lease):

- `[desktop] turn-due ... ipc_only=~215 heartbeat=~20/~205 w32=~20/~205 reap=~20/~205`.
- `[desktop] turn-cost`: `heartbeat` ~20 runs per 2 s, ~0.45 ms each (~9 ms, was 113 ms); `w32-poll` ~20 runs
  (~3-4 ms, was 39 ms); `ipc-recv` the two receive calls a turn only, `ipc-flush` the replies and the loop
  over open transports (together expected well under the 186 ms of `ipc-recv` before: the closed-slot
  flushes and the owned-window scans, about 300 + 320 slot visits a turn, are gone); `input-settings`
  small, `frame-prep` most of the former 35 ms; a new `pause` mark (pre-sleep work, not counted before).
  Expected `busy_ms` from ~580 to ~250-350 per 2 s with `pause` included; the lease record's `busy_us`
  (turn start to sleep) correspondingly lower.
- Half-Life's menu: `[user32] empty-peek pid=<hl.exe>` every 2 s with `empty` in the thousands; `work_us`
  divided by `empty` is USER's cost of one empty peek on the 700 MHz CPU, `yield_us`/`yields` the kernel
  yield's; `calls` near 0 (latched GUI process).
