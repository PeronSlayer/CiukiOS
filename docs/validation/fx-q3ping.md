# fx-q3ping: the Quake III installer's "not responding" gaps

Directive: `docs/directives/fx-q3ping.md`. The evidence was read in place from acc-t23 on
beta-img12 (`d234abfa`), case `acc-quake3`, run `63fa5d2f`
(`/home/peronslayer/Desktop/CiukiOS-wt-beta-img12/build/test-runs/acc-t23/63fa5d2f/`). The
same image's runs `adc3f777` (acc-accounts) and `02cf0247` (acc-desktop-cd) show the same
pattern in CD Player.

## 1. What the installer thread was waiting in

### Evidence

- 525 `[win32] activity` records for pid 10, tid 23 (`Q3ADemo.exe`). In 319 of them the
  longest call is `IPCReceive:2147483648:64:<ms>`. That is the native call
  `CIUKI_SYS_CHANNEL_RECV` (64) with `edx=0`: a blocking channel receive.
- The durations are quantized:

  | Duration bucket | Count |
  | --- | ---: |
  | 500–549 ms | 268 |
  | 250–299 ms | 12 |
  | under 250 ms | 37 |
  | 2,980 ms (start-up compat RPC) | 1 |

- Between the receives the thread does almost nothing. A typical window is `user_ms=0
  kernel_ms=1 blocked_ms=1290 longest=IPCReceive…:517`. The CPU is 66 % idle
  (`[cpu] window_ms=1999 idle_pm=664`), and `resched_lat_max_ms=0`. So the reply itself
  arrives about 515 ms after the request; no CPU contention delays it.
- CD Player (our own `apps/desktop/cdplayer.c`) shows the same chain: a 7 s stall between
  creating its `STATIC` and its `LISTBOX`, also `IPCReceive…:515`.

### Which code receives

USER's message waits (`GetMessage`, `WaitMessage`, `MsgWaitForMultipleObjects[Ex]`, the
`DialogBox`, menu and scroll modal loops) all end in `MsgWaitForMultipleObjectsEx`
(`sdk/win32/user32/messages.c`). That is the `W32_WAIT` call (op 257, named `Wait`), not
`IPCReceive`. USER reads the desktop channel only with `DONTWAIT` (`apps/libdeskui/v3.c`).
The blocking receives of a Win32 process are its synchronous service RPCs:

- `ntdll/server.c`: w32srv;
- `ntdll/registry_broker.h`: the SYSTEM registry service;
- `advapi32/rpc.c`: ACCOUNTS;
- `services/ciuki.c`: the start-up compat query.

w32srv logs `[w32srv] slow-rpc` above 250 ms, and logged none for pid 10 after start-up.

### Where 250 and 515 ms come from

1. Every registry round trip of a Win32 program goes through the broker:
   - `apps/registry/broker.c` `rb_exchange` calls `current()` first;
   - for a `RB_WIN32_COMMIT`, `win32_dispatch` calls `current()` again after the dispatch.
2. `current()` is `inspect` (`apps/registry/kernel_adapter.c`). For a non-SYSTEM caller it
   calls `rb_account_current` (`apps/registry/accounts.c`), which makes two ACCOUNTS
   lookups (LOOKUP 1 and PROFILE 8).
3. `rb_account_current` opened a new ACCOUNTS link for each check and closed it after.
4. The ACCOUNTS service (`apps/accounts/server.c` `acct_server_step`) takes new links with
   `SERVICE_ACCEPT` only at the start of a step. Then it waits 250 ms (`IDLE_WAIT_MS`,
   `apps/accounts/main.c`) on the links it has already accepted. When it holds no link, the
   wait is `nanosleep(250 ms)` (`acct_sys_wait_readable` with `count==0`).
   - A new connection is in no descriptor set, so nothing wakes the service for it.
   - Calls arrive back to back, each just after the previous link closed. So each one
     waits almost the whole 250 ms.
5. The cost per round trip is therefore:
   - BEGIN, PART, READ: one check, about 250 ms;
   - COMMIT: two checks, about 500 ms plus about 15 ms of work, which is the 515–523 ms.

   A `RegQueryValueEx` therefore costs about 0.8 s, and VISE makes several in a row.
