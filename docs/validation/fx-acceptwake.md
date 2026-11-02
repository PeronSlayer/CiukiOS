# fx-acceptwake: a native service's poll wakes on a pending connection

Directive: `docs/directives/fx-acceptwake.md`. Branch `wt/fx-acceptwake`, from
`wt/fx-q3ping` (`e77bb9946`). The evidence is in `docs/validation/fx-q3ping.md`.

## 1. The defect class

A native service learns of a new link through call 101 `SERVICE_ACCEPT`, or
through `W32_SVC_ACCEPT` in the Win32 service namespace. Before this change,
nothing a native `poll()` could observe became ready when a connection
arrived:

- The pending server end sits in the server's fd table under a number the
  server does not know until ACCEPT returns it.
- `CONNECT` woke only the W32 service wait (`w32_changed_wake`). It never
  woke poll waiters (`net_fd_changed`), and no descriptor reported the
  backlog.

Every server that polls its links therefore accepted only at its next pass,
after an idle timer:

| Service | Loop before | Cost to a fresh-link caller |
| --- | --- | --- |
| ACCOUNTS (AUTH 1, ACCOUNTS 2) | `poll(links, 250 ms)`, or `nanosleep(250)` with no link | up to 250 ms per call |
| REGISTRY (4) | `rb_server_step(&server, 20)`: a 20 ms accept poll | up to 20 ms per new link; 50 wakeups/s at idle (about 8 % of TCG CPU, `registry#33:83k`) |
| LOGON (5) | `poll(links, ≤250 ms)` | up to 250 ms (UI, ACCOUNT, desktop SESSION_LOCK links) |
| Desktop (W32 namespace, Win32 USER links) | `poll(...)` of its own descriptors; accepts in `desk_w32_poll` once per turn | up to the idle turn (one second in the shell) per new Win32 program |
| W32SRV (6 and W32 service 2) | `W32_SVC_WAIT`, which tests `channel_service_pending` and unaccepted links | none |
| OWNER (3, PID 1) | `proc_notify` on a complete request | none |

The callers that paid ACCOUNTS' 250 ms were the fresh-link clients that
fx-q3ping left as they were:

- advapi32 `GetUserName` and `LookupAccountSid` (`w32r_accounts`): 1 call;
- libc `getpwuid`/`getpwnam` (`__ciuki_account_rpc`): 2 calls, LOOKUP and PROFILE;
- the Control Panel accounts page (`cpa_execute` read): 1 LIST call;
- LOGON's AUTH/ACCOUNTS clients.

The audit also found no other link-accepting native service:

- The print spooler is a doorbell on a wait word (`apps/printers/spool.c`).
- Audio and network are kernel services.
- Network sockets already follow the rule: the lwIP port reports `POLLIN` on
  a listening socket while its accept mailbox is not empty (`readiness`,
  `src/kernel/net/lwip/sockets.c`).

## 2. Sources

- POSIX `accept()`, APPLICATION USAGE: "When a connection is available,
  select() indicates that the file descriptor for the socket is ready for
  reading." With `O_NONBLOCK` and an empty queue it fails with
  `[EAGAIN]`/`[EWOULDBLOCK]`.
  <https://pubs.opengroup.org/onlinepubs/9799919799/functions/accept.html>
- POSIX `pselect()`/`select()`: a descriptor "shall be considered ready for
  reading when a call to an input function with O_NONBLOCK clear would not
  block". For a listening socket, "it shall be marked as readable if an
  incoming connection request has been received".
  <https://pubs.opengroup.org/onlinepubs/9799919799/functions/pselect.html>
- POSIX `poll()`:
  - `POLLIN`: "The file descriptor is ready for reading data other than
    high-priority data."
  - A timeout of -1 makes the call "block indefinitely until at least one
    descriptor meets the specified criteria".
  - A negative `fd` is ignored, with `revents` set to 0.

  <https://pubs.opengroup.org/onlinepubs/9799919799/functions/poll.html>
- Upstream implementations of the same rule:
  - Linux `inet_csk_listen_poll()` (`include/net/inet_connection_sock.h`)
    returns `EPOLLIN | EPOLLRDNORM` while the accept queue is not empty;
  - the CiukiOS lwIP port's `readiness()` reports `POLLIN` on a listening
    socket while its `acceptmbox` holds a connection.

  <https://github.com/torvalds/linux/blob/master/include/net/inet_connection_sock.h>

