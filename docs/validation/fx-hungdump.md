# fx-hungdump — hung-task detector and task-state dump

Directive: `docs/directives/fx-hungdump.md`. Code: `src/kernel/include/ciuki/hungtask.h`,
`src/kernel/core/hungtask_model.c` (pure decisions and record formats),
`src/kernel/core/hungtask.c` (kernel task, scans, dumps), wait annotations in
`core/sync.c`, `core/task.c`, `proc/waitword.c`, `proc/clock.c`, `proc/channel.c`,
progress hooks in `proc/grants.c` and `proc/display_batch.c`, Alt+SysRq in
`drivers/i8042.c`, call 99 op `CIUKI_RECOVERY_TASK_DUMP` (17) in
`proc/syscalls_recovery.c` and `abi.h`, `ciuki_task_dump()` in the SDK
(`sdk/libciuki/recovery.c`, `ciuki/recovery.h`), `ciuki-ps --wait|--blocked`
in the remote shell (`apps/sshd/shell`). Host test: `tests/host/hungtask_test.c`
(in `scripts/test/host_kernel_tests.sh`).

## 1. The acc-desktop-cd failure of 2026-11-23 (run c799af04)

Evidence: `CiukiOS-wt-beta-img53L/build/test-runs/acc-t23/c799af04` (image
6c026c17, build 03d38f770). The step `b1-win32-window` started at host second
166.56 and failed at 226.57 (a 60 s host-time timeout). QEMU ran with
`-icount shift=1,sleep=on` on a host with load average 9.8.

The guest clock under icount advances with executed instructions, not host
time, while the CPU is busy (`[cpu] idle_pm=22`: 2.2 % idle). Two matched
lines give the rate: `first-stats ... window_tick_ms=43838` at host 133.77 s and
`[win32] start pid=12 ... tick_ms=59349` at host 166.66 s: 15.5 guest seconds in
32.9 host seconds, a ratio of 0.47. At that rate the 60 host seconds of the step
are about 28 guest seconds, guest time 59.3 s + 28.3 s = 87.6 s; the last serial
line is stamped 88.743 s (`[storage] barrier ... end_ms=88743`). The guest was
therefore writing records until the moment of the screenshot. There was no
freeze and no idle gap of minutes.

The desktop clock in `screen-11-fail.ppm` reads 22:21. The kernel's wall clock is
the RTC read at boot plus PIT ticks (`proc/clock.c file_clock_start`); the RTC
was read about 22:19:33 (host 35 s after the 22:18:57 start); 22:19:33 + 88 s =
22:21:01. The clock showed the guest's correct time; it advances at the guest's
rate.

Why CD Player was slow: it needed 29.4 guest seconds from `[win32] start` to its
sixth child control (the passing rerun 7661e057 on the same image needed 21.7
guest seconds to the first child and passed at 39.6 host seconds with load 7.9;
image aa926f0b at load 1.9 took 18.9 host seconds). In the same window the
desktop's `links` worker (desktop#42, the Start menu scan, `start-scan ...
ms=46738`) used 632 per mille of the CPU, 607 of it in the kernel
(`[cpu] top=desktop#42:632k607s19,...,CDPLAYER#71:57k50s1`), and CD Player's own
DLL loading read 414 KB in 1484 ms (`[win32] read ... ms=1484`). The failure is
a host-time timeout on a slow guest, not a deadlock.

What the new records would have shown in that run: no `[hungtask] blocked` and
no `desktop-stall` (no dependent wait reached 10 s; the desktop kept presenting).
The dump the acceptance runner can request at the timeout (section 8) would have
shown CD Player running or ready (`state=R`) with a recent `sys_age_ms`, which
separates a slow guest from a frozen one in one record.

## 2. Synchronous waits on the CreateWindow/ShowWindow path

