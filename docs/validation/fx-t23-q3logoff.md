# T23 img18: session closure after the Quake III demo installer

## Evidence and decision

The supplied `t23-img18-BOOT.LOG` identifies `Q3ADemo.exe` as pid 17.
Its final folder launches create `files` pids 18, 19 and 20. Immediately
after pid 20 starts at 765.284 s, the desktop reports
`desktop: exit: poll errno=12 nfds=15` (line 6134). Session 1 is then
drained; logon reports `ending reason=0` (crash). The installer's normal
exit record follows the drain, so it does not prove independent successful
completion. The log contains no evidence of an installer-requested logoff.

The syscall implementation reserves one of eight 32 KiB I/O buffers for
every poll, including the entire blocked wait; the descriptor layer also
has only sixteen global poll captures. Neither limit follows the supported
256 native threads. The free-page record near the failure reports 98,382
pages in zone 2 with pressure zero. This is a concurrency limit, not
evidence that the hardware needs a different memory limit.

Decision: give each poll invocation its own descriptor snapshot and capture
on its existing kernel stack. Preserve capture-before-output-pin ordering,
descriptor generations, retained objects, interruption and teardown cleanup.
Poll does not reserve a socket I/O buffer. Retain the security response to
an actual critical-role exit. Retry desktop poll ENOMEM/EAGAIN with a short
sleep, and record resource recovery and critical-role exit status.

## Primary sources checked before implementation

- Microsoft, *Windows 98 Resource Kit*, chapter 28, “Process Scheduling and
  Multitasking”, local read-only [wrkc28_4.htm](/home/peronslayer/Desktop/CiukiOS/build/rskt/wrkc28_4.htm):
  Win32 threads run concurrently; shell folder windows have independent
  execution. The implementation must support concurrent shell waits.
- Microsoft, *Windows 98 Resource Kit*, chapter 22, “Configuring for
  Multiple Users”, local read-only [wrkc22_2.htm](/home/peronslayer/Desktop/CiukiOS/build/rskt/wrkc22_2.htm):
  explicit Log Off affects the whole Windows session. Finishing a folder
  launch is not specified as a session-ending action.
- Microsoft [ExitWindowsEx](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-exitwindowsex):
  session termination is an explicit asynchronous request with application
  notification. Current documentation includes later NT-specific privilege
  rules; those are not used as Windows 98 requirements here.
- Upstream Linux man-pages [poll(2)](https://man7.org/linux/man-pages/man2/poll.2.html):
  kernel allocation failure can produce ENOMEM; portable callers also need
  to handle EAGAIN. Readiness is valid on successful returns. Retry only
  these resource errors, and sleep to avoid spinning. The Open Group poll
  pages were also requested but returned HTTP 403.

No device register or driver behavior changes, so no vendor register
specification is needed for this item. Hardware confirmation remains with
the lead; host checks establish concurrency, cleanup and recovery behavior.

## Host evidence

The 24-poller regression fails against the original code. With the change,
three rounds of concurrent syscall waits, descriptor close/reuse,
interruption, an independent socket receive, and abandoned syscall/owned
captures pass. Pins and socket references return to zero. The full lwIP
harness reaches its final functional PASS. Its final LeakSanitizer scan is
blocked by the sandbox's ptrace restriction; leak detection stays enabled.

The production desktop gate regression passes ENOMEM/EAGAIN/EINTR injection,
three 10 ms sleeps, one resource record and one recovery record, ignoring
invalid failed-call outputs, and continued input/IPC. EINVAL remains fatal.
The existing gate script's sanitizer settings were preserved.

The security harness passes 49,087 checks, including desktop/w32srv ordinary
exit and signal status, a single causal record, and the paired session drain.
Its final leak scan encounters the same sandbox restriction.

The existing target check compiles 64 translation units with production
i686 flags and links them relocatably. FPU/SIMD and the unchanged network
memory budget pass (3,350,528 bytes against 4,194,304). The poll capture is
1,040 bytes on i686; no global poll array remains. Compiler stack-usage
records give `net_socket_call` 2,228 bytes and `net_poll` 1,156 bytes;
both pass the existing 4 KiB frame limit. All poll storage uses already
allocated 32 KiB kernel stacks; no memory limit or scheduling policy changes.

Exact commands, logs, research qualifications and remaining checks are in
`build/codex/fx-t23-q3logoff-report.md` in the implementation worktree.

## Next hardware trial

Complete the Quake III demo installer with its final folder launches, while
other shell clients remain open. Confirm that the original desktop pid and
session stay active and that the installed demo can subsequently launch.
There must be no `desktop: exit: poll errno=12` followed by a session drain.
An actual transient failure now emits `[desktop] poll-resource` once per
episode and `[desktop] poll-recovered` after success. A critical-role exit
that actually closes an active session emits
`[security] critical-role role=desktop|w32srv pid=... session=... status=... raw=... signal=... action=close-session`
before the paired drain. Explicit logoff/shutdown remains subject to its
existing session protocol.