6. While the thread is inside these RPCs it calls no `PeekMessage`. After 5 s the desktop's
   PING (`apps/desktop/client.c`, 5 s rule) marks the window not responding. When the
   chain ends, the next `PeekMessage` answers the PING (`state=0 cause=pong`).

Conclusion: the thread was not in a message wait. Nothing kept a PING from waking a message
wait. The defect is a ~250 ms service-accept latency, charged up to twice to every registry
round trip of every non-SYSTEM caller.

### Windows 98 behaviour (sources)

- Hung-window rule. A window is not responding when its thread "is not waiting for input,
  is not in startup processing, and has not called PeekMessage within the internal timeout
  period of 5 seconds" ([IsHungAppWindow](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-ishungappwindow)).
  `SendMessageTimeout` with `SMTO_ABORTIFHUNG` uses the same five-second rule for a thread
  that has not called `GetMessage` or a similar function
  ([SendMessageTimeout](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-sendmessagetimeouta)).
  A thread blocked in a long synchronous call is therefore correctly reported. The defect
  is that the call is long.
- Wake bits. `MsgWaitForMultipleObjects` returns `WAIT_OBJECT_0 + nCount` when new input
  of a `dwWakeMask` (`QS_*`) type arrives, and also for system events that need the
  thread's action ([MsgWaitForMultipleObjects](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-msgwaitformultipleobjects),
  [GetQueueStatus](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-getqueuestatus)).
  CiukiOS models the desktop PING as such an event:
  - the kernel ends a message wait on desktop-channel input (`W32_WAIT_SERVICES`,
    `w32_service_ready`);
  - USER routes a packet for a window of another thread to that thread's queue with a
    `QS_POSTMESSAGE` mark (`event_dispatch`, `sdk/win32/user32/desktop.c`).

  The new host test below confirms each path.
