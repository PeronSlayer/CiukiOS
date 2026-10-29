# Interactive Win32 consoles (fx-w32console)

Research checked 2026-10-29. This note specifies the implementation boundary;
qualification results belong in `build/codex/fx-w32console-report.md`.

Round 2 follows the lead decisions in `docs/directives/fx-w32console-r2.md`.
Console waits are event driven: the private control thread uses the existing
authenticated W32SRV notification latch and an infinite W32 wait, also retaining
one live application thread object to observe its exit. It rescans live threads
only after that object signals. Blocking readers enroll private event objects
before their first read RPC; the control thread signals every enrolled reader
on input/state change. This avoids consuming a GUI thread's session latch.
The desktop enrolls a notification channel through its authenticated service
connection and includes its read end in the ordinary desktop poll set. Screen,
membership and input-capacity changes signal it; unchanged consoles do no RPC.
PE preparation already calls `w32_services_attach` before process publication,
so channel hangup covers reserved children that never execute their startup.
No periodic membership snapshot or private cleanup timer is needed.
The existing service cleanup also latches a W32SRV disconnect on each surviving
Win32 client thread, before waking waits. Otherwise a session-only control wait
would observe neither the removed link nor a latch after a server crash, and
could leave readers asleep. This extends existing hangup delivery, without a
new operation, record or authority; native clients continue to observe channel
HUP. The client then wakes its readers, whose RPC returns the transport error.

