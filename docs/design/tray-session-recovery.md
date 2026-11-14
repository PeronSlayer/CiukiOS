# Tray and session recovery

The native desktop transport keeps v3 framing and adds negotiated minor 1
(`DESK_V3_SESSION_MINOR`). Older clients retain their empty close messages.
Minor 1 adds a connection-level shell-ready event, reason-bearing close
requests, and the existing v2 query/answer/end-session semantics on v3.
Hidden windows participate. Clients register a session handler explicitly;
an unregistered client agrees by default and receives a reason-bearing close.
Cancellation sends END_SESSION(FALSE); cleanup belongs to END_SESSION(TRUE).

Desktop death invalidates window tuples. Reattachment uses the kernel's
same-session desktop role, never a PID supplied by an application.
W32_SVC_RECONNECT waits on service publication (timeout in milliseconds),
then returns a private channel. The native SDK wrapper is
`ciuki_desktop_connect(timeout_ms)` in `ciuki/channel.h` (POSIX errno).
Native clients close the old channel, connect,
send HELLO, and recreate their windows and tray registrations on SHELL_READY.
No timer-based shell discovery is required. USER32 receives a kernel wake
when the replacement desktop registers, recreates its top-level windows with
their existing surfaces, then posts RegisterWindowMessage("TaskbarCreated")
to every top-level window, including hidden windows. Applications re-add
their notification icons; USER32 does not replay stale notification data.
SURFACE_REOPEN recovers a descriptor from the caller's complete, writable
surface mapping, preserving pointers retained by GDI DCs.
Every END_SESSION echoes that window's own query serial, including when
several native/v2 windows participate; using the last participant's serial
caused earlier toolkit windows to discard their end notification.
Query serials remain monotonic across cancellation, so a delayed answer
cannot agree to a later shutdown. USER32 keeps the TaskbarCreated atom
already registered by the app, so notification
does not depend on the replacement broker being ready for another RPC.

Sources and decisions:

- [Microsoft, Taskbar Creation Notification](https://learn.microsoft.com/en-us/windows/win32/shell/taskbar#taskbar-creation-notification):
  after shell creation, applications re-add icons using the registered
  TaskbarCreated message. This is the IE4/Windows 98 shell model.
- [Microsoft, WM_QUERYENDSESSION](https://learn.microsoft.com/en-us/windows/win32/shutdown/wm-queryendsession):
  a veto cancels the sequence; LOGOFF is a bit flag; zero means shutdown or
  restart. Preserve the existing desktop's save-prompt and veto policy.
- [Microsoft, WM_ENDSESSION](https://learn.microsoft.com/en-us/windows/win32/shutdown/wm-endsession):
  FALSE leaves the application running; TRUE performs orderly cleanup.
  Keep caption close distinct from a committed session end.

Repository comparison: v3 clients were skipped in desk_session_begin,
v3 close requests had no payload, and USER32 latched disconnected forever.
The existing kernel service registry already authenticates by session and
role; extend it rather than introducing PID-based discovery.
