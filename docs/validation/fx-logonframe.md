# fx-logonframe — the ~480 ms logon frame (2026-11-24)

Directive: `docs/directives/fx-logonframe.md`. Host evidence only (no QEMU, no
image build); the T23 confirmation is the next self-test package.

## The failing check

`core.logon_motion` (`config/area-selftest.lst`, `apps/areatest/model.c`
`slice_logon`) fails with `reason=logon_frame_slow` on every package since
upd12q: `frame_max_us` 477000 (upd12q), 475000 (upd12r), 470001 (upd12s),
487000 (upd12t) against `AT_LOGON_FRAME_MAX_US` = 20000 us
(`apps/areatest/model.h`).

## Which frame, and what ran inside it

The figure is the largest `frame_max_us` of the boot's `[logon] transition`
records (`model.c`, the `[logon] transition` parser). In every boot read
(boots 73, 76, 77 in `legacy/local/physical/unknown/net/`, boot 81 in
`legacy/local/physical/upd12t/`) exactly one record carries it, and it is
always the same transition, the "Please wait" screen of the automatic logon:

| boot | record |
| --- | --- |
| 73 | `kind=screen from=starting/list to=loading/list frames=13 ms=629 frame_max_us=475000 cost_max_us=5999` |
| 76 | `kind=screen from=starting/list to=loading/list frames=13 ms=628 frame_max_us=470001 cost_max_us=4001` |
| 77 | `kind=screen from=starting/list to=loading/list frames=13 ms=714 frame_max_us=542001 cost_max_us=6000` |
| 81 (upd12t) | `kind=screen from=starting/list to=loading/list frames=13 ms=649 frame_max_us=487000 cost_max_us=7000` |

It is a LOGON_UI frame. `frame_max_us` is the largest interval between two
presented dissolve frames (`apps/logon/ui_main.c` `motion_presented`), and
`cost_max_us` (4-7 ms) is the present's own cost. The frame's work is small.
For ~470 ms the loop did not reach its next present. The measurement is
correct and the limit stays.

The records around the transition show the same order in all four boots
(boot 76, lines 749-761):

```
[logon] authenticated uid=1000; starting session
[logon] session 1 created uid=1000
[security] session 1 w32srv pid=7 ...
[logon-ui] frame mode=loading view=list reason=view wait_ms=79 query_us=61000 ...
[win32] w32srv session ready launch=1 result=0
[registry] checker start ...
[security] session 1 desktop pid=8 ...
[desktop] worker role=input-compositor-shell
[logon] transition kind=screen from=starting/list to=loading/list frames=13 ms=628 frame_max_us=470001 ...
```

The dissolve begins when LOGON_UI sees `loading`. It ends right after the
desktop's `SESSION_LAUNCH` record (`src/kernel/proc/security.c`
`launch_record`, the last step of `session_launch`). Between those two
points:

- LOGON (`apps/logon/coordinator.c`) is single-threaded. `advance()` runs
  `SESSION_CREATE`, then `SESSION_LAUNCH` for W32SRV, then `SESSION_LAUNCH`
  for the desktop, as synchronous syscalls (phases `LGN_CREATE`,
  `LGN_LAUNCH_W32`, `LGN_LAUNCH_DESKTOP`). It answers its links only between
  passes (`lgn_pass`: `lgn_links_receive` before `advance`).
- `SESSION_LAUNCH` for the desktop runs `proc_security_launch_prepare`
  (`src/kernel/proc/spawn.c`). That function snapshots the image under the
  VFS lock (`image_snapshot_open`, `src/kernel/proc/fdtable.c`) and loads it
  (`prepare_image`/`elf_load`, `src/kernel/proc/elf.c`) inside LOGON's
  thread. `/Programs/desktop` is 1,913,828 bytes (`build-manifest.json`).
  The trial's own launch records load at about 7-10 MB/s: netshare
  999,872 bytes in 141 ms, areatest 1,076,932 bytes in 102 ms. That puts
  the image alone at roughly 200-270 ms, before process, role, channel and
  6.3 MB bss set-up.
- On a progress screen LOGON_UI polls LOGON's state every
  `LUI_PROGRESS_QUERY_MS` (50 ms) from its paint loop: `lui_tick` → `query`
  → `lgn_client_call`. That call blocked until LOGON came back from the
  launch. The first `loading` frame already shows the effect: the query that
  brought `loading` waited behind the W32SRV launch (`query_us=34000-61000`).
  The 470-542 ms frame is the next poll, issued during the dissolve while
  LOGON was inside the desktop's `SESSION_LAUNCH`.