| Step | Waiting party | Waited-for | Mechanism | Timeout | Source |
| --- | --- | --- | --- | --- | --- |
| Child `CreateWindowExA` | program thread (USER lock, FastPebLock) | w32srv | W32R_WINDOW_ALLOC, then the deferred W32R_WINDOW_SET of `u32_sync_end`; `CHANNEL_SEND` then blocking `CHANNEL_RECV` (`pump == NULL`: flags 0) | none (kernel `kwait_wait_until(..., UINT64_MAX)`) | `sdk/win32/user32/runtime.c` u32_directory_utf8; `sdk/win32/ntdll/server.c` progress; `src/kernel/proc/channel.c` channel_recv |
| Child creation, desktop | program | desktop | none: `u32_create_wire` only for top-level windows; `DESK_DAMAGE` is send-only | — | `sdk/win32/user32/windows.c` |
| Top-level create / ShowWindow | program | desktop | `u32_wire`: DONTWAIT send, pump and 1 ms sleeps | 2000 ms, then error 1460 | `sdk/win32/user32/desktop.c` |
| `DESK_V3_ACTIVATE` | program | desktop | as above | none while the window is valid and the desktop connected | `sdk/win32/user32/desktop.c` |
| w32srv request loop | w32srv | its clients | DONTWAIT receive; replies DONTWAIT (a failed reply drops the client) | never blocks on a client | `apps/w32srv/main.c` |
| w32srv window operations | w32srv | kernel VFS/disk | open/read/write in `wr_tick`, lazy checkpoint | none (kernel I/O) | `apps/w32srv/posix_io.c`, `directory.c` |
| Desktop to w32srv | desktop thread or worker | w32srv | `desk_w32_exchange`: DONTWAIT + poll under `rpc_lock` | 500 ms per packet | `apps/desktop/win32_native.c` |
| Desktop to clients | desktop | — | every send DONTWAIT; main `poll()` with a deadline | — | `apps/desktop/client.c`, `desktop.c` |
| Second program thread | thread B | USER lock / FastPebLock | spin + 1 ms sleeps | none (one `server-transport-lock-wait` warning at 1000 spins) | `sdk/win32/ntdll/server.c` transport_lock |

Wait-for graph: program → w32srv (unbounded); w32srv → kernel VFS/disk only
(never the program, the desktop or another client); desktop → w32srv (500 ms per
packet); program → desktop (2 s; ACTIVATE unbounded). No cycle crosses
processes. Possible freezes: (a) inside one program, thread A holding the USER
lock while its RPC needs FastPebLock and thread B holding FastPebLock while it
needs USER (no timeout; a warning after about a second — none in the log);
(b) program → w32srv → a VFS lock or drive reservation held by a third task (the
desktop or a storage task) that is itself stuck: the program waits forever with
no record because w32srv logs `slow-rpc` only after a request completes.
Tonight's merges (`git diff 20ac51135..1c77a6b97`: fx-wormsplay retired-handle
ring and hidden-dialog check, fx-xf5 hive file handover, fx-mail opcode 133,
fx-mmfm mixer lines) add no synchronous wait on this path; fx-wormsplay removes
W32R_WINDOW_GET round trips for retired handles.

Both possible freezes are named by the new records: (a) by the desktop stall
(input waiting, no frame) and the program's threads in the dump (`kind=word` or
`sleep` waits with the transport lock's call site); (b) by `[hungtask] blocked`
on the program (channel receive with a request, holder w32srv) and on w32srv
(holder: the drive or lock owner), with the holder chain.

## 3. Design

**Classification (Linux D/S).** Linux reports only TASK_UNINTERRUPTIBLE tasks
(not KILLABLE or IDLE: `check_hung_uninterruptible_tasks`). CiukiOS has one
blocked state, so the wait decides: a DEPENDENT wait (`D`) is one another known
party must end — a kwait owner (mutex holder, channel request handler, producer
request: `task.waiting_on`), a reservation, cache, I/O or channel dependency
(`task.depends_on`, `sync.h ksync_depend`), a channel receive while this side has
a request outstanding (the rule `channel_receive_owners` uses to give the queue
an owner), a channel send waiting for queue space. Sleeps, futex words, poll or
receive without a request, declared Win32 waits and idle workers are IDLE (`S`):
shown by the dumps, never reported.

**Episodes.** Linux `check_hung_task`: a task whose context-switch count has not
moved since the last scan for `timeout`. Here the start is the scheduler's own
block time (`task.blocked_since`), moved forward only when a later scan sees the
dispatch count change. CiukiOS also waits by polling (VFS reservations, the
registry transport: 1 ms sleeps that keep the `ksync_depend` edge); no
context-switch rule sees those, so a task that keeps the same dependency edge
(holder and object) across scans is in one episode from the edge's first sight.
One report per episode (Linux: per task while `hung_task_warnings` lasts); the
end of a reported episode is recorded (`unblocked`), which tells a slow wait from
a deadlock.