These are not Windows 9x VMM or NT NTVDM questions. The f2 native API is a
POSIX subset (`docs/design/posix-subset.md`), so its `poll` must follow
POSIX for listening endpoints.

## 3. Decisions

1. **A listening descriptor.**
   - Call 101 operation 15, `CIUKI_SECURITY_SERVICE_LISTEN`. It takes the
     same link record as ACCEPT and only the registered server may call it
     (`security_service_server(service, session) == caller`).
   - It installs a `DESKTOP_LISTEN` description. That description is
     noninheritable and close-on-exec, and it is never an attachment
     (`surface_attachment` takes surfaces only).
   - It returns `endpoint_fd`, `service`, `server_role`, `session_id` and
     `service_generation`.
   - The Win32 namespace gets the same descriptor through `W32_SVC_LISTEN`
     (10), for the registered native desktop/w32srv.
2. **Readiness equals ACCEPT.**
   - `channel_listen_poll_events` reports `POLLIN` exactly when ACCEPT would
     return a link to the polling process. It uses the same role check and
     the same pending predicate as ACCEPT:
     - call 101: `channel_service_pending`;
     - W32: `link_acceptable` and `accept_authorized`, now shared with
       `W32_SVC_ACCEPT`.
   - The descriptor never reports `POLLHUP`/`POLLERR`.
   - A server that accepts when poll says so therefore cannot spin.
   - The description names a service and carries no authority: the role is
     re-checked on every poll.
3. **The wake.**
   - Every published link (call-101 CONNECT, W32 connect) calls
     `channel_service_offered()`, which runs `w32_changed_wake()` and
     `net_fd_changed(0,0)`.
   - This is the same pair that `channel_send` runs after a delivered
     message, with the same rules: thread context of the connecting process,
     no lock held, no allocation, no IRQ path.
   - `net_fd_changed` ends `cu_wait_change` for every poller. Each poller
     re-evaluates its own set and sleeps again if nothing it watches became
     ready, so no `poll` returns spuriously.
4. **Services.**
   - Each service puts its listening descriptors in its wait set while a link
     slot is free.
   - With every slot in use the descriptor stays out, so a link that cannot
     be accepted yet never makes the loop spin. A closing link frees a slot
     and wakes the loop through `POLLHUP`.
   - The connection that ends a wait is accepted in that pass, before the
     next wait:
     - ACCOUNTS accepts right after the wait, then serves;
     - REGISTRY and LOGON accept at the head of the next step, before
       serving, with no wait in between.
   - Idle timeouts remain only for each service's own timers:

     | Service | Idle wait after the change |
     | --- | --- |
     | ACCOUNTS | `ACCT_SERVER_WAIT_FOREVER` (poll -1), bounded by the next open attempt while closed and by a work retry (`retry_after_ms`, or 250 ms for queued work refused without one) |
     | REGISTRY | `rb_server_wait_ms`: the earliest stream deadline (5 s), lazy hive or directory commit (`commit_deadline`: the deadlines `rb_tick`/`wr_tick` advance, 2000 ms dirty, hives skipped when `session_only`; after a failed tick not before +2000 ms), and the quarantine retry (1 s, until done); otherwise poll -1. The 20 ms loop is gone. |
     | LOGON | keeps its 250 ms bound and its phase timers. Its state machine (unavailable screen, list/auth retries, power retries) is driven by them. New links no longer depend on them. |
     | Desktop | adds the W32 listener to its main poll set. It is left out while an autoplay launch is in flight, because `desk_w32_poll` does not accept then. |

   - If LISTEN is refused (for example ENFILE), each service falls back to
     its old accept poll and retries LISTEN on later passes:
     - ACCOUNTS: 250 ms;
     - REGISTRY: `RB_ACCEPT_RETRY_MS` 20 ms;
     - LOGON: 250 ms.
5. **Only the registry's own timers bound its wait.** `wr_deadline` (w32srv)
   also names the session-end (`struct wr_end`) and power deadlines, which
   the registry's `rb_tick` never advances: a past one would make every
   wait 0, a zero-time loop. The registry's broker refuses those operations
   (`win32_dispatch` admits ops up to `W32R_FLUSH` and `W32R_COMPAT`), so
   they cannot occur today; `commit_deadline` (`apps/registry/server.c`)
   takes only the directory and hive deadlines so that a later change of the
   filter cannot turn the wait into a spin. Added in the resumed session
   after the UPS stop, with a regression check.