Ruled out:

- The 3D probe. It ran concurrently in boots 73, 77 and 81 but not in
  boot 76, and boot 76 has the same 470 ms frame.
- A VFS wait by LOGON_UI. No `[storage] vfs_wait` record names LOGON_UI.
  Waits of 250 ms or more are periodic records (`src/kernel/fs/vfs.c`
  `VFS_WAIT_RECORD_MS`).
- Kernel non-preemption. `elf_load` yields every 64 KiB (`kpreempt_point`)
  and the disk reads block, so other tasks run during the load. Only the
  task that waits for LOGON's answer stops.

## Primary sources and decision

- Microsoft, *Preventing Hangs in Windows Applications*
  (https://learn.microsoft.com/en-us/windows/win32/win7appqual/preventing-hangs-in-windows-applications):
  "The UI thread's primary responsibility is to retrieve and dispatch
  messages. Any other kind of work introduces the risk of hanging the
  windows owned by this thread." It also says not to wait on a kernel object
  for more than a very short time, and to use non-blocking peers
  (`PostMessage`, `SendNotifyMessage`, `SendMessageCallback`) instead of
  `SendMessage` on the UI thread.
- Winlogon/GINA status screen: `WlxDisplayStatusMessage` ("Winlogon calls
  this function when the GINA DLL should display a message") and
  `WlxGetStatusMessage`
  (https://learn.microsoft.com/en-us/windows/win32/api/winwlx/nf-winwlx-wlxdisplaystatusmessage,
  https://learn.microsoft.com/en-us/windows/win32/api/winwlx/nf-winwlx-wlxgetstatusmessage).
  Winlogon pushes the status message to the GINA's UI, and the status screen
  never queries a busy Winlogon.
- Windows 98 Resource Kit, ch. 8 (`build/rskt/wrkc08_3.htm`, "How System
  Policies Work"): "When the user logs on, Windows 98 checks the user's
  configuration information for the location of the policy file". Per-user
  set-up (policies, profile) is part of the logon itself, before the shell
  runs. That slow work is inherent to the logon; it must stay off the logon
  screen's paint path, not be removed.

Decision: the logon screen never waits for LOGON on its paint path. The
measurement and `AT_LOGON_FRAME_MAX_US` stay unchanged. LOGON's synchronous
launch is legitimate session start work, and moving it to a LOGON worker
thread was not chosen: it would add concurrency to the coordinator's whole
state machine. Instead the poll is made asynchronous, like `PostMessage`:

1. `apps/logon/logon_proto.c`: the CSC1 client call is split into
   `lgn_client_send` (connect and queue the request) and
   `lgn_client_receive` (collect the reply, `-EAGAIN` while it has not
   arrived when `wait` is 0). `lgn_client_call` is the two in sequence, so
   every existing caller is unchanged. A send over an unanswered request
   reconnects the link, as a timed-out call already did.
2. `apps/logon/ui.h`, `ui.c`: `lui_host` gains optional `send`/`collect`.
   With them the periodic `LGN_CMD_QUERY` poll is sent once and collected on
   later ticks (`poll_start`, `poll_finish`). The reply goes through the same
   code as before (`state_apply`, split out of `query`). An action's request
   (BEGIN/SUBMIT_AUTH, events, commands) first takes the outstanding poll's
   reply, because the link carries one request at a time. A wake during the
   poll (`next_query=0`) polls again at once.
3. `apps/logon/ui_main.c`: the production host binds `send`/`collect` to the
   LOGON link (`poll_send`, `poll_collect`, with the one reconnect after a
   LOGON restart that `call` already does). Class audit of the same paint
   path: the caret-blink preference (`machine_blink`) was a file read on
   every poll (every 50 ms on a progress screen). It is now re-read on the
   theme poll's 2 s cadence. Both the blink and the theme file reads wait
   while a dissolve or the marquee runs.

Remaining synchronous paint-path call: `list()` (AUTH `LIST`, Welcome only,
retried once a second). It is user-visible only on the Welcome screen, and
ACCOUNT answers it from memory. Recorded as a gap, not changed here.

## Second-largest frame: the boot's first SHOW (open risk)

`frame_max_us` is the maximum over all transitions. In the same boots the
first transition, `kind=show from=console to=starting/list`, is also over
20 ms:

| boot | `frame_max_us` | `cost_max_us` | 3D probe `minimum` phase concurrent |
| --- | --- | --- | --- |
| 73 | 70000 | 11000 | yes (lines 769-790) |
| 76 | 29000 | 4000 | no |
| 77 | 39000 | 12000 | yes (lines 738-751) |
| 81 | 45000 | 33000 | yes (lines 769-790) |

In boot 76 the paint cost 4 ms and the frame 29 ms: ~25 ms outside the
paint. That fits the same blocking state poll, which on STARTING runs every
50 ms while LOGON (P_NORMAL) works through the automatic logon. The fix
removes that wait. In boots 73, 77 and 81 the SHOW overlaps the kernel's 3D
probe (`[3d] probe phase=minimum`, then deferred with `budget_phase`). In
boot 81 the paint itself took 33 ms. The host harness cannot reproduce that
contention. If it persists on the T23, `core.logon_motion` will still report
`logon_frame_slow`, but with a figure in the 39-70 ms range rather than
~480 ms. The cause would then be the probe's timing at logon, not LOGON_UI.
That is a decision for the lead (see the report).

## Host evidence

| test | before (blocking poll) | after |
| --- | --- | --- |
| `logon_motion_test.c` replay: LOGON busy 470 ms from the first poll after the starting→loading dissolve began | `frames=12 ms=653 frame_max_us=486666` (trial: `frames=13 ms=628-649 frame_max_us=470001-487000`) | `frames=13 ms=200 frame_max_us=16667`. The marquee moved in 19 of 19 frames while LOGON was busy, and the UI hid on LOGON's next answer. |
| `logon_service_test.c` `async-poll`: real LOGON + ACCOUNT + kernel host harness, Welcome tile → session start | 1 LOGON pass (the session create/launch) ran inside a LOGON_UI tick | 0. `loading` was seen and the UI followed LOGON to `hidden`. |

Commands and exit codes: `build/codex/logonframe-report.md`.

## Round 2 (2026-11-24): no LOGON request waits on the paint loop

The Codex design-conformance review of round 1
(`build/codex/review-logonframe-1.md`) found two P1 defects. Both are fixed.

### Findings

1. **Backpressure blocked the asynchronous send.** `lgn_client_send`
   retried `-EAGAIN` with `wait(-1,1)` until its 30 s deadline. The kernel
   returns `-EAGAIN` for a request's first fragment while all
   `CIUKI_SECURITY_SERVICE_PENDING_MAX` (8) service exchanges are taken
   (`src/kernel/proc/channel.c`, `service_exchanges`). The state poll and
   the resend after a LOGON restart both used that waiting path.
2. **Automatic follow-ups were synchronous.** After a collected state,
   `state_apply` called `query(LGN_CMD_ACKNOWLEDGE)` for a one-shot notice;
   entering enrollment called `enroll_refresh` (`LGN_OP_ENROLL_SOURCE`);
   `lui_presented` called `query(LGN_CMD_POWER_PRESENTED)` after the
   shutdown screen's present. Each was a blocking `host->call` from the
   paint loop and waited for LOGON.

### Sources

- `PostMessage`
  (https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-postmessagew):
  it "returns without waiting for the thread to process the message"; past
  the queue limit it fails at once ("GetLastError returns
  ERROR_NOT_ENOUGH_QUOTA when the limit is hit"). It never waits for room.
- `SendMessage`
  (https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-sendmessage):
  it "does not return until the window procedure has processed the
  message". *Preventing Hangs in Windows Applications* (above) keeps that
  kind of call off the UI thread.
- Winlogon's status screen (`WlxDisplayStatusMessage`, above) is driven by
  Winlogon and never waits for it. User-initiated SAS actions are the
  synchronous exception: the user waits for their result.

Decision: everything LOGON_UI sends by itself is posted. A post refused for
backpressure is kept and sent again on a later tick. Synchronous callers
(user actions, the desktop, Control Panel, the terminal) keep their waiting
retries.

### Fix

| file | change |
| --- | --- |
| `apps/logon/logon_proto.c`, `.h` | New `lgn_client_post`, which sends without waiting. A first fragment the kernel refuses with `-EAGAIN` returns `-EAGAIN` at once. The link stays and the request id is not used, so nothing is pending. Posts are limited to one fragment (192 bytes, else `-EINVAL`), so a refusal can never leave half a request on the link. `lgn_client_send` and `lgn_client_call` keep their waiting retries. A `CONNECT` refusal is returned unchanged. The kernel's `CONNECT` path does not wait. |
| `apps/logon/ui_main.c` | `poll_send`/`poll_collect` became `async_send`/`async_collect`, for any LOGON operation, both posting. After a LOGON restart (`-ESRCH`/`-EPIPE` on collect) the link is reconnected and the request posted again once. If that resend is refused, collect returns `-EAGAIN` and posts it again on the next collect. Only a waiting collect (`wait` 1, used by an action) resends with waits. |
| `apps/logon/ui.h`, `ui.c` | The view's automatic requests (`LUI_ASYNC_ACK`, `LUI_ASYNC_SOURCE`, `LUI_ASYNC_POWER`) go into a FIFO (`lui.follow`) behind the outstanding request (`lui.query_pending` now holds its kind). One request at a time per link. Follow-ups go before the next poll, in the order they arose. A refused post stays at the head of the queue, and a refused poll stays due. Replies are collected on later ticks into one 800-byte buffer, the largest reply (`ENROLL_SOURCE`). `POWER_PRESENTED` is queued only by `lui_presented` after a successful present. It is checked again when sent (still the presented power state) and recorded when LOGON accepts it, as before (one report per power screen). Entering enrollment shows "Please wait..." (`source_valid` 0) until `ENROLL_SOURCE` answers. A synchronous request (an action) first collects the outstanding reply and runs the queued follow-ups synchronously, in order (`async_drain`). Without the host's `send`/`collect` (test hosts) every follow-up is synchronous, as before. |

### Host evidence (round 2)

`logon_motion_test.c` runs the production LOGON_UI host (`ui_main.c`:
`host`, `call`, `async_send`, `async_collect`, `logon_link`) against a
scripted CSC1 LOGON behind the kernel's admission rule. LOGON takes 400 ms
to answer each request (busy in SESSION_LAUNCH), so a waiting call shows up
as scripted time spent inside a tick. The same test was compiled against the
round-1 sources (`git archive HEAD apps/logon`, build directory deleted
afterwards). Log: `build/codex/logonframe-r2-before-motion.log`.

| scenario | round 1 (HEAD 86faf3ec3) | round 2 |
| --- | --- | --- |
| one-shot notice (`LOCKED`, "A system service restarted") | longest tick 400.0 ms, 1 wait | requests `QUERY,ACK,QUERY`, longest tick 0.0 ms, 0 waits |
| entering enrollment | longest tick 399.3 ms, 1 wait; "Please wait" never shown | `QUERY,SOURCE,QUERY`, 0.0 ms, 0 waits; "Please wait" until the reply |
| shutdown screen presented (one failed present first) | longest tick or present 616.0 ms, 2 waits | `QUERY,QUERY,PRESENTED,QUERY,QUERY`: none after the failed present, exactly one after the successful ones; 0.0 ms, 0 waits |
| all 8 service exchanges taken for 300 ms | 300 refusals retried inside one tick: 300.0 ms, 300 waits | 18 refused posts over 18 ticks, 0.0 ms, 0 waits; the poll went out once the exchanges freed |
| LOGON restarts with the poll out, exchanges taken for 200 ms | 199.7 ms, 200 waits in the resend | 24 refused resends, one reconnect, `QUERY,QUERY`, 0.0 ms, 0 waits |
| synchronous `call` under 20 ms of backpressure | 20 waits, 19.3 ms (succeeds) | 20 waits, 19.2 ms (succeeds: unchanged) |

`logon_service_test.c` `async-backpressure` runs the real LOGON, ACCOUNT and
kernel channel code. With `service_exchanges` held at
`CIUKI_SECURITY_SERVICE_PENDING_MAX`, 20 LOGON_UI ticks posted the state
poll 20 times, the kernel refused all 20 and no tick waited. Once the
exchanges were freed the poll went out and was answered (`WELCOME`). A
synchronous `UI_STATE` call under the same pressure waited until the
exchanges were released after 5 waits, and succeeded.

Commands and exit codes: `build/codex/logonframe-report.md`, round 2
section.

The native-layout class gate (`scripts/native_layout_inventory.py
--check-classes`) flagged the two new `c.command=` lines in `ui.c`. They
joined the existing `reference` group that classes this file's "command"
vocabulary.