**Thresholds.** 10 s for the desktop, w32srv, logon and storage tasks (names
`desktop*`, `w32srv*`, `logon*`, `storage-*`, `registry*`, `accounts*`), 120 s for the others (Linux
`DEFAULT_HUNG_TASK_TIMEOUT`). Scan every 2 s.
The service additions and acceptance timeout collection are documented in
`fx-cxaccrun.md`.

**Holder chain.** Linux v6.16 `debug_show_blocker` prints the likely owner of
the mutex a hung task waits for and that owner's state. The report here follows
`waiting_on->owner` / `depends_on` up to four links (`chain=a#1>b#2`, `(cycle)`
when it closes) and prints each holder's task and wait records.

**Desktop liveness.** From the kernel side: the reader of the merged input queue
(`task_input_reader`) identifies the session's desktop (the logon UI before the
session). Progress is a frame (`grant_present`, or a display batch admitted on
the display grant) or an input read. A stall is no progress for 10 s while the
oldest unread input event or the oldest unread message on the reader process's
channel endpoints has waited 10 s (a message that just arrived on an idle
desktop is no stall). This also catches a desktop thread deadlocked on a futex,
an idle wait to the kernel.

**Dump.** Every task except the idle task, oldest first (Linux
`show_state_filter`), or only the dependent ones (`BLOCKED`, Linux `w`): a task
record, a wait record for blocked tasks (and for polling waiters), and the
request record when the task waits on a channel or is dependent. Up to four
kernel return addresses per blocked task from the EBP chain of its saved
context, inside its own kernel stack (the walk of `core/hangdiag.c`); resolve
them with `build/f0/VMM.map`.

