# Desktop shell bars and protruding Start orb (f2-82)

## End of session and closing without data loss (G3)

- **Written:** 2026-10-23 21:17 CEST for directive G3
  (`docs/directives/g1-g6-os-gaps-batch-1.md`), inventory rows SD-1, SD-2,
  SD-5, DOS-5 and WM-16. It supersedes the f2-85 close deadline below (2 s,
  30 s after a "later" acknowledgement) and the 3 s shutdown deadline while
  programs could still be asked.
- **Sources:**
  - [WM_QUERYENDSESSION](https://learn.microsoft.com/en-us/windows/win32/shutdown/wm-queryendsession):
    every application is asked; "If any application returns zero, the session
    is not ended"; the system stops asking at the first zero; `DefWindowProc`
    returns TRUE; lParam is 0 for shut down or restart, `ENDSESSION_LOGOFF`
    (0x80000000) for log off, with `ENDSESSION_CLOSEAPP` and
    `ENDSESSION_CRITICAL`; an application that returned TRUE receives
    WM_ENDSESSION whatever the others answer.
  - [WM_ENDSESSION](https://learn.microsoft.com/en-us/windows/win32/shutdown/wm-endsession):
    wParam TRUE when the session ends ("the session can end any time after all
    applications have returned from processing this message"), FALSE when it
    goes on.
  - [ExitWindowsEx](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-exitwindowsex):
    the EWX_LOGOFF (0), EWX_SHUTDOWN (1), EWX_REBOOT (2), EWX_FORCE (4) and
    EWX_POWEROFF (8) flags the Win32 broker already carries.
  - Windows 98 Resource Kit, ch. 25 "Using Applications", "Closing Failed
    Applications" (`wrkc25_4.htm`): CTRL+ALT+DEL ends a program that stops
    responding; "it is possible to restart your computer by pressing
    CTRL+ALT+DEL twice", not recommended; ch. 25 "Technical Notes"
    (`wrkc25_5.htm`): the Close Program dialog closes an unresponsive
    application without affecting the others.
  - Windows 9x `HungAppTimeout` (HKCU\Control Panel\Desktop, default 5000 ms):
    the time after which a window that does not process messages is treated
    as not responding.
  - The texts of the "This program is not responding" (End Task, Cancel) and
    MS-DOS "Windows cannot shut down this program automatically" dialogs are
    Windows 98's in substance, with CiukiOS for Windows. Microsoft's current
    documentation no longer carries the MS-DOS text; it is recorded from the
    Windows 95/98 dialog and is not quoted from a citable source.

### Behaviour

1. **Shut Down, Restart and Log Off ask every program in turn**
   (`desk_session_begin`, `apps/desktop/client.c`). Windows are asked
   topmost first. Each answer comes before the next program is asked. The
   program being asked comes to the front, so its prompt is visible. The
   desktop shows no modal panel during the queries: the program's own dialog
   takes input.
   - A registered v2 window (libdeskui programs, the DOS window) gets
     `QUERY_END_SESSION` with the WM_QUERYENDSESSION lParam.
   - An unregistered v2 window, a v1 window and a v3 window that is not a
     Win32 window (NetSurf) agree at once, as `DefWindowProc` returns TRUE.
     At the end they get their ordinary close message.
   - The Win32 windows are one turn, at the position of their topmost window
     (or last, when they only have hidden windows). The w32srv broker sends
     WM_QUERYENDSESSION to each Win32 window in turn (`BEGIN` with
     `W32R_SESSION_HOLD`).
2. **A program may show its own save prompt.** It answers ASKING; the
   session then waits for the user with no deadline while the program
   answers PINGs. Yes or No in its prompt agrees; Cancel vetoes. A
   registered window that answers a PING sent after its query, without
   answering the query, agrees (DefWindowProc).
3. **A program that does not answer:** when the program being asked has not
   answered a PING for 5 s (HungAppTimeout), and at least 5 s have passed
   since its query, the desktop shows "This program is not responding" with
   End Task and Cancel (Cancel is the default button). For a Win32 turn the
   rule is the same for the window being asked: its windows do not answer
   PINGs, or its USER thread has not fetched WM_QUERYENDSESSION for 5 s.
   - End Task terminates the program's process (SIGKILL, as TerminateProcess)
     and the session goes on with the next program.
   - Cancel ends the session.
   - If the program answers again, the dialog closes by itself.
4. **A DOS window whose program runs** (not at an idle prompt, not stopped)
   answers DOS_ACTIVE. The desktop shows the Windows 98 warning, "Windows
   cannot shut down this program automatically. It is recommended that you
   quit this program with its quit or exit command", with Yes and No (No is
   the default). Yes agrees: the window closes at the end of the session and
   the VM is ended. No ends the session.
5. **Any veto, No or Cancel ends the session with every program still
   running.** The programs that already agreed get `END_SESSION(0)` (the
   vetoing one does not). The broker sends WM_ENDSESSION(FALSE) to the Win32
   windows that agreed (`W32R_SESSION_CANCEL`). No window is closed, nothing
   is terminated and the power sequence does not start.
6. **Only when every program agreed** do the following happen:
   - the registered windows get `END_SESSION(1)` and exit without prompting
     again;
   - the broker sends WM_ENDSESSION(TRUE) to the Win32 windows
     (`W32R_SESSION_COMMIT`);
   - the other windows get their ordinary close message;
   - then the fx-5 sequence runs unchanged (`desk_power_begin`): programs
     still alive after 3 s are terminated (they all agreed), then the storage
     flush, the devices and soft-off or reset through call 73. The power call
     is issued once.
   - Log Off runs the same queries with `ENDSESSION_LOGOFF` and EWX_LOGOFF,
     closes every program and stops there: no power call, and the desktop
     stays (no logon dialog before G32).
7. **Closing one window** (title button, Alt+F4, the task button menu) sends
   `CLOSE_REQUEST` (WM_CLOSE), which carries no deadline for a v2 or v3
   program.
   - The program may answer `CLOSE_ACK LATER` and show its prompt; the
     window stays "Closing..." for as long as the user takes, while the
     program answers PINGs.
   - `CLOSE_ACK DECLINED` ends the request. A Win32 window that survives its
     WM_CLOSE (the user cancelled "Save changes?") declines automatically
     (user32 `DispatchMessageA`).
   - A closing window that does not answer PINGs for 5 s gets "This program
     is not responding". End Task terminates it; Cancel leaves the request
     queued for when the program recovers, without asking again.
   - fx-t23logs D1 (lead decision 2026-11-22, Windows IsHungAppWindow):
     asking again (Alt+F4, the title button) while the window is "Closing..."
     sends the close again; a program that keeps processing its messages is
     never declared not responding, however often the user asks. Only a
     window that has processed nothing for 5 s (an unanswered PING, or a
     transport that took no message for 5 s) gets the dialog at once on the
     repeated request; a program that answered LATER is not asked again.
     The "Not responding" ghost follows the same 5 s rule: a transmit
     backlog alone no longer marks the window. Close Program's End Task stays
     the way to end any program, during a Shut Down session too (Alt+F4 on
     the program's answering prompt is only that prompt's close).
   - A DOS window whose program runs answers `CLOSE_ACK DOS_ACTIVE` and gets
     the MS-DOS warning: Yes ends its process and No keeps it.
   - Only a v1 window, told `CLOSED` and unable to prompt, keeps the 2 s
     termination.
8. **Task Manager.**
   - End Task asks the program to close, as Windows 98's Close Program does
     (WM_CLOSE, with its prompt).
   - On a window that is already closing or not responding, End Task shows
     "This program is not responding" at once, and its End Task terminates
     the process.
   - File > Shut Down opens the desktop's Shut Down dialog
     (`DESK_SETTINGS_OPEN_POWER`, now allowed to Task Manager).
   - Ctrl+Alt+Del with Task Manager in front opens Shut Down with Restart as
     the default button. Windows 98 restarts at once (Resource Kit: "not
     recommended"); CiukiOS keeps the orderly session, so no unsaved data is
     lost.

### Protocol (`apps/desktop/protocol.h`, version 2)

| Message | Direction | Payload (u32) |
| --- | --- | --- |
| `QUERY_END_SESSION` (49) | desktop to client | serial (nonzero), flags (`DESK_ENDSESSION_*`) |
| `END_SESSION` (50) | desktop to client | serial, ending (0/1), flags |
| `SESSION_ANSWER` (51) | client to desktop | serial, answer: 0 VETO, 1 AGREE, 2 ASKING, 3 DOS_ACTIVE; serial 0 with AGREE registers the window |
| `CLOSE_ACK` (37) | client to desktop | disposition 0 declined, 1 later (no deadline), 2 DOS program running (v2 only) |

- The desktop never sends `QUERY_END_SESSION` or `END_SESSION` to an
  unregistered client, so older v2 clients (the demo) cannot receive an
  opcode they do not know.
- libdeskui registers every window. For a program without a
  `query_end_session` callback, it answers through `close_request`:
  - a nonzero result agrees;
  - zero means the program shows its prompt (ASKING);
  - the program's own `du_window_close()` during the query agrees, and the
    window stays open until `END_SESSION`;
  - `du_window_close_reply(w, 0)` vetoes.

  Music and the Terminal agree directly (nothing to save). CiukNote and
  CiukPaint decline or veto when their "Save changes?" is cancelled, or when
  the save fails.
- Paint's close callback was inverted: the window closed under its own save
  prompt, and a clean picture never closed until the desktop's deadline. It
  is fixed here.
- Win32 broker (`sdk/win32/include/w32/server.h`):
  - `BEGIN` takes `W32R_SESSION_HOLD` (0x100). With it there is no 10 s
    deadline.
  - `STATUS` returns key 3 (held, every window agreed) and, while a query
    runs, the window being asked: count = PID, type = HWND, disposition = 1
    once fetched.
  - `COMMIT` (7) delivers WM_ENDSESSION(TRUE); `CANCEL` (6) delivers FALSE to
    the windows that agreed.
  - ExitWindowsEx sessions (no HOLD) are unchanged.

### Amendments after the T23 trial of image c42f556e (2026-10-25)

Evidence and timeline: `docs/validation/t23-win32-hang-shutdown-2026-10-25.md`
(four Quake III Arena demo installers at once; closing did nothing, Shut
Down and Restart did not complete). Additional sources:

- [HungAppTimeout](https://learn.microsoft.com/en-us/previous-versions/windows/it-pro/windows-2000-server/cc978614(v=technet.10)):
  "how long the system waits for user processes to end after the user
  clicks the End Task command button", default 5000 ms; past it "the End
  Task dialog box appears, stating that the process did not respond".
- [WaitToKillAppTimeout](https://learn.microsoft.com/en-us/previous-versions/windows/it-pro/windows-2000-server/cc978624(v=technet.10))
  and [AutoEndTasks](https://learn.microsoft.com/en-us/previous-versions/windows/it-pro/windows-server-2003/cc736867(v=ws.10)):
  at shut down a process that does not end gets the End Task dialog unless
  processes are ended automatically.
- [EndTask](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-endtask):
  a gentle WM_CLOSE first; forcing destroys the program when that fails.
- Windows 98 SE shut-down dialog quoted by a user
  ([BleepingComputer](https://www.bleepingcomputer.com/forums/t/14143/windows-98se-shutdown-problems/)):
  "This program is not responding. It may be busy, waiting for a response
  from you, or it may have stopped running ... To close this program
  immediately, click End Task", for a hidden notification window too.

Decisions (they supersede the matching parts of items 3, 6, 7 and 8):

1. **End Task waits HungAppTimeout for the program to end.** Task Manager's
   End Task on a responsive window still sends WM_CLOSE; when a window of
   that process is still open 5 s later, "This program is not responding"
   opens whether or not the program answers PINGs or declined (a busy
   installer that ignores the close). One dialog per End Task.
2. **A second close of a "Closing..." window offers End Task.** The title
   button, Alt+F4, the caption icon and the task button's Close
   (`desk_user_close`) on a window whose close request is still pending open
   the dialog at once, unless the program answered `CLOSE_ACK LATER` and is
   answering PINGs (it shows its own prompt).
3. **The close button is SC_CLOSE for Win32 windows.** user32 delivers the
   desktop's `CLOSE_REQUEST` as WM_SYSCOMMAND SC_CLOSE (Windows' close
   button and Alt+F4); a window with Close grayed in its system menu or a
   `CS_NOCLOSE` class declines at once. End Task remains the way to end such
   a program (`docs/design/win32-personality-contract.md`, "t23close").
4. **System dialogs always have a client slot.** Program connections and
   program windows leave the last `DESK_SYSTEM_SLOTS` of the 16 client
   slots free for the End Task, Shut Down, shutdown progress and session
   message windows. Refusals are recorded (`[desktop] client table full ...`,
   `[desktop] built-in window unavailable ...`,
   `[desktop] end task dialog unavailable ...`). Superseded in detail by
   decisions 10 and 11 (three tiered slots).
5. **The Win32 turn treats a windowless process as a window.** A process
   holding its WM_QUERYENDSESSION for 5 s with no window on the desktop
   (connection ended, hidden windows only) is not responding, as Windows 98
   shows the dialog for hidden windows. Each window the session waits on is
   recorded (`[desktop] end-session win32 turn pid=... hwnd=...`).
6. **The power sequence ends every Win32 process.** Besides the desktop's
   clients and children, every live process of the Win32 broker
   (`W32R_SHUTDOWN_LIST`) is a target: closed, named in "Some programs are
   still running" as "Windows program (PID n)". **Force is SIGKILL**
   (TerminateProcess) for every remaining target. (The automatic SIGTERM at
   the 3 s deadline is qualified by decision 7 below.)

Decisions after the Codex review of `63c964019` (2026-10-25; findings P1-1
to P2-7 in `docs/validation/t23-win32-hang-shutdown-2026-10-25.md`):

7. **No automatic end while WM_ENDSESSION may run (P1-2).** After the
   session's broker COMMIT the power sequence polls the broker STATUS; a
   Win32 target gets its SIGTERM only after the broker reported every
   WM_ENDSESSION delivery done (`DESK_W32_ENDED`, as Windows ends a process
   after its WM_ENDSESSION returns). Not done
   [WaitToKillAppTimeout](https://learn.microsoft.com/en-us/previous-versions/windows/it-pro/windows-2000-server/cc978624(v=technet.10))
   (`DESK_WAIT_TO_KILL_NS`, 20 s) after the COMMIT, the sequence stops at
   "Some programs are still running ... have not finished ending their
   session" and the user's Force is the consent. Native targets keep the
   3 s rule (they were queried and told END_SESSION(1)).
8. **A broker error is not an agreement (P1-3).** BEGIN or STATUS failing
   (a stalled w32srv, an ExitWindowsEx restart that owns the broker: EBUSY)
   is retried for `DESK_SESSION_BROKER_NS` (5 s); past that the Win32
   programs are *unknown*: no COMMIT, their windows get the ordinary close
   (SC_CLOSE, their own prompts allowed by decision 11), no automatic
   SIGTERM, and the busy dialog says "The Windows programs could not be
   asked to save their work" with Force and Cancel. Records:
   `[desktop] end-session win32 broker begin|status failed result=... : retrying`,
   `... unavailable result=...: programs not asked`,
   `[desktop] end-session agreed ... win32=committed|unknown|none`.
9. **The inventory keeps its errors (P2-4).** The target table holds
   `DESK_POWER_TARGETS` (64, the kernel's process limit); `power_w32_pids`
   returns `-errno`, a failed `W32R_SHUTDOWN_LIST` is recorded
   (`[desktop] power win32 list unavailable error=...`), fetched again on
   every tick and before Force (reconciliation), and named in the busy
   dialog ("The Windows programs could not be listed").
10. **Reserved slots are tiered (P2-5).** `DESK_SYSTEM_SLOTS` is 3:
    programs (connections, windows, every ordinary built-in window and
    message box) need more than 3 free; the Task Manager the desktop itself
    launches on Ctrl+Alt+Del (`desk_add_client_tier(DESK_SLOT_EMERGENCY)`)
    may take the first reserve; End Task, Shut Down, the shutdown progress
    and a message box during a session or shutdown take the last two, so
    End Task and Shut Down always open together. Records:
    `[desktop] emergency connection admitted`, `[desktop] built-in window unavailable kind=... system=...`.
11. **Application prompts have bounded capacity (P2-6).** A v3 window with
    an owner (a DialogBox/MessageBox) created by a process that is being
    closed (a close request pending, the session's Win32 turn, or the power
    sequence) may take the emergency reserve (`[desktop] prompt admitted`);
    unowned windows and programs not being closed are still refused there.
12. **A prompt is a new window, not PONG activity (P2-7).** The Win32 turn
    records the window-id watermark of the poll before the query was
    fetched; a window of that process newer than it is its prompt and is
    waited for without a deadline while it answers. Without one, a fetched
    query held for `DESK_WAIT_TO_KILL_NS` (20 s) gets "This program is not
    responding" (End Task / Cancel). The w32srv shutdown flush is bounded
    too: SIGKILL 10 s after its SIGTERM, a reaped kill is a lost flush
    (recorded, the shutdown goes on), unreaped 10 s later it is abandoned
    (`DESK_W32_SHUTDOWN_MS`, `apps/desktop/win32_native.c`).
13. **Call 73 off the desktop thread, and a forced way out (P1-1).** The
    orderly REBOOT/OFF runs on a worker thread (`power_request` returns
    `EINPROGRESS` meanwhile); the kernel bounds every shutdown preflight
    wait to 5 s (`vfs-storage-contract.md`). A call that has not returned
    after `DESK_POWER_CALL_NS` (15 s) stops at "... waiting for a disk
    operation that has not finished"; Force then, or a second Force after
    SIGKILL left the kernel at EBUSY, is `CIUKI_POWER_FORCE_REBOOT` /
    `FORCE_OFF` (`execution-abi.md`): a 3 s best-effort flush, then reset or
    soft-off; the dialog says unsaved information may be lost and ScanDisk
    checks the disk at the next start. Record: `[desktop] power forced action=... reason=call-73-not-returned|second-force`.

Decisions after the second Codex review (of `bc9881f62`, 2026-10-25;
findings 1–8 in the validation record):

14. **An End Task survivor is given up (finding 1).** A process End Task
    killed during the Win32 turn that the broker still reports
    `DESK_KILL_WAIT_NS` (5 s) later (a thread in a kernel wait keeps it and
    its broker connection alive) is not waited for: no second dialog
    meanwhile, then the Win32 part is unknown, the session finishes, the
    power sequence lists the process, and Force, then the forced action,
    follow. Record: `[desktop] end-session win32 pid=... survived End Task for 5000 ms: programs not asked`.
15. **Nothing blocking on the input thread (finding 2).** `power_prepare`
    only closes observer channels and snapshots the descriptors to keep;
    `fflush`, `fstat` and `close` run on the power worker before call 73
    (`power_prepare_files`). No synchronous fallback: without a thread the
    call is refused with `EAGAIN`, as it is while the desktop's own
    run/history worker is busy; the tick treats `EAGAIN` like `EBUSY`
    (retry, then the busy dialog "The desktop has not finished its own
    work", Force) and is never gated by an auxiliary worker.
16. **No Cancel while call 73 runs (finding 3).** `desk_power_cancelable`
    is false from the worker's start to its return; the dialog draws no
    Cancel, Esc/Enter and the close box are ignored, `desk_power_cancel`
    refuses (`[desktop] power cancel refused`). A result arriving for an
    earlier request (`power.serial`) is recorded and discarded, never taken
    by a later one.
17. **An unresolved inventory never proceeds alone (findings 4 and 8).** A
    failed `W32R_SHUTDOWN_LIST`, Win32 programs never asked with no list
    proving there are none, or a live process the 64-entry table could not
    hold stop the sequence at the busy dialog (Cancel or Force) at the close
    deadline, even with zero known targets. The table reclaims entries whose
    process is confirmed gone before refusing one (`[desktop] power target table full pid=...: inventory not represented`),
    and the broker's own overflow is `-ENOSPC`, not a cut.
18. **Tiered slots (finding 6).** `DESK_SYSTEM_SLOTS` is 4 and each slot
    records its tier (`slot_tier`): programs 12, Task Manager 1, a closing
    program's modal prompt 1, system dialogs 2. Admission checks the tier's
    own occupancy, so Task Manager, the prompt, End Task and Shut Down
    coexist whatever the order; a Task Manager or prompt takes a program
    slot while one is free.
19. **A prompt is a visible modal dialog (finding 7).** user32 marks a
    modal dialog (DialogBox, MessageBox) with `DESK_V3_MODAL` when its owner
    is on the wire; the Win32 turn counts as a prompt only a window newer
    than the watermark that is modal, visible (not hidden/minimized) and
    owned by a window of the same process. Unowned progress windows, hidden
    dialogs or non-modal owned windows leave the 20 s bound in force. The
    explicit escalation route: Alt+F4/close or End Task on any window of the
    program the session waits for opens the session's "not responding"
    dialog at once (`[desktop] end-session win32 escalation pid=...`).
20. **The forced power off has a device fence (finding 5, kernel).**
    `power_force` runs the platform's nonblocking quiesce step
    (`power_source_quiesce_dma`, the orderly sequence's native DMA/IRQ stop
    on its own worker) for at most 2 s; a reset follows regardless; an Off
    is refused (`EBUSY`, "turn the computer off with its power button")
    unless the fence proved every device stopped, and then publishes the
    emergency latch (`power_source_mark_emergency_stopped`), distinct from
    the orderly proof (see decision 24 for how providers consume it).

Decisions after the third Codex review (of `42b2445bc`, 2026-10-25;
findings 1–6 in the validation record):

21. **The desktop's own readiness is bounded (finding 1).** The sound tail
    and `shutdown_wait` (settings, wallpaper, folder, AutoPlay, media and
    custom workers) are polled as before, but from the first refusal a
    `DESK_POWER_CALL_NS` (15 s) deadline runs; past it the busy dialog says
    "The desktop has not finished its own work" and Force runs the forced
    action without consulting them (their resources stay as they are).
    Record: `[desktop] power desktop work not finished after N ms: asking the user`.
22. **Never cancellable while the worker is in flight (finding 2).**
    `worker_inflight` is set at the first `EINPROGRESS` and cleared only by
    the worker's result; `desk_power_cancelable` reads it (and `call_stuck`),
    never the timer, so the 15 s busy dialog has no Cancel.
23. **The device fence stops storage too (finding 3).**
    `power_devices_quiesce` ends with `ata_power_quiesce`: every discovered
    channel refuses new submissions, masks its interrupt and stops or revokes
    bus mastering (`ata_channel_idle`) without waiting on a stuck owner; a
    channel that cannot prove itself idle is quarantined and the fence
    fails. The orderly path gains the same barrier after `storage_sync`.
    `kernel_reboot` tries, after the 8042 pulse and before the CPU-only
    triple fault, the ICH/PIIX reset control register 0CF9h (a hard PCI
    reset asserting PCIRST#: SYS_RST then RST_CPU rising, FULL_RST bit 3
    clear; ICH3 datasheet 82801CA 5.11.1.2 and 9.7.5) when bus 0 has an
    Intel ISA/LPC bridge (class 0601h, vendor 8086h); otherwise nothing
    changes. The forced restart runs the fence (DMA revoked) before the
    reset in any case (see decision 29 for the order when the fence fails).
24. **The orderly proof stays strict (finding 4).**
    `power_source_orderly_shutdown` and `power_source_soft_off` accept the
    orderly latch only. The forced Off goes through
    `power_source_soft_off_forced`, which needs the emergency latch and the
    provider's own `soft_off_forced` entry: APM's `apm_backend_off_forced`
    consults `forced_shutdown` (the fence's proof) and never the orderly
    one; ACPI's forced entry is the same S5 write. A provider without a
    forced entry refuses (ENOTSUP) and the user uses the power button.
25. **Modality is on the wire from the first packet (finding 5).** user32
    marks the dialog being created (`creating_modal`, before
    `CreateWindowExA`) so the CREATE packet of a DialogBox/MessageBox
    already carries `DESK_V3_MODAL` with its owner; a modeless
    CreateDialog does not. The desktop's prompt admission reads that packet.
26. **Explicit escalation is latched (finding 6).** `session.escalated`
    keeps the user-requested End Task dialog open while the prompt keeps
    answering; it ends only on the user's answer, when the broker's turn
    moves to another window, or when the session ends. The automatic
    (hang-detected) dialog still closes when the program answers again.

Decisions after the fourth Codex review (of `343690707`, 2026-10-26;
findings 1–7 in the validation record):

27. **The forced preparation joins nothing (finding 1).** On the forced
    path `power_prepare` closes the observer channels only
    (`observers_detach`); the custom and media workers are not joined, their
    threads and resources stay as they are. The ordinary path keeps
    `observers_close`.
28. **A session dialog never outlives its participant (finding 2).** Every
    path that leaves a participant (broker BEGIN/STATUS abandonment, the End
    Task survivor, `session_finish`) dismisses the open dialog, latched or
    not; `desk_end_task_choice` applies an answer only when the dialog's
    participant is still the current one (Win32: `w32_pid`; native: the
    part's window id), otherwise it is dismissed
    (`[desktop] end task dialog stale ...`).
29. **No CPU-only reset while DMA is unresolved (finding 3; review 5,
    finding 1).** `power_force` runs the ATA storage fence itself
    (terminal, whatever the platform step said); the ATA fence stops or
    revokes every channel's bus master even when a device cannot prove
    itself idle, so a disk proof failure leaves no DMA and `kernel_reboot`
    (8042 pulse, triple fault) is safe. A failed or timed-out platform step
    (network, audio, USB keep uncertain claims) leaves DMA unresolved: then
    only the qualified 0CF9h hard PCI reset is written
    (`kernel_reboot_pci_only`, PCIRST#); without an Intel ISA/LPC bridge,
    or when the written reset did not take, the kernel keeps every resource
    and returns `EBUSY` (`[power] forced reset refused: DMA unresolved ...
    use the computer's reset button`) and the desktop shows the
    reset-button message.
30. **A confirmed-empty ATA channel never blocks a shutdown (finding 4).**
    `ata_power_quiesce` fences a channel without present devices through
    `ata_channel_fence_empty`: submissions refused, NIEN, bus mastering
    stopped or revoked, interrupt source detached, and no read of its
    floating status (FFh is not BSY|DRQ); only a present device that cannot
    prove itself idle fails the fence.
31. **Suspend and terminal fencing are separate (finding 5).**
    `power_devices_quiesce` (the platform's step, APM critical suspend)
    stops network, audio and USB as before and never storage; ATA keeps its
    reversible `ata_power_suspend`/`ata_power_resume` transition.
    `power_devices_quiesce_terminal` (call 73's orderly barrier) and the
    forced path add the ATA fence.
32. **Modality travels with the window (finding 6).** user32 passes
    `U32_EX_MODAL_PROMPT`, an internal creation argument, to
    `CreateWindowExA` for a modal dialog; the window records `modal_prompt`
    and strips the bit before anything else sees its extended style. No
    process-global state spans the waits inside window creation.

### Restart in MS-DOS mode (fx-dosmode, 2026-10-29)

Sources, decisions and evidence: [dos-program-properties.md](dos-program-properties.md#ms-dos-mode-restart-in-ms-dos-mode-and-per-program-ms-dos-mode-fx-dosmode-2026-10-29).
The Shut Down dialog lists "Restart in &MS-DOS mode" (key M) after Restart
when `/Programs/dosbox` exists and the account is not Guest; with Stand by
listed the dialog grows by one radio row. A DOS program whose MS-DOS mode is
set reaches the same path through `DESK_DOS_MODE` (only from a DOS Box this
desktop launched), after its "Warn before entering MS-DOS mode" question.
Both use the G3 engine as a fourth action, `DESK_ACTION_DOSMODE`:

1. Every program is asked as at Restart (WM_QUERYENDSESSION lParam 0; the
   Win32 broker gets `EWX_REBOOT|HOLD`). A veto, No or Cancel keeps
   everything.
2. The programs are closed exactly as at Log Off (same deadlines, busy
   dialog, Force and Cancel; the panel reads "Preparing to run MS-DOS
   mode..."). No power call and no log off follow.
3. The desktop launches `dosbox --dos-mode --name=MS-DOS Mode [COMMAND]` with
   the user's own credential and refuses every other launch while it runs.
4. When that DOS Box ends (EXIT, the program's return, its end), the desktop
   returns as Windows 98 restarted: LOGON locks the session when the owner
   has a password (no set-password guidance for a password-less owner), the
   interim desktop opens its lock gate if locking is on, and the Startup
   programs run again.

### Refusals, unreachable windows and unattended sessions (fx-endsession, 2026-11-26)

Research, evidence and tests: `docs/validation/fx-endsession.md`.

- **A refusal is known at once and is named.** The broker's STATUS answers
  key 4 (`W32R_SESSION_REFUSING`, `DESK_W32_REFUSING`) as soon as a window
  answers FALSE, with that window's PID and HWND; key 2 follows when
  WM_ENDSESSION(FALSE) has reached the windows already asked. The desktop
  cancels on either. A window that does not take its WM_ENDSESSION(FALSE)
  within 5 s is passed over.
- **Records.** `[desktop] end-session win32 turn ... delivered=` is the first
  poll's view of a turn; `end-session win32 fetched` says the message reached
  the window's thread; `end-session win32 refused pid= hwnd=` names a
  refusal; `end-session win32 unreachable` a window whose thread cannot be
  notified. w32srv and USER32 record the refusal too (`[win32] end-session
  refused`, `[user32] end-session refused ... class=`).
- **A window that is not fetched or cannot be reached is never an answer.**
  STATUS's `delivered` is a bit mask (`DESK_W32_FETCHED`,
  `DESK_W32_UNREACHABLE`); after `DESK_HUNG_NS` either case is "not
  responding" (rule 3 above). w32srv tries a refused notification again
  every 250 ms.
- **Unattended sessions** (`struct desk_session.unattended`): the system's
  own end of session (SIGTERM, `desktop.c` `system_end_service`). A program
  that is not responding is ended without the End Task dialog; a program
  that still holds its query `DESK_WAIT_TO_KILL_NS` after it took it is
  ended, its own prompt included; the DOS warning is answered Yes at that
  time. A session the user starts is never unattended: rules 2 to 4 apply.

### AutoEndTasks, HungAppTimeout, WaitToKillAppTimeout (fx-endsession round 2, 2026-11-26)

Sources and tests: `docs/validation/fx-endsession.md`, "Round 2".

- **Where the values live.** `HKCU\Control Panel\Desktop`, as on Windows:
  `AutoEndTasks` (REG_SZ `0`/`1`, default 0), `HungAppTimeout` (REG_SZ,
  milliseconds, default 5000), `WaitToKillAppTimeout` (REG_SZ, milliseconds,
  default 20000). A REG_DWORD of the same name is read too. A missing key or
  value, text that is not a number, or a registry that cannot be reached
  leaves the default. Nothing is clamped. The desktop only reads them
  (`apps/desktop/endtask_settings.h`); REGEDIT, a `.reg` file or a program
  writes them.
- **When they are read** (`apps/desktop/endtask_registry.inc`, a worker,
  never the frame thread): at logon; before every end of session the shell
  begins (Shut Down, Restart, Log Off, the system's own end of session): the
  request waits for one fresh read, at most 2 s, then goes on with the values
  last read; and once more when a program began the session itself
  (ExitWindowsEx, the restart an installer asks for), applied when it
  arrives. Record: `[desktop] end-session settings AutoEndTasks= HungAppTimeout=
  WaitToKillAppTimeout= registry=<mask of the values found>`.
- **What they change.** `desk_hung_ns` and `desk_wait_to_kill_ns` replace
  `DESK_HUNG_NS` and `DESK_WAIT_TO_KILL_NS` in the end of session, End Task
  and a window's close; the constants remain the defaults. The 5 s after
  which a program that takes no message is marked "not responding" stays
  fixed (Windows' five seconds, IsHungAppWindow).
- **AutoEndTasks = 1** behaves as an unattended session does for programs:
  End Task is chosen without the dialog when a program is not responding at
  HungAppTimeout, and a program still holding its query at
  WaitToKillAppTimeout is ended, its own prompt included
  (`[desktop] end-session AutoEndTasks: pid= not responding, ended`). After
  WM_ENDSESSION(TRUE), Win32 programs not finished at WaitToKillAppTimeout
  are ended once without "Some programs are still running" waiting for Force
  (`[desktop] power win32 end-session not finished after <ms> ms:
  AutoEndTasks, programs ended`); what survives that is the user's decision
  again. Three things it never does: override an answer (a FALSE still
  cancels the session), answer the DOS warning for a user who is there, or
  close a dialog the user asked for.
- **Not wired.** w32srv's bound for a window that does not take its
  WM_ENDSESSION(FALSE) stays 5 s whatever HungAppTimeout says (nothing is
  ended by it).

### Not covered (gaps, owned elsewhere)

- Stand by hardware qualification (PW-6, G11). Restart in MS-DOS mode is
  provided by fx-dosmode (above).
- Log Off has no Start menu entry or logon dialog (SD-6, G32): the engine
  supports it (action 3), and the Shut Down dialog offers Restart and Shut
  Down.
- The per-program "Warn if still active" choice of the MS-DOS Misc page: every
  DOS window warns.
- An ExitWindowsEx restart from a Win32 installer (`desk_restart`) keeps its
  10 s bound.

## Desktop transfers, close acknowledgement and Files refresh (f2-85)

Primary sources rechecked on 2026-10-19 before code changes:
[POSIX read](https://pubs.opengroup.org/onlinepubs/9799919799/functions/read.html),
[write](https://pubs.opengroup.org/onlinepubs/9799919799/functions/write.html),
[condition waits](https://pubs.opengroup.org/onlinepubs/9799919799/functions/pthread_cond_clockwait.html),
[Microsoft progress guidance](https://learn.microsoft.com/en-us/windows/win32/uxguide/progress-bars),
[EWMH close requests](https://specifications.freedesktop.org/wm/latest-single/),
and [QEMU throttling](https://www.qemu.org/docs/master/system/invocation.html).
The Open Group direct URLs returned HTTP 403; its indexed specification text
was available. Preserve short-I/O positions, 1 ms EINTR back-off, predicate
waits, real byte progress and cancellation. QEMU evidence remains with the lead.

Repository comparison found a second, unconditional full refresh in
`apps/files/files.c:idle`, in addition to the media timer. It synchronously
re-listed, rebuilt the tree and invalidated the full client every second,
even without a media change. Remove that path; one worker listing per second
covers external writes. Apply metadata-only updates in place, preserving
selection, anchor, scrolling, entries and tree allocations; invalidate only
visible changed rows and the selected-size status when needed. Structural
changes still replace the listing. Idle browser polling must not paint.

The desktop uses the same transfer mailbox and dialog formatter as Files.
Clipboard reads, trash preparation, 64 KiB copy steps, cancellation cleanup,
clipboard consumption and the final folder refresh all run on the worker.
Desktop Delete (G2, `recycle-bin.md`) sends the selection to the Recycle Bin
after a Yes/No question in the shell's message window, displaying the shared
Deleting dialog; Shift+Delete deletes at once. The shell hosts the toolkit
body in an internal window with its ordinary title frame and input routing.

Protocol: v2 client-to-shell `DESK_CLOSE_ACK` has exactly eight bytes, no
attachments, with a uint32 disposition: 1 = closing later, 0 = close declined.
(G3 superseded the deadlines in this paragraph: a v2 close has no deadline
while the program answers PINGs; see "End of session" above.)
Only the authenticated sender's closing window can acknowledge. Its first
later acknowledgement must arrive before the original two-second deadline and
grants a total of 30 seconds from the original request; duplicates never extend it. A declined
request received before the effective deadline clears it and permits a fresh
close request. Shutdown retains its own deadline. Files acknowledges while its transfer/confirmation
is pending and declines when the user keeps the operation open. Unacknowledged
and expired requests retain the existing forced termination behavior.

Host acceptance (2026-10-19): a separate process grows one file every 100 ms
among 1,024 entries. Four worker listings in four seconds, zero UI listings,
2.870% UI CPU and 1.297 ms maximum input turn; the former idle path measured
5.390% and re-listed twice per second. The harness checks stable entries/rows,
selection/anchor, clipped/full render equivalence, no paint for unchanged
polls, external clipboard updates and structural add/remove. These are host
measurements, not physical T23 qualification. Eight shell dialog frames are
pinned in `tests/host/desktop/desktop-transfers-goldens.json`.

## Files worker transfers (f2-84)

Research checked before implementation on 2026-10-19:

- [POSIX read](https://pubs.opengroup.org/onlinepubs/9799919799/functions/read.html)
  and [write](https://pubs.opengroup.org/onlinepubs/9799919799/functions/write.html)
  permit short transfers and EINTR before transferring data. Keep short-I/O
  positions, and sleep at least 1 ms before retrying interrupted transfer I/O.
- [POSIX condition waits](https://pubs.opengroup.org/onlinepubs/9799919799/functions/pthread_cond_wait.html)
  atomically release the mutex while sleeping and require a predicate loop.
  The transfer worker owns its job; the UI only reads a locked snapshot and
  sends answers/cancellation. No VFS operation holds the mailbox mutex.
- [Microsoft progress guidance](https://learn.microsoft.com/en-us/windows/win32/uxguide/progress-bars)
  recommends real determinate progress, meaningful file details, cancellation,
  and delaying remaining-time estimates until enough samples exist. Count
  bytes/items on the worker before mutation, poll at 100 ms, show elapsed time,
  and estimate rate/remaining time after two seconds. Delete uses item counts.
- [QEMU request-rate throttling](https://www.qemu.org/docs/master/system/invocation.html)
  supplies a host-side slow-device mechanism. The existing runner exposes
  `throttle_iops` on a USB fixture; qualification remains the lead's QEMU work.

Repository comparison: Files ran 24 synchronous 16 KiB steps per 2 ms UI
turn, reported only selected roots, and redrew its whole client on every
progress update. Use a dedicated persistent pthread, 64 KiB chunks (128
512-byte sectors, matching the directive's f1-81 bulk-command number), a
cheap metadata listing pass without ELF sniffing, and clipped dialog-only
repaints. Preserve the temporary-file/fsync/atomic-rename publication path.
The f2-85 amendment above supersedes the former desktop-only 16 KiB
default: both hosts now use the extracted worker and 64 KiB steps.

The f2-84 implementation could not suspend the shell's two-second close
deadline. The f2-85 acknowledgement above addresses that limitation; runtime
qualification remains the lead's responsibility.

## Bar surface quality (f2-83)

Primary-source research checked on 2026-10-19 before implementation:

- Microsoft's Windows 7 [taskbar guidance](https://learn.microsoft.com/en-us/windows/win32/uxguide/winenv-taskbar)
  separates window identification, activation and notification controls;
  its [colour guidance](https://learn.microsoft.com/en-us/windows/win32/uxguide/vis-color)
  favours restrained colour and checking reduced-colour displays. The
  [theme format documentation](https://learn.microsoft.com/en-us/windows/win32/controls/themesfileformat-overview)
  distinguishes Aero and Windows 7 Basic colour roles (face, light, shadow
  and dark shadow). Use these as inspiration for opaque depth and distinct
  button states, without borrowed art.
- Apple's [toolbar HIG](https://developer.apple.com/design/human-interface-guidelines/toolbars)
  recommends deliberate controls and consistent grouping. Keep the existing
  top status group, bottom window group and every geometry/hit-test box.
- GNOME's [UI styling HIG](https://developer.gnome.org/hig/guidelines/ui-styling.html)
  calls for theme variables, accessibility testing and state cues beyond
  colour. The [WCAG contrast definition](https://www.w3.org/WAI/WCAG21/Understanding/contrast-minimum)
  supplies the measurable 4.5:1 label target; test actual shaded faces in
  both themes and after RGB565 conversion.
- [FreeType glyph retrieval](https://freetype.org/freetype2/docs/reference/ft2-glyph_retrieval.html)
  documents normal hinting and 8-bit coverage. The existing pinned Inter
  12/13 px atlases already use them (`sdk/freetype/ui_raster.c`); retain the
  atlases and blend a soft one-pixel text shadow on the dark top bar.
- [OpenVG 1.1, section 6](https://registry.khronos.org/OpenVG/specs/openvg-1.1.pdf)
  describes coverage antialiasing. Use deterministic integer 4x4 sample
  coverage for circles, their inset rims and three-pixel rounded tasks.
  Its image-copy discussion also recommends dithering when reducing colour
  depth, with stable results for successive animation frames (pp. 148–149).

Repository comparison: bars were flat fills, task labels were hard-clipped,
and circle edges had only four samples. The portrait already has a pinned
source and deterministic area scaler; native Tango tray sprites are 16 px.
Decision: reuse those assets and metrics. Both bars use a two-stop vertical
surface with a one-pixel light top edge, dark bottom edge and subtle inner
shadow; steps in light/shade use roughly 8–12 percent mixes. Cool slate-blue
and neutral platinum retain their existing theme roles. Menus and notification
faces use the same surface treatment. Focused tasks have a darker face and
two-pixel accent, hover has a brighter bevel, minimized tasks a lighter face
with upright text. Overlong labels end with the existing U+2026 glyph.
The normal-boot observer's default taskbar colour literal follows the new
Ciuki Blue base, with samples spanning each bar's new gradient (as already
done for the orb). Its geometry, tolerance and occupied-fraction thresholds
are unchanged. The companion host source guard checks the shared surface
painter rather than the former flat fills.

RGB565 surfaces use a screen-anchored ordered 4x4 Bayer threshold before the
existing scanout truncation (`fbdev.c`, `pack_565`); XRGB8888 keeps its smooth full-colour ramp.
The threshold chooses neighbouring channel levels, with no random state or
frame-dependent phase. Tests check adjacent body rows (excluding the explicitly
contrasting edge/inner-shadow lines): at most one 8-bit step in 32 bpp and
one native channel step between adjacent 4x4 band means in RGB565. They also
check that dithering actually mixes neighbouring levels within a row, and
that partial repaint matches a whole repaint. All painting remains integer-only.

F2-83 deliberately re-records 122 existing shell/compositor, bar-preview,
interaction, notification and boot-frame references, and adds eight bar
references (both themes, both sizes, XRGB8888/RGB565). App-only controls and
dialog-only references remain unchanged apart from the three theme bar
previews. Review PNGs and 2x inspection crops live in
`build/codex/f2-83-frames/`; host captures are not guest evidence.

Research checked before implementation, 2026-10-18:

- The [EWMH specification](https://specifications.freedesktop.org/wm/latest-single/)
  distinguishes the work area reserved by panels, maximization within that
  area, full-screen geometry, and task buttons that activate or minimize
  windows (sections 2.1.1, 2.7, 3.9 and 5.7). CiukiOS already reserves
  `DESK_BAR` at both edges. Keep those dimensions and existing DOS/full-screen
  transitions; move shell controls without changing the window protocol.
- Microsoft's [taskbar documentation](https://learn.microsoft.com/en-us/windows/win32/shell/taskbar)
  describes the launcher, window buttons and notification area as distinct
  shell functions. The owner's layout places launcher and system status above
  the work area and window buttons alone below it. Both retained themes use
  left-aligned tasks. Window captions are never repeated in the top bar.
- The [Desktop Notifications specification](https://specifications.freedesktop.org/notification/latest/protocol.html)
  separates replacement, expiry, dismissal and activation. Preserve CiukiOS's
  bounded notification slot, coalescing and actions while moving its anchor
  below the top bar. This is a behavior reference, not D-Bus implementation.

The implementation previously drew tray icons and time in the bottom bar,
date and the focused title in the top bar, and limited tasks by the tray's
width. Shared geometry now keeps tray/time/date at the top right, an explicit
notification anchor between tray icons and clock, and tasks across the bottom.
Tray popups drop down; task tooltips rise from their bottom buttons. Damage
and overlay exclusion must cover both old and new popup positions.

F2-82 research rechecked the three primary sources above on 2026-10-18.
EWMH sections 2.1.1, 3.9 and 5.7 distinguish reserved work area from window
stacking; Microsoft documents the launcher separately from application
windows. Decision: retain the 32-pixel work-area boundary and paint the orb
as shell chrome above windows. Notifications keep their existing expiry,
replacement and action semantics. These references inform behavior; the
owner's Vista-like geometry is drawn locally without Microsoft artwork.

Amendment 2 research rechecked the [EWMH specification](https://specifications.freedesktop.org/wm/latest-single/)
and [PNG specification](https://www.w3.org/TR/png/) on 2026-10-18 against
the existing shared geometry and pinned converter. Decision: resize through
the generated geometry and existing deterministic portrait scaler; preserve
the reserved work area, stacking and approved source pixels.

The signature control is a 38-pixel orb at (6,0), extending 6 pixels below
the 32-pixel bar. A concentric 42-pixel concave well is clipped to the bar.
Integer radial shading, a soft elliptical highlight, a thin dark outline
and a one-pixel shadow surround the unchanged, deterministic 24-pixel area
average of the approved portrait. Hover brightens the gloss; menu-open
inverts the gradient and shifts the portrait one pixel. The existing scaler
already supports 24 pixels; no additional bitmap is required.

**Amendment fx-t31-ui (2026-11-08, owner-approved mockup C2).** The orb is
replaced by an 86x26 pill at (3,3) entirely inside the 32 px bar (no well,
no protrusion, no shadow): vertical gradient (normal #6888B0->#2E486C,
hover #7C9EC8->#385680, pressed #283E5E->#466288), a white gloss at alpha
46 over the upper half (normal/hover), a 1 px #121E30 border and a 1 px
inner line (#AAC4E4 at 110, pressed #0A1424 at 120), a medallion of radius
11 at (13,13) (#F0E4C8, #121E30 outline) holding the approved portrait at
18 px (the same deterministic area scaler, circular mask), and "Start" in
white bold (the UI family's Inter 13 Bold; the mockup's Liberation Sans is
not part of the font set) at x 29 with a blurred black shadow at (+1,+1),
alpha 150. Pressed (menu open, also by the Windows key or Ctrl+Esc)
changes only the gradient and the inner line; the medallion and text never
move (`start_orb_test.c` compares them across the states). The menu drops
from y 32 at x 3. The paragraphs above describe the earlier orb.

**Amendment fx-startbar (2026-11-17, owner request with sketch).** The top
bar is 24 px (the bottom taskbar keeps its 32 px minimum) and the Start
button is a tab integrated into it: 84x24 at the screen's corner, a
semicircular right end of radius 12 whose 1 px outline continues the bar's
bottom outline, hit-tested over its whole box (the corner pixel included).
The menu hangs from (0, 24) and joins the open tab. Metrics, states and
colours: [design language](ciukios-design-language.md) section 5.1; sources
and decisions: `docs/validation/fx-startbar.md`. The pill described above is
replaced.

`convert_portrait.py --geometry` generates `start-orb.h` and `start-orb.json`
from one geometry definition. The build validates both; the desktop uses
the header and runner observers use the JSON for the orb and portrait boxes.
The observer compares every fully opaque portrait cell against the pinned
converter, independent of theme/gradient. Circular hit-testing includes the
protrusion; the menu still anchors at (6,32). Orb damage includes its shadow,
and client-only, scroll and window-copy fast paths exclude that area just
as they exclude notification chrome. DOS and full-screen geometry stays
unchanged.

Only Ciuki Blue (default) and Platinum remain selectable. The removed saved
theme maps explicitly to Ciuki Blue in both settings readers and logs once
per process, including when it follows another valid theme line.

Intentional golden changes: shell bars, orb, task widths, tray popup placement,
notification placement and Control Panel's two-theme list. Classic theme
frames are removed. Frames of application controls without shell chrome
remain unchanged except for theme-list content. Host captures cover 1024x768
and 800x600; runtime QEMU evidence belongs to lead integration.

F2-82 intentionally re-records shell reference, interaction, compositor,
transient/notification and boot-frame goldens for the larger orb. App-only
and dialog-only frames retain their existing hashes. Twenty additional orb
goldens cover idle, hover, pressed, maximized-window and notification states
in both themes at both resolutions. The dedicated replay checks circular
hits above and below the bar, menu/keyboard activation, notification input
priority on a narrow screen, shadow damage, copy exclusions and exact
incremental/full-frame parity. Host qualification also retains the
no-allocation-after-first-frame and DOS transition checks.

## F5-09 desktop protocol v3 (2026-10-19)

F5-09B lead amendment (2026-10-19): GRANT is the atomic mode transaction
under the desktop's call-74 authority, including composition suspension,
cursor hide, mode confirmation and rollback. A separate call 74 before GRANT
would leave `awaiting_frame` and is not issued. REVOKE uses the exact returned
PID/token/framebuffer-generation tuple synchronously before repaint; the same
mode is selected again on reactivation. A pending restored desktop frame is
completed before regrant; a failed repaint defers regrant to heartbeat recovery.
The independent desktop watchdog
observes restoration through the first complete desktop repaint, reports a
2 s deadline violation, and never enables composition over a live lease.
Kernel timeout/death revocation is reconciled only after a successful display
grant query proves desktop ownership has resumed; the client receives a loss
event (ETIMEDOUT after the 10 s first-frame deadline, EIO for earlier external
loss). Failed requests retain the ordinary signed v3 RESULT.

LEASE_EVENT now sends a 72-byte payload: the original state, serial, source
width/height/depth; then token, framebuffer generation, native mode id, scale,
source width/height/pitch/size/format, native width/height/depth, signed errno.
The bridge reads legacy 20-byte events as well; v1/v2.1 messages are unchanged.
The tuple grants only FRAME/PALETTE/GAMMA, never a display descriptor or mapping.

The explicit fw_cfg selector `f2:crash-isolation run=<8hex> server=desktop-v3`
runs the existing isolation battery and then GATE_V3. The authored raw-ABI PE
peer is `/System/Win32/Fixtures/desktop-v3.exe`; the native desktop monitor
reports eight ordered observations through call 3. Only the controller-selected
desktop with a live Win32 child may update the kernel observer, which emits
the trusted CIUKI_TEST records. The two Alt+Tab batches revoke and regrant;
crash/restart phases inspect and cancel their dialogs (f5-07B owns restart
execution). The shortcut launches the native Control Panel Add/Remove page;
the monitor seeds/lists/removes its Uninstall key via w32srv. The case remains
not_run until lead validation. Host raw-ABI replay is host evidence only.


Research before implementation: Microsoft's [Shell Links](https://learn.microsoft.com/en-us/windows/win32/shell/links)
requires retaining target, arguments, working directory, icon/index and show
state; [Uninstall registry key](https://learn.microsoft.com/en-us/windows/win32/msi/uninstall-registry-key)
identifies DisplayName and UninstallString. [SetCapture](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-setcapture)
limits capture to a foreground window, while id's original
[Quake II input](https://raw.githubusercontent.com/id-Software/Quake-2/master/win32/in_win.c)
uses capture, clipping and repeated recentering. Preserve raw input deltas before
pointer acceleration, clipping or coordinate conversion. Microsoft's
[SetCooperativeLevel](https://learn.microsoft.com/en-us/windows/win32/api/ddraw/nf-ddraw-idirectdraw7-setcooperativelevel)
requires foreground exclusive ownership; [ExitWindowsEx](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-exitwindowsex)
and [EXCEPTION_RECORD](https://learn.microsoft.com/en-us/windows/win32/api/winnt/ns-winnt-exception_record)
supply restart flags and exception code/address semantics. These modern API pages
are behavioral references, not evidence of executing Windows 98 binaries.

Repository comparison: v2.1 has one window per channel, XRGB8888 surfaces and
ASCII captions. The kernel already supplies raw motion counts. The checked-out
ABI has neither f5-08 delegated presenter calls nor f5-07A Win32 registry RPC.
V3 keeps native clients unchanged, uses the existing XRGB8888 surface contract,
and exposes explicit failing integration callbacks for those pending services.
It does not invent syscall numbers or read another service's hive files.

V3 is opt-in (header major 3, minor/reserved zero). The 16-byte envelope is
`u8 major, opcode, 0, 0; u32 request, window, generation`, little endian.
The transport has a PID authenticated by channel sender metadata. Its zero
window/generation addresses HELLO only. Every visible window has its own
nonzero client id and strictly increasing generation. Owners belong to that
same transport; their lifetime and activation never confer authority over a
native PID. Surface replacement is atomic and acknowledged before releasing
its old mapping. Backpressure never blocks the shell; exhausting the v3 reply
queue disconnects the transport and all its windows rather than losing a
lifecycle acknowledgement. See protocol.h for payloads and bounds.

Shell links use the documented CiukiOS binary `CIUKLNK3` format, with counted
UTF-8 fields, bounded at 4096 bytes. It retains all six ShellLink properties;
f5-15's IShellLink writer must use this format. Native shell launch records
carry separate target, arguments and working directory: never interpolate them
into a shell command or truncate them to v2's single 160-byte argument.
A stale/invalid record fails closed. Registry enumeration and launch use an
RPC adapter, not a second hive writer. Runtime qualification and connecting
the parallel f5-07A/f5-08 adapters remain lead integration work.

The f2-84/f2-85 worker and close-deferral reports were also checked against
this implementation. Shortcut discovery, stale-link reads and launch RPCs run
on a persistent sleeping worker. The UI uses try-lock snapshots and a bounded
single launch mailbox; it never waits for that worker's disk/RPC operations.
There are at most 64 cached links (32 initial Programs slots, remaining slots
for Desktop), 128 scanned directory entries per root and three directory levels
under Programs. The Start menu shows eight shortcuts plus the native Programs
folder view, which provides keyboard scrolling for the complete cached list.
For the seeded Programs snapshot, common and personal groups merge recursively
by case-insensitive relative name. Personal shortcuts replace common shortcuts
with the same display name. Physical snapshot paths remain available for edits
and launch. The 24-entry folder menu keeps its scrolling and, on overflow, its
More action opens every physical folder contributing to that group, so personal
entries remain reachable. This applies the fx-acc-round4 Amendment 1 policy;
Microsoft's [CSIDL reference](https://learn.microsoft.com/en-us/windows/win32/shell/csidl)
distinguishes the common and personal Programs directories. It is a modern API
reference, not evidence that Windows 98 used its example XP paths.
Labels are sorted; activation reads the link again on the worker. No temporary
file, command interpreter or v2 single-argument conversion is used.

`apps/libdeskui/v3.h` is the f5-10/f5-19 user-mode handoff. `du3_request` validates
outgoing payloads and returns a request token; `du3_next` validates server events.
`du3_notify` sends DAMAGE, SCROLL, TEXT_CARET, SOUND, ACCESS_PUBLISH and
foreground MENU notices with request token zero and no RESULT. USER uses it
for calls that already have no result waiter: a long unpacking loop can paint
progress without consuming a queue of renderer acknowledgements. No input is
retrieved and no UI-progress PONG is implied. Other requests, including window
creation, mode changes and GL PRESENT, keep their matching replies. See
[fx-instmore evidence and sources](../validation/fx-instmore.md).
A PING requires an explicit `du3_ui_progress` after the guest UI makes progress;
a transport thread must not reply for a frozen guest task. Native toolkit
windows still use their existing implementation and wire versions.

V3 wire rules, relative to the 16-byte envelope above:

| Message | Payload | Direction and attachment |
| --- | --- | --- |
| HELLO | empty; request/window/generation all zero | client; no fd |
| CREATE_WINDOW | style, owner id/generation, physical x/y, logical w/h, scale, title byte count + UTF-8 | client; one XRGB8888 surface fd |
| DAMAGE | logical source x/y/w/h | client; no fd |
| RESIZE (64) | logical w/h, configure serial | client; one replacement surface fd |
| PLACE (65) | physical x/y, logical w/h, scale, show (normal/minimized/hidden), style | client; no fd |
| SET_TITLE | count + UTF-8 | client; no fd |
| SET_CURSOR | shape, custom id (0 builtin, 1–4 cached), signed ShowCursor count | client; no fd |
| CURSOR_BITMAP (66) | id, hotspot x/y | client; one 32×32 surface, ARGB in the source pixels |
| CURSOR_FILE (102) | id 1–4, file bytes 1–1 MiB, viewport 1–64 px | client; one 256-wide surface holding the whole CUR/ANI file, decoded and animated by the desktop (WM-21, `docs/design/pointer-schemes.md`) |
| POINTER (67) | capture/clip/relative/hidden flags, logical client clip x/y/w/h | client; no fd |
| WARP (68) | signed logical client x/y | focused process only; no synthetic raw motion |
| LEASE (69) | request/release, logical w/h, depth | focused window; no fd |
| RESULT (70) | request opcode, signed negative errno or zero | server; envelope request matches client token |
| ACTIVATE (71) | keyboard focus, application activation | server event, or client activation request |
| LEASE_EVENT (72) | state, lease generation, logical w/h/depth | server; 0 toggle request, 1 active, 3 revoked |
| RELATIVE_EVENT (73) | original 40-byte input record | server; raw kernel counts before acceleration/clipping |
| CRASH (74) | exception code, address, module byte count + UTF-8 | client; authenticated sender PID only |
| RESTART (75) | ExitWindowsEx flags | client; confirmation before service callback |
| POINTER_STATE (76) | current pointer flags (zero releases capture/clip) | server |
| WINDOW_ORDER (77) | flags (Z=1, OWNER=2), insert-after id or sentinel, its generation, owner id, owner generation | client; no fd; ids name only the sender's own windows |
| CONFIGURE | logical w/h, scale, serial, physical client x/y, show, style | server |
| KEY/MOTION/BUTTON | 40-byte input record | server; ordinary motion uses logical client coordinates |
| PING/PONG | UI-progress token | either direction |
| CLOSE / CLOSE_REQUEST / CLOSED | empty | client / server / server |

WINDOW_ORDER (f5-10A amendment 1, item 2) is additive: v1/v2.1 and every
earlier v3 opcode keep their values and frames. Z places the window directly
below the named sibling (`hWndInsertAfter` precedes it), or uses the sentinels
TOP 0, BOTTOM 0xffffffff, TOPMOST 0xfffffffe, NOTOPMOST 0xfffffffd, whose
generation must be zero. Following Microsoft `SetWindowPos`, a window inserted
behind a topmost window joins the topmost band, and a window leaving it takes
its owners and owned windows along; owned windows stay above their owner and
inherit a topmost owner's band. OWNER sets (or clears with zero/zero) the owner
of a top-level window; cycles, self-reference and clearing a modal window's
owner return -EINVAL, unknown or stale ids -ENOENT. Unselected fields must be
zero; violations are protocol errors that drop the connection.

All scalars are 32-bit little-endian, including signed two's-complement fields;
input timestamps keep their existing low/high halves. Reserved header bytes,
trailing bytes, descriptor slots and message reserved fields must be zero.
Dimensions are 1–2048 logical pixels; scale is 1–3; position is bounded to
±8192 physical pixels. Native surface allocation/stride limits remain in force.
Window ids are client-local 1–16, with nonzero generations increasing without
wrap or reuse within a transport. The existing 16 desktop slots include transport
anchors, so a single v3 transport can own at most 15 simultaneous windows.
This bounded capacity is not a claim of unrestricted Win32 window counts.

Creation queues CONFIGURE, RESULT and activation in that order. PLACE queues a
new CONFIGURE before its RESULT. RESIZE accepts only the latest nonzero serial,
queues RESULT before releasing the old server mapping/fd, and rejects duplicate
or superseded commits with ENOENT. The client keeps its old backing until RESULT.
An owner must already exist on the same transport; the immutable relationship
cannot form a cycle. Topmost windows stay above ordinary windows; owned windows
stay above their owner, and internal system dialogs stay above both groups.
Only modal owned windows redirect activation. Tool/owned/hidden windows do not
get their own task button or Alt+Tab entry. Overlapped windows use the existing
interactive resize path; popups have no frame, shadow or caption hit targets.

fx-q3tab (trial upd12r, `games.q3.keys`): the desktop never activates or shows
a window its program hid (PLACE show 2, `minimized==2`). Only the program's
own ShowWindow shows it. Sources: Wine 10.0 `dlls/win32u/window.c`
`can_activate_window` (requires `WS_VISIBLE`, not `WS_DISABLED`) and
`activate_other_window` (owner first, then the next activatable window in
z-order); Wine 10.0 `dlls/user32/win.c` `SwitchToThisWindow` (restores only an
`IsIconic` window, otherwise `BringWindowToTop`; activation calls no
ShowWindow); Raymond Chen, "Which windows appear in the Alt+Tab list?"
(<https://devblogs.microsoft.com/oldnewthing/20071008-00/?p=24863>: only
visible windows, walked to the root owner and back down the visible last
active popup chain; `WS_EX_TOOLWINDOW` counts as invisible); ReactOS
`win32ss/user/user32/controls/appswitch.c` `IsAltTabWindow` (the same rule);
Microsoft, "The Taskbar", Managing Taskbar Buttons
(<https://learn.microsoft.com/en-us/windows/win32/shell/taskbar>).
Every desktop path that brings a window back ends in `desk_minimize`, which
returns at once for a hidden window; Switch To (`desk_task_switch`, the Tasks
window and the self-test) answers `-EACCES` and records
`[desktop] switch refused pid=<pid> window=<id> reason=hidden`; Undo Minimize
All and an owner's restore undo only the iconic state they gave. The
switcher, Alt+Esc, Alt+F6, the next window after a deactivation
(`desk_next_window`), the program's own activation (`DESK_V3_ACTIVATE`
refuses a hidden window) and the fx-alttab lease minimise/restore already
skipped hidden windows. The window list (`WINDOW_INFO`) and the self-test's
WINDOW observation mark a hidden window `DESK_WINDOW_HIDDEN` (32) /
`DESK_AT_WINDOW_HIDDEN` (128), with `MINIMIZED` still set. Alt+Tab from a
full-screen game is unchanged (fx-acc27, fx-alttab): the game is deactivated,
its lease revoked and its full-screen window minimised; with no other task the
desktop is the destination, otherwise the switcher lists the other tasks;
the game's hidden windows are never listed.

The lease callback is a transaction boundary. Mode choice prefers an exact
listed geometry/depth, then an integer multiple at 16/32 bpp, then the smallest
suitable listed mode. Failed acquisition leaves desktop presentation enabled.
Revocation precedes focus loss, menus, modal dialogs, hot keys or disconnect;
failed revocation keeps composition paused and is retried. Reacquisition uses a
new generation and the retained logical mode. The kernel adapter must guarantee
synchronous cancellation and mode restoration, including holder death. The
checked-out ABI cannot supply that adapter yet: no working exclusive scanout,
mode switch or two-second hardware recovery is claimed here.

The native adapter symbols are `ciuki_win32_presenter_lease`,
`ciuki_win32_shell_launch`, `ciuki_win32_shell_restart`,
`ciuki_win32_uninstall_list` and `ciuki_win32_uninstall_run`.
Their weak default implementations return ENOSYS, rather than successful fake
results. f5-07A supplies authorized HKLM/HKCU enumeration and selected-key launch;
f5-07B/f5-15 supply session shutdown, hive commit, WININIT and RunOnce restart
processing. The Control Panel never edits hives or expands UninstallString into
a shell command. The bounded command decoder preserves the argument tail and
requires an explicit absolute executable path; ambiguous unquoted paths fail.

Final compatibility checks used Microsoft's optional `lpWindowName` in
[CreateWindowEx](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-createwindowexw)
and the [surface damage coordinate distinction](https://wayland.freedesktop.org/docs/html/apa.html#protocol-spec-wl_surface).
V3 accepts empty captions as well as valid UTF-8 captions up to 63 bytes; native
caption constraints remain unchanged. During an outstanding resize, source
DAMAGE is mapped outwards through the retained backing's actual stretch ratio.
The host test compares the incremental result with a complete redraw.

V3 CLOSE_ACK carries one disposition word (0 decline, 1 defer), scoped to its
window. A frame-close request does not start the native process-wide timeout:
closing one top-level window cannot terminate its siblings. Explicit End Task
uses the authenticated host PID and the existing termination authority, and
works independently of guest UI progress. (G3: End Task first asks the
program to close; the termination is the End Task button of "This program is
not responding", offered at once for a window already closing or not
responding.) Legacy Task Manager window lists
retain their v2 ASCII schema; only non-ASCII code points are replaced by `?`
in that legacy view, while v3 captions remain intact. Empty captions use
`Windows program` there. Lease release is idempotent, regrant notification
precedes activation, and applying a clip immediately confines the current
pointer without manufacturing a raw motion event.

fx-taskmgr: native main and owned CREATE_WINDOW/SET_TITLE captions share the
validated UTF-8 encoding and the 63-byte limit. Legacy window-list captions
keep the ASCII projection above. The desktop captures an immutable list of up
to DESK_CLIENT_SLOTS rows, streams it through its bounded transmit ring and
discards an unsent tail on retry/disconnect. Task Manager assembles distinct
rows for the entire advertised capacity before publishing a list. All native
Task Manager launch routes, including resolved shortcuts, reuse its
launch-bound connection, restore/unshade its window and focus it. Repeated
requests during spawn admission acknowledge that existing launch without
creating another child or deferring a second completion.

Native adapter signatures (strong definitions replace the failing defaults):

```c
int ciuki_win32_presenter_lease(uint32_t pid, int acquire, int hardware_mode,
    uint32_t logical_w, uint32_t logical_h, uint32_t bpp, uint32_t generation);
int ciuki_win32_shell_launch(const struct desk_launch_record *record);
int ciuki_win32_shell_restart(uint32_t requesting_pid, uint32_t flags);
int ciuki_win32_uninstall_list(struct desk_uninstall_entry *out, unsigned capacity);
int ciuki_win32_uninstall_run(const char *key);
```

Presenter success is zero; failure is negative errno and must leave the previous
lease/mode intact. For release, hardware_mode is zero and the generation/owner
still identify the revoked lease, including after a channel disconnect.
Launch returns zero or a positive accepted PID on success, negative errno on
failure. Restart and uninstall_run return zero on success, negative errno on
failure. The listing returns a count up to capacity, or negative errno;
keys identify HKLM/HKCU entries, not an executable string supplied by the UI.
The service must re-resolve and authorize the key before starting its command.
Shell launches run on the sleeping worker; the UI sees only queued acceptance
and a later failure dialog. Native `/Programs` launches follow the same rule
(fx-8): the input thread creates the window channel and client slot, a
launcher worker calls `ciuki_spawn`, and the next service turn binds the PID
or reports the failure to the launch's origin (Run, Games, AutoPlay, a
client's deferred `TASK_RESULT`, else a notification). The AppStarting cursor
shows from the click while the process is created and until its first frame
or 5 s after creation, as Windows' startup feedback does
([STARTUPINFO, STARTF_FORCEONFEEDBACK](https://learn.microsoft.com/en-us/windows/win32/api/processthreadsapi/ns-processthreadsapi-startupinfoa)).
Gate scenarios keep the synchronous spawn. A spawn's channel is neither read
nor polled before its PID is bound. Restart confirmation is UI-only; its adapter owns
the separate service transaction and must not perform a machine reboot.

## Tray: keyboard-language indicator and power meter (2026-10-24)

Research. The Windows 98 input-locale indicator (internat.exe) is a small
box in the notification area showing the two-letter code of the current input
locale (mixed case, for example "En"), white on blue; a left click lists the
installed locales to switch, and the Keyboard control panel's Language tab
holds the settings and the "Enable indicator on taskbar" option. Sources found
(no Microsoft KB was reachable; the Resource Kit book has no description of
the indicator): Sony support article S500012595
(https://www.sony.co.th/en/electronics/support/articles/S500012595),
https://people.cs.umu.se/hegner/Misc/Windowskb/windowsse2.html (blue
rectangle, text changes on the switch hotkey) and
https://forums.anandtech.com/threads/what-is-internat-exe-in-windows-98-me.592487.
The power meter is a battery gauge and only exists on machines with a battery.

Decision. The indicator is a navy (0x000080) box with a light edge, exactly one
tray slot (16 px, same vertical centre as the other icons), carrying "En" or
"It" in white, centred, bold when it fits in the slot and regular otherwise
(Inter 12 bold "En" is 14 px). Mixed case follows Windows 98 and keeps the
code inside 16 px. The click still toggles the two layouts (there are only
two); the hit-rect is the drawn box. The power icon is shown only when a
battery record exists (present != 0) and the "Show power meter" option is on
(`desk_shell_power_shown`, shared by tray geometry and painting); an unknown
AC state draws no glyph instead of "?".

## Visual audit, group E (2026-10-24)

Reference: the Windows 98 Resource Kit's descriptions of the Shut Down
Windows dialog, drive Properties (General tab with used/free space swatches
and pie chart), Task Manager-class list headers and Start menu program groups
(folder icon). Decisions, CiukiOS naming and Tango/Ciuki artwork throughout:

- Shut Down CiukiOS: computer icon, "What do you want CiukiOS to do?" and a
  radio group (Stand by only where qualified, Shut down, Restart), OK /
  Cancel / Help. "Restart in MS-DOS mode" is not offered: CiukiOS has no
  real-mode restart. Arrow keys, B/S/R, Enter and Esc work; OK performs the
  selected action through the same session path as the former buttons.
  (Superseded on 2026-10-29 by fx-dosmode: "Restart in MS-DOS mode", key M,
  starts the exclusive CiukiDOS session; still no real-mode restart.)
- Drive Properties General page: drive icon with the label edit, Type and
  File system, Used and Free space rows with coloured swatches, bytes and MB
  columns, Capacity, the 3D pie with its "Drive C" caption and Disk Cleanup.
- Start menu: it opens below the protruding Ciuki orb; program groups
  (System Tools, Accessories, Games, Developer, Programs folders) use the
  folder icon.
- Close-program texts use the product name ("CiukiOS cannot shut down this
  program automatically").
- Log Viewer wraps long lines by default (View > Word Wrap toggles the
  horizontal scrolling mode); CiukIDE has an icon toolbar with tooltips,
  captioned panes and a tabbed status bar.