6. **Compatibility with fx-acc12** (`d29884bca`, one whole request per link
   per pass). The serve loops are not touched. A link with a further queued
   request stays readable, so the next wait returns at once.

## 4. Host measurements

These are deterministic models on the real kernel channels:

- **Harnesses.** The kernel host harness runs the production loops:
  - `apps/accounts/server.c` and `kernel_adapter.c` in
    `tests/host/security/adapter_test.c`;
  - `apps/registry/server.c` and `kernel_adapter.c` in
    `registry_adapter_test.c`.
- **Wait model.** `acct_sys_wait_readable` is a poll model:
  - readiness comes from the kernel's `channel_poll_events` and
    `channel_listen_poll_events`;
  - time passes only inside waits;
  - a client arrives at a chosen tick inside the wait, connecting and
    sending one request.
- **What a call costs.** The cost is the time from arrival to the reply
  being sent.
- **Before.** Same harness and kernel, with the old serving loop
  (`git show e77bb9946:` of the service's `server.[ch]` and
  `kernel_adapter.[ch]`) and the old main loop's idle argument (250 or 20).

| Measure | Before | After |
| --- | --- | --- |
| ACCOUNTS fresh-link call, 10 arrivals at +1…+249 ms | mean 158.5 ms, max 249 ms (uniform arrival: mean 125 ms) | 0 ms, max 0 ms |
| `GetUserName` (1 call) | ≤249 ms, ~125 ms mean | 0 ms |
| `getpwuid` (2 calls) | ≤498 ms, ~250 ms mean (317 ms on the fixed offsets) | 0 ms |
| Control Panel accounts read (1 LIST) | ≤249 ms | 0 ms |
| ACCOUNTS idle wakeups | 239 in 60 s (3.98/s) | 0 in 60 s |
| REGISTRY fresh-link call, 10 arrivals at +1…+19 ms | mean 10.7 ms, max 19 ms | 0 ms |
| REGISTRY idle wakeups | 2999 in 60 s (49.98/s) | 0 in 60 s |

Each "after" row is asserted by the tests. On the old loops the same
assertions fail (adapter_test.c:741 and registry_adapter_test.c:258).

## 5. Tests

| Test | What it checks |
| --- | --- |
| H01 `credentials_test.c` `test_service_listen` | Only the registered server may listen; record validation and op 16 refusal. `POLLIN` exactly while ACCEPT returns a link, in each case: idle, pending, accepted, two pending, client gone before ACCEPT, the other service's listener, another process polling the description. CONNECT wakes pollers (`net_fd_changed` counted). Noninheritable with CLOEXEC cleared, dup, no leak. |
| `control_display_wait_test.c` (production `net_poll`, `cu_wait_change`, kwait, scheduler) | A listener sits in every native poll case and stays silent. A pending connection wakes the blocked poll at once (`POLLIN`, one wait turn), including the three registration races. Another service's connection wakes no reader: `poll` returns 0 at its original deadline after two wait turns. Mutation check: without `net_fd_changed` in `channel_service_offered`, the poll never returns (the fixture's 70 s guard fails). |
| `kernel_objects_test.inc` (W32 namespace) | `W32_SVC_LISTEN` only for the registered native server (Win32 client 5, wrong service 5, nonzero pid 87). `POLLIN` exactly while `W32_SVC_ACCEPT` returns a link. |
| `adapter_test.c`, `registry_adapter_test.c` | The measurements above, asserting zero latency and zero idle wakeups. |
| `registry_adapter_test.c` `check_wait_bounds` | The registry wait bound: a dirty hive bounds it to its 2000 ms deadline, a failed tick's retry time is honoured, a `session_only` hive and a past session-end deadline do not bound it. Mutation check: with the old `wr_deadline` bound the test fails at the session-end case (`registry_adapter_test.c:281`). |
| `policy_census.py`, `abi_layout_test.c` | Call 101 range and count are 15; the LISTEN mapping; the ABI constants. |

## 6. Not changed

- **The libc client's receive loop.** `__ciuki_account_rpc`
  (`sdk/libciuki/account_link.c`) waits for its reply with DONTWAIT receives
  and 1 ms sleeps (5 s bound). That is a client polling loop, not an accept
  loop, and it adds at most 1 ms. With the server now answering at once it
  rarely iterates.
- **LOGON's 250 ms phase timer.** Its state machine is driven by it. Removing
  it needs an explicit deadline per state, which is a separate change.