**User side (optional item).** The kernel keeps the first 32 bytes of the last
request message each task sent on a channel (never a reply or a notification).
The request record decodes a W32R packet (`sdk/win32/include/w32/server.h`
`struct w32r_packet`, BEGIN carrying `struct w32r_request`) as
`w32r=begin:op=N:id=N:total=N` and any other protocol by its first four bytes
only (`head=XXXXXXXX`: a desktop packet's version and opcode), so no payload
text reaches the logs.

**Cost.** Nothing in the PIT interrupt. Blocking stores three words (kind, call
site, object) and dispatch clears one; a channel send copies 32 bytes; frame and
input hooks store a tick. The scan walks the task list every 2 s with each task
copied under IRQ-off; records are written after the walk.

**Outputs and limits.** Every record is a `klog` record: serial line, boot log
(and the network log it feeds), black box. At most 8 blocked/desktop-stall
reports per 60 s (the rest counted, `[hungtask] suppressed`); a report's
automatic full dump at most once a minute and four times per boot; SysRq and
remote dumps logged at most every 5 s (the remote caller still gets the text).

**Keyboard.** `drivers/tty/sysrq.c` (v6.12): Alt pressed (KEY_LEFTALT /
KEY_RIGHTALT, repeats ignored), KEY_SYSRQ pressed with Alt held enters SysRq
mode, releasing Alt leaves it, a key press in the mode is the command (`t`
show-task-states, `w` show-blocked-tasks). A PS/2 keyboard in scan code set 2
sends 0x84 for Print Screen while Alt is held; Linux `atkbd.c` looks raw 0x84 up
at `keycode[0x104]` = 99 = KEY_SYSRQ; QEMU 9.2 `hw/input/ps2.c` sends `F0 11 11
84` for Q_KEY_CODE_PRINT with left Alt in set 2 (0x54 in set 1). The driver's
set-2 table stopped at 0x83, so Alt+Print Screen was dropped as an unknown byte;
it now decodes to set-1 0x54, which the desktop already maps to VK_SNAPSHOT
(`apps/desktop/input_vk.h`). A USB keyboard's KEY_SYSRQ arrives as Print Screen
0x137 and counts as SysRq while Alt is held. Deviation from Linux: the SysRq key
and Alt still reach the desktop (Alt+Print Screen keeps its meaning; Linux
withholds them and re-injects Alt+SysRq when no command followed); only the
command key's press, repeats and release are withheld, so the focused program
never sees Alt+T. The filter runs in `key_emit` just before the secure
attention check (sec-k07), which keeps its place directly before the enqueue
(`tests/host/security/test_secure_gate.py` census) and still sees Ctrl, Alt
and Del.

## 4. Records

```
[hungtask] armed scan_ms=2000 critical_ms=10000 default_ms=120000 desktop_ms=10000 sysrq=alt+sysrq+t/w
[hungtask] blocked task=NAME#ID pid= tid= for_ms= threshold_ms= chain=NAME#ID>NAME#ID|none report=N
[hungtask] unblocked task=NAME#ID after_ms=
[hungtask] desktop-stall pid= reader=NAME#ID frame_age_ms= read_age_ms= input_pending= input_wait_ms= backlog= backlog_wait_ms= episode=
[hungtask] desktop-recovered after_ms= episode=
[hungtask] suppressed reports= lost= dumps_refused= busy=
[hungtask] sysrq key=t|w action=show-task-states|show-blocked-tasks
[hungtask] dump refused reason=rate|busy
[hungtask] dump reason=hung|desktop|sysrq-t|sysrq-w|remote-t|remote-w seq= tasks= blocked= dependent= now_ms= hung= stalls=
[hungtask] task NAME#ID pid= tid= state=R|D|S|Z|X prio=CLASS/BASE/EFFECTIVE cpu_ms=USER/KERNEL runs= [current=1] [sys=NR:OP sys_age_ms= in_sys=0|1]
[hungtask] wait NAME#ID for_ms= kind=none|other|kwait|mutex|sleep|word[/channel-recv[+request]|/channel-send] site=HEX object=HEX [peer=PID] [holder=NAME#ID/owner|drive|cache|io|channel] [depend_ms=] deadline_ms=N|none [w32=KIND[/declared]] [stack=HEX,HEX,HEX,HEX]
[hungtask] request NAME#ID peer=PID age_ms= len= w32r=begin:op=N:id=N:total=N | w32r=KIND:id=N:offset=N | head=HEX
[hungtask] dump-end seq= lines= truncated=
```

`read_age_ms=-1`/`frame_age_ms=-1`: never. `site` is the caller of the wait
primitive (`kwait_wait_until`, `kmutex_lock`, `task_sleep_ms`) or, for an
unannotated block, of `schedule()`; for futex words `object` is the user address
and `site` 0. `sys=NR:OP` is the last system call and its EBX operation;
`in_sys=1` while it runs. `w32=` is `task.w32_wait_kind` (names in
`proc/win32/syscall.c w32_wait_name`). Every record is at most 240 bytes.

Example (host test, a frozen session at 12 s):

```
[hungtask] blocked task=desktop#40 pid=7 tid=6 for_ms=10500 threshold_ms=10000 chain=w32srv#39>storage-io#13 report=1
[hungtask] task desktop#40 pid=7 tid=6 state=D prio=2/9/9 cpu_ms=0/0 runs=0
[hungtask] wait desktop#40 for_ms=10500 kind=kwait site=c0553333 object=00000000 holder=w32srv#39/channel depend_ms=10500 deadline_ms=none
[hungtask] task w32srv#39 pid=6 tid=5 state=D prio=2/7/7 cpu_ms=0/0 runs=0 sys=64:3 sys_age_ms=11010 in_sys=1
[hungtask] wait w32srv#39 for_ms=11000 kind=mutex site=c0442222 object=09930ee0 holder=storage-io#13/owner deadline_ms=none stack=c0101010,c0202020,c0303030
[hungtask] task CDPLAYER.EXE#71 pid=12 tid=36 state=D prio=2/7/7 cpu_ms=0/0 runs=0
[hungtask] wait CDPLAYER.EXE#71 for_ms=10000 kind=kwait/channel-recv+request site=c0664444 object=09931840 peer=6 holder=w32srv#39/owner deadline_ms=none w32=6
[hungtask] request CDPLAYER.EXE#71 peer=6 age_ms=10010 len=256 w32r=begin:op=12:id=77:total=29
```

## 5. Triggering a dump

QEMU (QMP; QEMU 9.2 `qapi/ui.json`: `send-key` presses the keys together,
`sysrq` is transparently changed to `print`):

```json
{"execute": "send-key", "arguments": {"keys": [
  {"type": "qcode", "data": "alt"}, {"type": "qcode", "data": "print"},
  {"type": "qcode", "data": "t"}]}}
```

Use `"w"` for the blocked tasks only. The dump appears on the serial line
between `[hungtask] dump reason=sysrq-t` and `[hungtask] dump-end`.

Trial machine: Alt+Print Screen+T on the PS/2 keyboard (or a USB keyboard); over
SSH as an administrator, `ciuki-ps --wait` (every task) or `ciuki-ps --blocked`;
both print the dump in the session and write it to the boot log and the network
log (one logged dump every 5 s).

## 6. Sources

- Linux v6.12 `kernel/hung_task.c` (read 2026-11-24 at
  https://github.com/torvalds/linux/blob/v6.12/kernel/hung_task.c?plain=1):
  `check_hung_task`, the report strings, the state filter
  `(state & TASK_UNINTERRUPTIBLE) && !(state & TASK_WAKEKILL) && !(state & TASK_NOLOAD)`,
  `sysctl_hung_task_warnings = 10`, check interval 0 = the timeout.
- Linux v6.16 `kernel/hung_task.c` `debug_show_blocker` ("is blocked on a mutex
  likely owned by task %s:%d"): https://raw.githubusercontent.com/torvalds/linux/v6.16/kernel/hung_task.c
- Linux v6.12 `drivers/tty/sysrq.c` (`sysrq_handle_keypress`, `t`/`w` ops,
  `sysrq_reinject_alt_sysrq`): https://raw.githubusercontent.com/torvalds/linux/v6.12/drivers/tty/sysrq.c
- Linux v6.12 `drivers/input/keyboard/atkbd.c` (`atkbd_set2_keycode`, row at
  0x100 `0, 0, 0, 65, 99`, `atkbd_compat_scancode`):
  https://github.com/torvalds/linux/blob/v6.12/drivers/input/keyboard/atkbd.c?plain=1;
  `include/uapi/linux/input-event-codes.h` (KEY_SYSRQ 99, KEY_T 20, KEY_LEFTALT 56).
- QEMU 9.2 `hw/input/ps2.c` (Print with Alt) and `qapi/ui.json` (`send-key`):
  https://raw.githubusercontent.com/qemu/qemu/v9.2.0/hw/input/ps2.c,
  https://raw.githubusercontent.com/qemu/qemu/v9.2.0/qapi/ui.json
- Not re-read this time (the raw host refused): Linux `lib/Kconfig.debug`
  `DEFAULT_HUNG_TASK_TIMEOUT` (default 120) and `kernel/sched/core.c`
  `sched_show_task` / `show_state_filter`.

## 7. Call-99 policy census (fx-cxpolicy17, 2026-11-24)

Rechecked the primary [Linux v6.12 SysRq implementation](https://raw.githubusercontent.com/torvalds/linux/v6.12/drivers/tty/sysrq.c):
`t` lists task states and `w` filters dependent blocked tasks. These diagnostic
semantics do not define CiukiOS syscall authorization. Microsoft's
[access-token documentation](https://learn.microsoft.com/en-us/windows/win32/secauthz/access-tokens)
identifies user/group membership and session identity as execution context;
the actual CiukiOS rule comes from `recovery_syscall_subject` and
`security_storage_admin`, consistent with the credential model in
`docs/design/user-security-contract.md` sections 1.1 and 7.2.

Operation 17 requires a live process and subject. A distinct retained subject
is accepted only from a SYSTEM worker. For an exactly sized dump record,
authorization requires Administrators group membership or SYSTEM uid 0 with
session id 0; otherwise the handler returns EPERM before copying the record.
Malformed sizes return EINVAL first. The census records this existing rule;
the device-authority fixture covers Standard/Guest refusal, administrator and
sessionless SYSTEM admission (ENOSYS when the detector is not linked), and
interactive uid-0 refusal. Operation 18 is the next
unused call-99 selector and replaces the stale unknown-selector probe of 17.
