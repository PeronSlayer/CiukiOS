# fx-ota-rt: SSH sessions and the shared trial.cfg after the img34 run

- **Directive:** the lead's runtime directive of 2026-11-09 13:45 (two defects
  of the img34 QEMU end-to-end test); design `docs/design/ciukios-update.md`
  6.1, 11-12 (new 12.6).
- **Worktree:** `wt/fx-ota-rt` (from `wt/beta-img34`).
- **Status:** host-tested; the QEMU end-to-end evidence is the lead's.

## Defect 1: no SSH session (`[sshd] Early exit: signal() error`)

### Evidence

img34 serial log (`build/test-runs/fxota-e2e/serial-first.log` of the img34
worktree): the listener (pid 6) logged `Generated host key` and `Not
backgrounding`; every per-connection re-exec (`sshd -i -2 3 -R -F`) logged
`[sshd] Early exit: signal() error`; after the third child exited the
listener logged the same line and the supervisor restarted it.

### Failing call and errno

`sigaction(SIGCHLD, ...)` with `errno = EINVAL`, in two places of Dropbear's
`src/svr-main.c`: `commonsetup()` (the re-exec'd children) and
`sigchld_handler()` (the listener, re-arming from inside the handler). The
`signal()` calls cannot fail: the libc's `signal()` builds a zeroed record,
the signals are supported and the handlers lie in the image.

Root cause: `sdk/libciuki/signals.c` `sigaction()` copied the caller's whole
`struct sigaction` (`copy=*a`) and only replaced `sa_restorer`. The structure
mirrors the kernel record `struct ciuki_sigaction`, whose last word
`reserved` must be 0 (`src/kernel/proc/syscalls_signal.c:17`,
`if (action.reserved || ...) return -EINVAL`). POSIX.1-2017 requires only
`sa_handler`/`sa_sigaction`, `sa_mask` and `sa_flags`; Dropbear sets exactly
those on a stack variable. The disassembly of the img34 `sshd`
(`db_svr-main.o`) shows it: `commonsetup` keeps `sa_chld` at `ebp-0x1c` and
writes handler, flags and mask, never `ebp-0x8` (`reserved`);
`sigchld_handler` never writes `ebp-0xc`. Whether the call failed depended on
the stack bytes left there: zero in the listener's first `commonsetup`,
non-zero in the children and, on the third delivery, in the handler frame.

`SA_NOCLDSTOP` was not the cause: the SDK did not define it and the port
defined it as 0 (`apps/sshd/port/ciuki_port.h`).

### The defect class

Every POSIX structure the libc forwards to a kernel record that has a word
POSIX does not define:

| Call | Record word | Who refused it | Dropbear path |
| --- | --- | --- | --- |
| `sigaction`, `signal` | `ciuki_sigaction.reserved` | kernel `proc_sigaction` | `commonsetup`, `sigchld_handler`, `svr_chansessinitialise`, `sesssigchild_handler` |
| `select` | `ciuki_timeval.reserved` (`struct timeval`) | libc `select()` itself | `session_loop` (`Error in select`), `ident_readln`, `dbutil` |
| `nanosleep` | `ciuki_timespec.reserved` | kernel `file_sleep_deadline` | `svr-auth.c` failure delay (silently no delay) |
| `pthread_cond_timedwait` | `ciuki_timespec.reserved` | libpthread `cond_wait` | none (other programs) |
| `setsockopt(SO_RCVTIMEO/SO_SNDTIMEO)` | `ciuki_socket_timeval.zero` | kernel `lwip/sockets.c` option | none |
| `bind`, `connect`, `sendto` | `sin_zero` | kernel `address_check` | none (getaddrinfo zeroes it) |

The session children would have hit the `select` row next: Dropbear's
`session_loop` sets `tv_sec`/`tv_usec` of a stack `struct timeval`.

### Fix

- The libc builds each kernel record from the POSIX members only and writes 0
  into the words it owns (`signals.c` field by field, `socket.c` select
  without the padding check, a cleaned `SO_*TIMEO` record and `sin_zero`
  cleared on a copy, `time.c` nanosleep, `libpthread/pthread.c` timed wait).
  The caller's object is never modified. Kernel contracts are unchanged
  (`docs/design/execution-abi.md`: sigaction flags 0 or `SA_SIGINFO`;
  reserved words 0).
- `SA_NOCLDSTOP` (POSIX base flag) is defined in the SDK's `<sys/signal.h>`
  as 1 (Linux's value). CiukiOS has no stop/continue job control, so SIGCHLD
  is generated only for terminated children, which is what the flag asks; the
  libc accepts it for any signal, reports it back in the old action, and does
  not send it to the kernel.
- The Dropbear port needed no code change for this (CiukiOS deviated, not
  the port). `ciuki_port.h` keeps its fallback for an SDK without the flag.
- Port patch hunks: every `dropbear_exit` after a failed system call on the
  port's path names the call and the errno (`signal(SIGINT)`, ...,
  `sigaction(SIGCHLD) in handler`, `Error in select`, `Signal pipe failed`,
  `Listening socket error: select`, nonblocking `F_GETFL/F_SETFL fd`,
  random device, host key, `putenv`), upstream text kept for other hosts.
- `sdk/tests/libc_host.c` (native libc model) now stores the kernel wire
  record and applies the kernel's rule.

### Other runtime risks reviewed

| Path | Finding |
| --- | --- |
| fork/re-exec | `ciuki_spawn` with fd map (socket 0/1, pre-auth pipe 3); fresh actions in the child; parent closes its pipe end as upstream. OK |
| pipes | `pipe()` is a channel; `F_GETFL/F_SETFL O_NONBLOCK` supported (`pipe_test.c`). OK |
| pty | pipe pair; the fake master handle (1000+) never reaches `select` (the fork branch that sets `ses.maxfd` from it is unreachable). OK |
| setsid | port stub returns the pid. OK |
| waitpid WNOHANG | kernel `proc_waitpid` supports `-1` and `WNOHANG`; children's `ppid` is the spawner. OK |
| select/poll on sockets | `except` must be NULL (Dropbear passes NULL); timeval padding fixed above |
| getpeername/getsockname | call 86 both ways; used by `ciuki_guard.c`. OK |
| time | `clock_gettime(CLOCK_MONOTONIC/REALTIME)`. OK |
| entropy | `getrandom` over `getentropy` (EAGAIN until seeded, then 256-byte chunks); `write_urandom` failure ignored upstream. OK |
| host key locking | Dropbear takes no file lock; the key is created crash-safely at service start. OK |
| `kill()` | `sessionsignal` (an SSH "signal" request) gets EPERM: the shell is in a new group with the account credential (`proc_signal_kill` requires the same group and credential). Not fatal: the request fails. Recorded as a follow-up |
| `ciuki-update trial on/off` | rewrote the file without `ssh=1`, so a remote `trial on` disabled SSH at the next boot; fixed (the line is carried over) |

## Defect 2: `[update] trial.cfg invalid error=-22; defaults`

`update_trial_parse` (`src/kernel/fs/update_manifest.c`) refused every key it
did not own; `scripts/ciuki_ssh_setup.py` writes `ssh=1` first, so the whole
file was discarded. The file is shared by design (6.1): the parser now
accepts the SSH lane's documented key `ssh` (`0`/`1`), only that one; the
SSH parser `system_ssh_parse` already skipped the update keys (now covered by
a test). `update_fallback_boots` is limited to `BOOTSTAT_UPDATE_LIMIT_MAX`
(7), as documented, instead of 9. `ciuki_ssh_setup.py --trial-cfg` refuses
keys outside 6.1, and `ciuki-update trial on|off` carries the `ssh` line over.

## Regressions (fail on the old code)

- `tests/host/sshd/signal_runtime_test.c` + `signal_kernel_shim.c`
  (`test_sshd.py` `SignalRuntime`): the real `signals.c`, `socket.c`,
  `time.c` against the real `syscalls_signal.c`, -m32 static: Dropbear's
  `commonsetup()` in the listener and in a re-exec'd child with fresh actions,
  the re-arm from inside `sigchld_handler` (three deliveries, errno kept),
  old-action round trip with `SA_NOCLDSTOP`, unknown flag/SIGKILL still
  EINVAL, select/nanosleep/SO_RCVTIMEO/bind with the non-POSIX words filled
  with 0xA5. On the old libc: 17 failures, `sigaction(SIGCHLD) errno 22`,
  `re-arm in handler: errno 22`.
- `tests/host/update/update_test.c` `test_trial`: the exact file of the lead's
  run (`ssh=1`, `trial=1`, `fatal_restart_seconds=60`,
  `boot_watchdog_seconds=300`, `update_confirm=desktop`), `ssh=0`, refused
  `ssh` values, the `trial on` output with `ssh=1`, limit 7/8.
- `tests/host/sshd/port_test.c`: `system_ssh_parse` on the same bytes and on
  an update-only file.
- `test_sshd.py`: the script's output equals those C literals; unknown
  `--trial-cfg` keys refused; the patch's errno hunks.

## Sources

- POSIX.1-2017 `sigaction()`: <https://pubs.opengroup.org/onlinepubs/9699919799/functions/sigaction.html>
  ("include at least the following members"; SA_NOCLDSTOP; EINVAL only for an
  invalid signal or an uncatchable one)
- POSIX.1-2017 `<signal.h>`: <https://pubs.opengroup.org/onlinepubs/9699919799/basedefs/signal.h.html>
- POSIX.1-2017 `<netinet/in.h>` (sockaddr_in members; sin_zero removed by
  bwg2001-004): <https://pubs.opengroup.org/onlinepubs/9699919799/basedefs/netinet_in.h.html>
- POSIX.1-2017 `<sys/time.h>` (timeval: tv_sec, tv_usec) and `<time.h>`
  (timespec: tv_sec, tv_nsec):
  <https://pubs.opengroup.org/onlinepubs/9699919799/basedefs/sys_time.h.html>,
  <https://pubs.opengroup.org/onlinepubs/9699919799/basedefs/time.h.html>
- Linux `include/uapi/asm-generic/signal-defs.h` (`SA_NOCLDSTOP 0x00000001`):
  <https://github.com/torvalds/linux/blob/master/include/uapi/asm-generic/signal-defs.h>
- Dropbear 2026.94 `src/svr-main.c` (`commonsetup`, `sigchld_handler`),
  `src/common-session.c` (`session_loop`), `src/svr-chansession.c`,
  `src/svr-auth.c` (pinned archive `config/dropbear.json`).
