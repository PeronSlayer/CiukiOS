# Interactive Win32 consoles (fx-w32console)

Research checked 2026-10-29. This note specifies the implementation boundary;
qualification results belong in `build/codex/fx-w32console-report.md`.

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
Input/output bytes use OEM CP437; Unicode cell APIs retain UTF-16 code units.
The UI uses the existing mono renderer, scaled to 12, 16 or 20 pixel cells.

The private RPC selector is 0x1d0 (0x1c0 is the existing session-profile
operation). Requests run on the established serialized, authenticated channel.
Empty input returns a pending result internally; the client waits outside the
RPC lock. Control delivery uses a private process thread (20 ms polling);
the desktop checks console lifetime/revisions at 100 ms intervals. Enumeration carries the screen revision; unchanged
screens need no snapshot or desktop heap allocation. Small desktop RPC requests
and empty replies stay on the stack. This is a bounded first implementation over
existing transport, rather than a new kernel event/privilege interface.

CreateProcess temporarily suspends inheriting PE children until w32srv records
their attachment, then resumes children not requested suspended by the caller.
This closes the ordinary parent-exits-before-child-starts race. A child that
never connects is reaped from the kernel process snapshot. Native ELF children
keep their existing launch path. GUI children can claim inherited attachments;
an unparented CUI image allocates its console even when standard I/O is
explicitly redirected. Private AttachConsole(0) claims the boot reservation;
application attachment to an existing PID or ATTACH_PARENT_PROCESS uses the
normal public API. The console has no persisted user text or temporary log file.

Full DOS VM / native Terminal I/O redirection into these screen objects is not
added: a Win32 command interpreter shares its console through CreateProcess;
CiukiDOS remains on its existing VM text path. Multiple active screen buffers,
console-object handle duplication/waits and non-CP437 code-page selection are
outside this first screen-buffer implementation. These limits must not be
reported as complete Windows console API compatibility.

Microsoft's [ExitThread contract](https://learn.microsoft.com/en-us/windows/win32/api/processthreadsapi/nf-processthreadsapi-exitthread)
terminates a process when its last thread terminates. A private control polling
thread must not keep a console program alive after its application threads have
exited. The client therefore checks its process's existing Toolhelp thread count
at 500 ms intervals; when only the control thread remains it calls ExitProcess.
ExitThread records the application's last exit code for that cleanup. This uses
existing process snapshot/handle APIs, with no new kernel authority or ABI.

The [HandlerRoutine contract](https://learn.microsoft.com/en-us/windows/console/handlerroutine)
requires termination after a CTRL_CLOSE handler returns TRUE; this differs from
handled Ctrl+C/Break, which permit continued execution. Close dispatch follows
that distinction. A handler that never returns still needs external process
termination; this first client does not implement the documented close timeout.