- Registry cost. On Windows 9x the registry is a VMM service. Wine's VMM VxD lists
  `RegOpenKey` (0x0011), `RegQueryValueEx` (0x001A) and the others as `VxDCall` services
  ([wine dlls/vmm.vxd/vmm.c](https://goma.googlesource.com/wine/+/master/dlls/vmm.vxd/vmm.c)).
  A registry call is an in-kernel lookup there, not a service round trip measured in
  hundreds of milliseconds. CiukiOS keeps its SYSTEM registry broker and its per-request
  account check (sec-k06, user-security contract). Only their transport must not add an
  idle timer.

## 2. Fix

`apps/registry/accounts.c`:

- `rb_account_current` keeps one ACCOUNTS link for the life of the registry service.
- The ACCOUNTS service accepted that link once. It now polls the link, so a request on it
  wakes the service at once, and an identity check costs two short round trips instead of
  ~250 ms.
- Both lookups still run on every check, so the security semantics are unchanged: the
  account's state, generation, groups and profile are read live each time.
- If the link was dropped while idle (an ACCOUNTS restart or a kernel revocation), the
  transport has closed it. The lookups are reads, so they are retried once on a new link.
  A service status keeps the link. A reply that frames but does not decode closes it.
- `rb_account_close` closes the link at an orderly stop (`main.c`).

Precedents for long-lived service links: ntdll keeps its REGISTRY link (`registry_fd`), and
the desktop keeps its broker link. ACCOUNTS keeps an accepted link while its peer lives
(`acct_kernel_adapter_link_live`). The kernel's service-channel deadline applies only
inside an exchange (`channel_security_timeout`), so an idle link is not revoked.

### Class audit: callers that pay a server's accept timer

| Caller | Link | Cost before | After |
| --- | --- | --- | --- |
| registry → ACCOUNTS (every registry round trip of a non-SYSTEM caller: Win32 programs, desktop, control panels) | new per check | 250 ms per check; 250/515 ms per round trip | persistent: ms |
| Win32 → REGISTRY (`ntdll/registry_broker.h`) | persistent per process | ≤20 ms once (registry polls every 20 ms) | unchanged |
| Win32 → w32srv (`ntdll/server.c`) | persistent | none: the W32 service wait sees pending links (`channel_service_pending`) | unchanged |
| Win32 → desktop (USER) | persistent, `DONTWAIT` | none | unchanged |
| advapi32 `GetUserName`/`LookupAccountSid` → ACCOUNTS (`advapi32/rpc.c`) | new per call, by design | ≤250 ms per call | **unchanged**, see below |
| libc `getpwuid`/`__ciuki_account_rpc`, Control Panel, LOGON → ACCOUNTS | new per call | ≤250 ms per call | **unchanged** |

The remaining fresh-link ACCOUNTS callers are occasional, not per registry operation. They
are left as they are for a reason:

- Giving every Win32 process its own permanent link would occupy one of ACCOUNTS'
  32 accepted-link slots per process (`ACCT_KERNEL_LINKS`).
- The class-level remedy is a kernel readiness for pending service links that a native
  server's `poll` can observe. Today only the W32 service wait has one. That is a
  contract change to `poll` for every security-service server. Done carelessly it would
  spin a server that does not accept at once. It needs the lead's decision and is not done
  here.

The registry's own 20 ms accept poll costs about 8 % of the single TCG CPU at idle
(`[cpu] top=… registry#33:83k`). That is the same mechanism and is recorded for the same
decision.

## 3. Diagnostics

- **Kernel.** `[win32] activity` names the process at the other end of the window's
  longest call when that call is a channel receive or send:

  ```
  … longest=IPCReceive:2147483648:64:515 peer=<pid>:<name>
  ```

  `[win32] syscall-slow` carries `peer=<pid>`, which is 0 for a non-channel call. The
  peer is the subject PID of the other end of the descriptor, read at the call's start
  (`channel_peer_pid`, `proc/channel.c`, diagnostic only). `scripts/test/acceptance.py`
  reports such a call as `IPCReceive@registry` in a gap's `longest_calls`.
- **Registry.** `[registry] slow-request op=… ms=… account_calls=… account_ms=…
  account_connects=… endpoint=… error=…` is written to the console at most once a second,
  when one request holds the service for 100 ms or more. It shows directly whether the
  ACCOUNTS checks are the cost.

A message wait is the `Wait` call (op 257). Its wake on desktop input is covered by the
USER test below. If the next run still shows PING gaps while the longest call is `Wait`,
that names the message-wait path. If it shows `IPCReceive@<service>`, it names the service.

## 4. Tests

- `tests/host/security/runtime_protocol_test.c` (`test_runtime_protocol.py`). This is the
  regression test. It runs the production registry broker, the production `accounts.c`
  and the production ACCOUNTS decoder.
  - It counts the ACCOUNTS links the registry opens across the desktop matrix: 304 to
    309 identity checks.
  - New code: one link (`connects=1 lookups=608–618`). After a dropped link, exactly one
    reconnect, and the request still succeeds.
  - Old `accounts.c`: `connects=309`, and the assertion fails.
- `tests/host/win32/user32/idle_test.inc` `test_ping_waits` (`test_user32.py`). Production
  USER and the kernel queue model, with a deterministic clock. A PING arriving during each
  kind of wait is answered at the tick it arrives:
  - `GetMessage`;
  - `MsgWaitForMultipleObjectsEx` with a 500 ms timeout (the timeout is kept);
  - a `PeekMessage`+`Sleep(10)` loop;
  - a modal `DialogBox` loop;
  - a window of a second thread, answered by its owner on entering its wait, while the
    first thread never answers for it.

  This passes on the old code too, which shows that the message-wait paths were not the
  defect.
- `tests/host/win32/syscall_latency_test.c` and `native_syscall_latency_test.c`
  (`test_kernel_latency.py`): the `peer=` attribution and its reset.
- `tests/host/test_acceptance.py`
  `ResponsivenessAttributionTests.test_blocked_split_names_the_ipc_peer`.

## 5. Not established here (needs QEMU)

- The acc-quake3 installer check after the fix. The figures to read are in the report
  (`build/codex/fx-q3ping-report.md`).
- The `game-never-not-responding` gap (pid 15, 820,057–825,726 ms) is CPU time, not
  blocked time, so this registry cause cannot explain it. It is the software-present cost
  that `fx-swpresent` addresses; this directive does not change it.