This choice follows Microsoft's blocking/readiness contract for
[ReadConsoleInput](https://learn.microsoft.com/en-us/windows/console/readconsoleinput)
and the separation of asynchronous requests and waits in Wine's upstream
[conhost](https://github.com/wine-mirror/wine/blob/master/programs/conhost/conhost.c)
and [kernelbase console](https://github.com/wine-mirror/wine/blob/master/dlls/kernelbase/console.c).
It reuses CiukiOS's fx-w32idle transport; no kernel interface is added.

The CiukiDOS VM window to Win32 console bridge (the Windows 98
CONAGENT/WINOA386 role) is deferred until after the 1.0.0 beta by the lead.
Desktop, Run, shortcut and Win32-parent launches remain in scope.

## Sources and decision

Microsoft's [AllocConsole](https://learn.microsoft.com/en-us/windows/console/allocconsole)
and [GetStdHandle](https://learn.microsoft.com/en-us/windows/console/getstdhandle)
contracts require one attachment per process, inherited consoles, distinct input
and output objects, and preservation of explicitly redirected standard handles.
[ReadConsoleInput](https://learn.microsoft.com/en-us/windows/console/readconsoleinput)
consumes records; Peek does not. [WriteConsoleOutput](https://learn.microsoft.com/en-us/windows/console/writeconsoleoutput)
clips rectangular cell copies without moving the cursor.
[SetConsoleMode](https://learn.microsoft.com/en-us/windows/console/setconsolemode)
separates input and output modes. [SetConsoleCtrlHandler](https://learn.microsoft.com/en-us/windows/console/setconsolectrlhandler)
uses reverse registration order and a default termination handler.
[GetConsoleScreenBufferInfo](https://learn.microsoft.com/en-us/windows/console/getconsolescreenbufferinfo)
reports buffer coordinates and an inclusive window rectangle.
[FreeConsole](https://learn.microsoft.com/en-us/windows/console/freeconsole)
also succeeds for a process that is already detached;
[AttachConsole](https://learn.microsoft.com/en-us/windows/console/attachconsole)
rejects a second attachment. AttachConsole is an explicit later-API extension
required by this directive, rather than a claim that Windows 98 exported it.

Windows 9x used CONAGENT and the WinOldAp window path. Microsoft's original
[KB Q126031](https://www.betaarchive.com/wiki/index.php?title=Microsoft_KB_Archive%2F126031)
(archived Microsoft text) documents console properties inherited from CONAGENT
or _DEFAULT.PIF on 95/98/ME; original
[KB Q175154](https://www.betaarchive.com/wiki/index.php/Microsoft_KB_Archive/175154)
identifies WINOA386.MOD as the DOS window dependency. Microsoft's Raymond Chen
[explained CONAGENT's DOS/Win32 interoperability role](https://groups.google.com/g/comp.os.ms-windows.programmer.win32/c/QlhuYfj-l18)
in his January 1996 reply. Win32 application code remains native; the existence
of a DOS VM in the console presentation path does not imply NT NTVDM semantics.
Microsoft's [console architecture history](https://devblogs.microsoft.com/commandline/windows-command-line-inside-the-windows-console/)
describes NT's earlier CSRSS host and the later conhost/ConDrv split; that is a
different implementation lineage. The local Windows 98 Resource Kit text
(`build/rskt/wrkc23_4.htm`) describes WSH desktop/command-console use, but does
not specify CONAGENT's internal protocol.

Wine's upstream [conhost core](https://github.com/wine-mirror/wine/blob/master/programs/conhost/conhost.c),
[window](https://github.com/wine-mirror/wine/blob/master/programs/conhost/window.c),
[kernel32 console](https://github.com/wine-mirror/wine/blob/master/dlls/kernel32/console.c)
and [kernelbase console](https://github.com/wine-mirror/wine/blob/master/dlls/kernelbase/console.c)
separate shared screen/input state from client API conversion and rendering.
Their LGPL-2.1-or-later notices were inspected. This implementation is original
CiukiOS code; no Wine source is copied or vendored.

Choose a session-local console service in the existing w32srv, presented by
native desktop-owned internal windows using the established text renderer.
This preserves the Win32 API's observable sharing and lifetime without creating
a DOS VM for native PE code. DOS VM state and its window protocol stay separate.
A console has an 80x25 viewport by default, a larger bounded cell buffer,
independent input/output modes, a bounded input record queue, and per-process
control event delivery. Console IDs are service-local capabilities: every
client operation checks the authenticated channel PID's attachment. Only the
attested desktop can enumerate, snapshot, inject input or alter presentation.
AttachConsole targets must already be attached to this same server/session.
The existing kernel channel peer-credential check prevents cross-session RPC.
No new kernel gate or panic path is needed.

## Privileged operation census

| Operation | Authority and refusal | Evidence |
| --- | --- | --- |
| Console enumerate/snapshot | Authenticated `compat_writer_pid` only; error 5 otherwise | console host tests |
| Keyboard/paste/control injection | Same desktop identity, existing session credential channel | console host tests |
| Console presentation properties | Same desktop identity; bounded rows/font choices | console host tests |
| Allocate/attach/detach/read/write/modes | Calling authenticated PID's own attachment; error 6/5 for foreign attachment | console host tests |
| Desktop notification-channel enrollment | Authenticated channel PID must equal the attested desktop; exactly one transferred FD, checked magic/version; all rejected FDs closed | server-loop host replay |
| Child console reservation | Existing attached parent, kernel-attested parent PID relation | console host tests |

Full screen remains outside this directive: Alt+Enter displays a windowed
notice. Buffer/font properties affect this console only. All queues and cell
allocations are bounded; resource exhaustion returns an error.

## Bounds and transport

The initial buffer is 80 by 300 cells with an 80 by 25 viewport. Resize accepts
80..160 columns and 25..2000 rows, with at most 16 consoles per service and
64 process attachments per console. The desktop's existing program-window
quota still applies. Input holds 512 records; cooked lines hold 1022 data
characters plus CR/LF. Paste is queued in batches and stops when the service
reports backpressure; copied text uses the shared Unicode clipboard.
At most 64 simultaneous blocking reads enroll private events. Registrations
live in process storage, never on a reader's potentially discarded stack;
the existing ExitThread/TerminateThread cleanup paths release their events.
Input/output bytes use OEM CP437; Unicode cell APIs retain UTF-16 code units.
The UI uses the existing mono renderer, scaled to 12, 16 or 20 pixel cells.

The private RPC selector is 0x1d0 (0x1c0 is the existing session-profile
operation). Requests run on the established serialized, authenticated channel.
Empty input returns a pending result internally; the client enrolls an event
before the read RPC and waits outside the RPC lock. A private control thread
blocks indefinitely on its own W32SRV latch plus a retained application thread
object. Input/control, mode, flush and handle changes signal the worker, which
wakes every enrolled reader. Enrollment before the read and latched event
signals cover arrival before RPC, during RPC and before entering the wait.
A reader never consumes its GUI thread's end-session/power latch.

The desktop transfers one channel descriptor through its authenticated W32SRV
link. Only the attested desktop PID may enroll it; malformed or unauthorized
transfers are closed. Notifications use nonblocking channel sends: a full queue
already has readiness, so bursts coalesce without dropping the fact of a change.
The desktop adds this channel to its ordinary poll set, drains notifications,
and enumerates only after a change or a local presentation action. Revisions
avoid unchanged snapshots. Paste retries follow input-capacity notifications;
there is no console timer. Synchronous desktop RPC fragments also wait on poll
readiness, with their existing finite transaction deadline.

CreateProcess temporarily suspends inheriting PE children until w32srv records
their attachment, then resumes children not requested suspended by the caller.
This closes the ordinary parent-exits-before-child-starts race. PE preparation creates service links before publication (`personality.c` calls
`w32_services_attach`), so even a suspended child that never starts produces a
channel hangup at exit. The server removes membership on that event. Native ELF children
keep their existing launch path. GUI children can claim inherited attachments;
an unparented CUI image allocates its console even when standard I/O is
explicitly redirected. Private AttachConsole(0) claims the boot reservation;
application attachment to an existing PID or ATTACH_PARENT_PROCESS uses the
normal public API. The console has no persisted user text or temporary log file.

The CiukiDOS VM / native Terminal bridge is deferred until after the 1.0.0 beta
(lead decision, fx-w32console-r2). A Win32 command interpreter shares its console
through CreateProcess; CiukiDOS remains on its existing VM text path. This is an
explicit W32-6 gap from the Windows 98 CONAGENT/WINOA386 integration. Multiple
active screen buffers, console-object handle duplication/waits and non-CP437
code-page selection remain outside the first screen-buffer implementation.

Microsoft's [ExitThread contract](https://learn.microsoft.com/en-us/windows/win32/api/processthreadsapi/nf-processthreadsapi-exitthread)
terminates a process when its last application thread terminates. The private
control worker retains one application thread object and observes its exit in
the same infinite wait as its W32SRV latch. On that event it rescans the thread
snapshot and retains another live application thread, or exits the process if
none remain. A thread that exits before its handle can be opened causes a fresh
snapshot (it may have created another thread). Kernel-signalled thread objects
also cover TerminateThread. ExitThread records the last application exit code.
There is no periodic process/thread snapshot and no new kernel interface.
After a service wake, one nonblocking thread-object check prevents continuous
input readiness from hiding a simultaneous application-thread exit. This runs
only in response to an event, matching USER's internal-wake fairness rule.
The Microsoft [wait contract](https://learn.microsoft.com/en-us/windows/win32/api/synchapi/nf-synchapi-waitforsingleobject)
permits an infinite wait on a retained thread handle with SYNCHRONIZE access;
[TerminateThread](https://learn.microsoft.com/en-us/windows/win32/api/processthreadsapi/nf-processthreadsapi-terminatethread)
signals that object even though the victim runs no cleanup. Reader enrollment
therefore lives in process storage, with caller-side termination cleanup.

The [HandlerRoutine contract](https://learn.microsoft.com/en-us/windows/console/handlerroutine)
requires termination after a CTRL_CLOSE handler returns TRUE; this differs from
handled Ctrl+C/Break, which permit continued execution. Close dispatch follows
that distinction. A handler that never returns still needs external process
termination; this first client does not implement the documented close timeout.
