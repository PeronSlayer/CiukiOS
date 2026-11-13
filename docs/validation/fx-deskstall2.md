# Desktop frame debt and mailbox preemption

Research checked on 2026-11-13 (local clock checked before this entry).

The Windows 98 Resource Kit, chapter 28, `wrkc28_1.htm` in the owner's
read-only Resource Kit extraction, describes preemptive multitasking and
multithreading. A short worker critical section can therefore be preempted;
moving I/O to a worker does not make a blocking UI mutex safe.

Microsoft's [Creating Windows in Threads](https://learn.microsoft.com/en-us/windows/win32/procthread/creating-windows-in-threads)
requires the window-owning thread to continue processing its message queue
while waiting. [The Update Region](https://learn.microsoft.com/en-us/windows/win32/gdi/the-update-region)
ties painting to invalid content, rather than elapsed idle time.
[About Messages and Message Queues](https://learn.microsoft.com/en-us/windows/win32/winmsg/about-messages-and-message-queues)
describes event-driven input dispatch. These Win32 interface rules support
the implementation policy below; modern ghost-window behavior is not being
attributed to Windows 98.

Microsoft's [IDirectDraw7::SetCooperativeLevel](https://learn.microsoft.com/en-us/windows/win32/api/ddraw/nf-ddraw-idirectdraw7-setcooperativelevel)
assigns the primary surface to the exclusive fullscreen owner and permits
GDI to be bypassed. CiukiOS's explicit EBUSY display-ownership refusal is
therefore excluded from visible desktop frame debt. The existing generic
`refused_frames` counter also includes other errors, so that counter alone
must not suppress diagnostics.

Repository audit: desktop.c already submits settings, wallpaper, media and
file I/O to workers. The wallpaper/autoplay/folder `mailbox-wait` labels
describe idle workers, not a wait by the desktop thread. The compositor
deliberately retains damage and backs off after display ownership refuses
frames. The watchdog nevertheless ages this damage against the previous
turn's start time. Its frame stamp also precedes the frame it acknowledges.
Win32 poll/restart/broker mailbox consumers still acquire blocking mutexes.

Implementation decisions within fx-deskstall2:

- Count frame debt from new input or drawable work, not from an earlier idle
  frame; asynchronous settings/wallpaper requests alone do not owe a frame.
- Acknowledge a completed frame at completion. Preserve diagnostics during
  genuinely blocked foreground work.
- Exclude an explicit EBUSY ownership deferral from visible frame debt, and
  start a fresh observation when the next frame attempt resumes. Other
  errors remain eligible for stall diagnostics.
- Use nonblocking UI mailbox acquisition and retain retry debt. Preserve
  ordered cancellation, accepted replies and server-epoch invalidation.
- Replay production service/render/watchdog functions with controlled clocks
  and preempted mailbox owners. Host counts are scenario predictions, not
  measurements of a new hardware image.

Commands, results, the supplied log's aggregate counts and remaining hardware
validation are recorded in `build/codex/fx-deskstall2-report.md`.

The complete supplied capture contains 218 desktop stall records: 206 carry
`display=refused`, and 12 do not. The literal inclusive 500–700 ms filter with
`work_pending=1` yields 191 records, of which 187 carry that tag. Identical
lines are retained as separate observations. A refusal tag alone does not
identify the error code, and a stage label alone does not identify a blocking
call. Consequently these aggregates cannot establish how many hardware
records disappear after this change. The 12 untagged records remain candidates
for real foreground stalls; no claim is made that this patch eliminates them.

With the current host fixture and the original desktop.c from HEAD, all five
frame-debt cases fail: one false record each for frame completion, worker wait,
first input and first damage, plus 240 false records during 60 seconds of
ownership deferral with delayed background turns. The implementation's replay
produces zero false records for those cases and still detects blocked
foreground rendering, resumed rendering and repeated non-ownership failures.

The existing launcher fixture also assumed its first nonblocking settings
submission always succeeded. It could stop the settings worker with an
unsubmitted `want_save` retry still pending. The fixture now drives that
production retry before stopping the worker; production settings behavior is
unchanged.
