# Desktop service notices (fx-lowdisk)

## Foreground-lock second review

SELFTEST launch provenance must retain the CLIENT reply contract: native
and Terminal launches reply on worker completion to the same PID/channel,
and shell-open carries both the provenance and the deferred reply through
the links worker. Fixture provenance must survive even without a foreground
grant, so the self-test does not mistake its own child for a user session.
During destruction, remove a system-modal dialog's modal eligibility before
restoring its retained drawable; otherwise owner redirection selects the
closing dialog again and the fallback deactivation revokes the lease.

[Microsoft FLASHWINFO](https://learn.microsoft.com/en-us/windows/win32/api/winuser/ns-winuser-flashwinfo)
defines separate caption/taskbar flags, a finite count, a millisecond period,
STOP restoration, TIMER until STOP, and TIMERNOFG until foreground activation.
Use the desktop's clock and wake deadlines, independent of the application's
message pump. Keep explicit flashing separate from foreground-refusal
attention, so another refused activation cannot cancel TIMER or mask its
off phase with a second highlight. The explicit request owns that cadence.
Zero timeout uses the current caret blink interval (including its disabled value). Preserve
the original four-byte FlashWindow inversion request; extend DESK_V3_FLASH
with a twelve-byte flags/count/timeout request and a previous-caption-state
result. USER's FlashWindow uses an eight-byte invert/zero request with the
same state reply, so a preceding Ex timer cannot leave its return value
dependent on a stale client cache. Four-byte clients retain their original
zero-status reply. A finite count is a count of complete on/off cycles;
TIMER ignores that count, and TIMERNOFG cancels on activation (including a request for an
already foreground window). STOP clears pending attention and restores the
actual active/inactive presentation. Caption-only flashing must not flash
the taskbar, and tray-only flashing must not change the caption or focus.

The researched upstream [Wine NtUserFlashWindowEx](https://github.com/wine-mirror/wine/blob/master/dlls/win32u/window.c)
is explicitly a semi-stub: it forwards the full FLASHWINFO to its driver,
but its USER portion does not implement the complete timer/count contract.
Its [USER tests](https://github.com/wine-mirror/wine/blob/master/dlls/user32/tests/win.c)
cover validation and caption state. Microsoft supplies the timer semantics;
do not describe Wine's partial implementation as full conformance evidence.
No Wine code is copied or vendored.

## Fullscreen foreground protection (fx-fglock)

Research and implementation decision, 2026-12-03. The existing desktop
foreground arbiter already implements the conditions in
[SetForegroundWindow](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-setforegroundwindow),
[AllowSetForegroundWindow](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-allowsetforegroundwindow)
and [LockSetForegroundWindow](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-locksetforegroundwindow).
Keep its process ancestry, input, menus, launch grants and explicit Alt/click
unlock rules. Keep the 200000 ms default and the registry mirror;
[SystemParametersInfo](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-systemparametersinfoa)
defines the timeout relative to user input and permits zero to disable that
timeout. [Microsoft Q97925](https://ftp.zx.net.nz/pub/Patches/ftp.microsoft.com/MISC/KB/en-us/97/925.HTM)
explicitly documents the Windows 98 restriction and zero-timeout setting.
[FlashWindowEx](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-flashwindowex)
requests attention without activation. Wine 10.0's
[USER window implementation](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/user32/win.c)
still stubs Allow/Lock; its behavior is not an oracle for these restrictions.

The read-only Windows 98 Resource Kit extraction, `wrkc25_3.htm`
(Configuring MS-DOS-based Applications), documents application-specific PIF
settings and foreground/background priorities. `wrkappg_2.htm` (General
Keyboard Shortcuts) documents Alt+Tab switching and Ctrl+Esc opening Start.
Neither supplies the Win32 foreground-lock algorithm; use Microsoft's API
and historical KB documentation for that algorithm, rather than NTVDM rules.

The owner's stronger fullscreen requirement applies before the ordinary
timeout and launch-grant exceptions: another process's programmatic request
cannot displace an active display lease or DOS fullscreen owner, even after
idle timeout or with the timeout set to zero. User shell actions still use
the existing direct focus path; the owner can release its own lease or
explicitly hand focus to another process through SetForegroundWindow or
AllowSetForegroundWindow (including ASFW_ANY, with its normal input expiry).
The kernel's creation ancestry also preserves the owning launcher's handoff
to a game process it starts; unrelated launch grants do not establish that
relationship.
Keep
unrelated topmost windows, popups and notifications below the exclusive
application, including windows that existed before its lease was granted.
Reconcile stacking at grant/regrant and when an overlay is destroyed, so
direct presentation resumes even when focus already belongs to the drawable.
System-modal dialogs are the exception: carry DS_SYSMODAL
explicitly, display them through retained-lease composition, and return to
the drawable when they close. Microsoft
[MessageBox](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-messageboxa)
distinguishes MB_SYSTEMMODAL from an ordinary notification or MB_TOPMOST.

Area-test requests remain pending, without consuming their durable run ID,
while an exclusive owner or a user-started game/session is live. Use launch
identity and graphics/session state, never private game names or titles.
External Win32/DOS launches are conservatively considered interactive
sessions, since their executable identity alone cannot establish whether
they are a game. Log the blocking PID/reason only when it changes. Check
again before starting the driver and before each driver-requested launch;
its privileged test controls never grant foreground over an exclusive owner.


Research and implementation decision, 2026-10-30. Read with
[low-resource-warnings.md](low-resource-warnings.md).

Microsoft's Windows 98 Resource Kit, chapter 10, “Using Disk Cleanup”,
`build/rskt/wrkc10_5.htm` in the lead's read-only extraction, describes a
system allocation-triggered notification that offers Disk Cleanup. It gives
a capacity-dependent 25–65 MB range, one low-space warning per session and
further warnings for failed allocations on a full drive. It does not name
the executable hosting the notification or establish its activation policy.
[Microsoft KB Q191824, preserved original article](https://www.betaarchive.com/wiki/index.php/Microsoft_KB_Archive/191824)
supplies the capacity bins: 10% through 512 MiB, then 5%, 2.5%, 1.2%,
0.6%, 0.3%, 0.2%, 0.1% through 1, 2, 4, 8, 16, 32 GiB and above.
The existing `lr_disk_threshold()` already implements these bins, including
about 51 MiB on the acceptance image. Retain them; a lower small-volume
threshold would contradict the researched Windows 98 behavior. Keep the
existing Ciuki episode/hysteresis policy from the preceding contract.

[Microsoft KB Q97925](https://ftp.zx.net.nz/pub/Patches/ftp.microsoft.com/MISC/KB/en-us/97/925.HTM)
explicitly records Windows 98's foreground restrictions and foreground-lock
setting. [Microsoft SetForegroundWindow documentation](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-setforegroundwindow)
describes input ownership and taskbar flashing when another window owns
the foreground. Its current requirements target newer Windows versions;
Q97925 supplies the historical qualification. Neither source proves that
Windows 98's specific disk warning never activates. The directive explicitly
requires that stronger policy for Ciuki service notices: retain foreground
input until a user activates the notice, without an idle-time exception.

Implementation: a distinct service-notice creation path leaves the current
window, held keys, pointer capture and fullscreen lease alone. Such notices
are unowned windows below the foreground window, with their own flashing
taskbar button. User activation clears attention and raises the notice.
Messages keep their existing placement relative to the foreground window;
that placement does not create modal ownership.
Direct user-action messages remain owned modal dialogs. Balloons only
activate a dialog when the user clicks them. AutoPlay can present a prompt
behind a windowed DOS Box or another application, while automatic launches
wait for DOS input ownership and exclusive display use to end. Menu, drag, shell-dialog
and in-flight launch deferral remain intact.

An activated service notice is still unowned. The existing renderer therefore
offers its normal minimize button. Six v3 crash/restart visual pins reflect
that change only: a host-fixture control restoring old ownership reproduced
all old hashes, and pixel comparison isolates 221 (Ciuki Blue) or 290
(Platinum) changed pixels to the minimize button. No other visual is changed.

## Amendment 1: asynchronous ownership

Round 2 decision, 2026-10-30: Microsoft's Q97925 and SetForegroundWindow
rules above distinguish presentation from permission to activate. Checking
only when AutoPlay submits a launch cannot protect an exclusive session
entered before CREATE arrives. Keep remembered actions pending during DOS
fullscreen or an exclusive display lease, and retain AutoPlay provenance
through native spawn and Win32 worker/transport handoff. Check that provenance
again at CREATE, show and activation; a late window requests taskbar attention
without releasing the foreground application's input or lease. Console
enumeration waits during exclusive display use so its asynchronous creation
cannot bypass that rule.

Service messages wait in a bounded FIFO while the singleton message window
is occupied. Enqueueing changes neither its text nor its confirmation/crash/
restart state. Each queued entry retains its own optional dialog action and
details, installed only on presentation. Delivery runs on the next shell
service turn after closure, outside close/answer callbacks. The queue has
16 entries; overflow is diagnosed and the incoming notice is discarded
without touching an existing dialog. No new panic path is used.

## AutoPlay: from the media event to the prompt (fx-animfluid round 4)

Windows 98 AutoRun acts on the drive's insertion notification and reads only
`Autorun.inf` (Microsoft Learn, "Creating an AutoRun-enabled CD-ROM
Application": the drive's drivers "detect when a user inserts a compact disc
and notify the system"; "Enabling and Disabling AutoRun": the foreground
window is asked with "QueryCancelAutoPlay", SHIFT suppresses it). The prompt
of CiukiOS keeps its input rules (this document) and separates the worker's
disc reads from them:

- The probe of a new volume is submitted as soon as the desktop observes it:
  before the first presented frame of a session, and while a menu, a dialog,
  a drag or a starting program owns the input. It waits only for a
  full-screen program or a display lease (`probe_deferred`).
- The prompt, and a remembered action, wait for the first presented frame and
  for the input (`input_owner`); the reason is kept (`held`). Since
  fx-animfluid round 5 (lead decision 2026-11-22) a starting program no longer
  owns the input for AutoPlay: the 5 s launch-feedback hold (`launching`)
  is gone, as Windows asks only the foreground window. The prompt opens as a
  non-activating notice; the starting program's window still takes the focus
  when it appears. Sources (fetched 2026-11-22): Microsoft Learn, "Enabling
  and Disabling AutoRun"
  (https://learn.microsoft.com/en-us/windows/win32/shell/autoplay-reg: the
  "QueryCancelAutoPlay" message goes to the foreground window, which may
  cancel) and "Creating an AutoRun-enabled CD-ROM Application"
  (https://learn.microsoft.com/en-us/windows/win32/shell/autoplay). Nothing
  there delays AutoRun for a program that is still starting.
- The prompt's `[desktop] first-frame name=AutoPlay` record counts from the
  media event: the later of the volume's first observation and the desktop's
  first frame (before round 4 it counted from the last key or click, which
  has nothing to do with the disc).
- `[desktop] autoplay timing <prompt|saved> seen_ms= wait_ms= probe_ms=
  pref_ms= held_ms= held= event_ms=`: observation to now, observation to the
  probe's start, the worker's disc and registry reads, how long the ready
  result waited and why (`first-frame`, `menu`, `shell-window`,
  `dos-window`, `command`, `move`, `flyout`, `switcher`, `fullscreen`,
  `lease`, `window`, `none`), and the delay a user can perceive.

## Acceptance checkpoints

Acceptance follow-up, 2026-11-04: Q191824 permits cancelling the low-space
warning; the Resource Kit distinguishes it from allocation failures on a full
volume. The runner may cancel only the canonical Low disk space warning after
successful VM cleanup. Out of memory and Out of disk space remain blocking
failures. Notice records survive program return and passing desktop screenshots.
The colour heuristic checks shell layout; it cannot establish dialog closure.
The shell emits `message-closed` from actual message destruction and
`notify-closed` on Esc, pointer dismissal, expiry, cancellation or replacement
of an active balloon. Replacement records closure before the next open record.
The runner pairs each close with a preceding, unambiguous open from the same
desktop task, kind, icon, title and body in the same boot. Only that pair retires
a warning; an Esc request without acknowledgment times out. Unexpected errors
remain blocking even when later closed. A failed checkpoint in the multi-game
case remains failed while later games continue. Images predating these close
records cannot establish successful dismissal and need updated desktop code.

## Delete confirmation fixture (integ26-lowres)

The notice replay must provide an existing desktop file before requesting
Delete. The Windows 98 Resource Kit, chapter 10, “Managing the Recycle Bin
to Free Disk Space” (`wrkc10_5.htm`), describes deletion of existing files;
[Microsoft's SHFILEOPSTRUCT documentation](https://learn.microsoft.com/en-us/windows/win32/api/shellapi/ns-shellapi-shfileopstructa)
describes the source paths and confirmation flags. Neither establishes a
requirement to confirm deletion of a nonexistent source. After fx-deskstall,
capture accepts the replay's path, but `item_validate()` gets `-ENOENT` (-2)
from its empty VFS. Fix the fixture with a listed file and matching metadata,
then retain the existing Yes/No and queued-notice assertions. Production
validation remains appropriate for this case.

## Activation audit

All production `desk_focus()` callers under `apps/desktop/` are classified
below by enclosing function. Native/Win32 clients' own CREATE/ACTIVATE
requests are recorded separately: AutoPlay provenance guards asynchronous
CREATE/ACTIVATE/PLACE; other public USER API behavior retains its policy.

| File / caller(s) | Foreground policy and reason |
| --- | --- |
| `input.c`: `desk_geometry_begin`, `input` (modal redirection, right button, left button) | Explicit move/resize or pointer activation; may focus. |
| `client.c`: `desk_drop_client` (clear, successor) | Selects a successor if the destroyed window held focus, or no window has focus. Removing an unactivated service notice preserves even desktop/menu input; never replaces another window's focus. |
| `client.c`: `desk_receive` / CREATE_WINDOW | Native launch origin is bound when its slot is reserved, before asynchronous spawn. Late AutoPlay CREATE uses background placement and attention during another process's DOS fullscreen or display lease; it never sends activation or changes saved menu focus. Other launches retain existing behavior. |
| `client.c`: `desk_minimize` (modal target, restore, successor), `desk_minimize_all`, `desk_arrange_undo` | User window-management commands; may restore/change focus. |
| `client.c`: `session_escalate`, `desk_user_close`, `session_step` | End Task / user-requested close or session shutdown; existing modal save/end-task interaction. |
| `client.c`: `desk_task_switch` | Explicit task-switch request; may focus. |
| `client.c`: `desk_power_cancel` | Restores the focus saved before the shutdown/session interaction. |
| `client.c`: `desk_v3_receive` (CREATE, hide successor, owned-modal redirect, ACTIVATE, deactivate successor) | AutoPlay origin is copied from the authenticated transport to every created window. CREATE and ACTIVATE recheck exclusive ownership; PLACE cannot activate a late modal AutoPlay window over the exclusive owner. Other USER behavior is retained. CRASH/RESTART state is queued with its notice instead of overwriting the active dialog. |
| `shell.c`: `desk_menu_open`, `desk_menu_close` | User menu owns input temporarily, then restores the saved focus. |
| `shell.c`: `act` (address, task focus/zoom/close/properties) | Explicit menu commands; may focus. |
| `shell.c`: `desktop_icon_rename_begin` | User renaming a desktop item; desktop takes input. |
| `shell.c`: `dnd_finish`, `dnd_commit`, `dnd_tick` | User drag/drop, menu restoration, hover-to-raise during a drag; may focus. |
| `shell.c`: `switcher_finish` | Explicit Alt+Tab selection; may focus. |
| `shell.c`: `internal_open` (existing window, new window) | Explicit `desk_internal_open` retains activation. `desk_internal_notice` never activates over an existing foreground window or exclusive owner; unowned, lower stack band and timed taskbar attention. Service-message entry points queue before changing any singleton data, so their presentation never replaces a live message. |
| `shell.c`: `lowres_notice` | Called only by a balloon/tray click; user activation may focus/restore the notice. |
| `shell.c`: `desk_shell_button` | User taskbar click, restore/activate; may focus. |
| `shell.c`: `taskbar_set`, `taskbar_blur`, `taskbar_keys` | Explicit taskbar keyboard navigation and saved-focus restoration; may focus. |
| `shell.c`: `desk_shell_key` (Close Program, Alt+F6, Alt+Esc) | User keyboard commands; may focus. |
| `folder.c`: `desk_folder_rename`, `desk_folder_shortcut_begin` | User rename/wizard command; may focus. Transfer/progress windows use `desk_internal_notice` because their first presentation can be delayed. |
| `logon.inc`: `desk_logon_open`, `desk_logon_done` | Explicit session gate and restoration; may focus. |
| `taskbar_custom.inc`: `toolbar_activate`; `shell_g18.h`: `shortcut_hotkey` | User toolbar/hotkey activation; may focus. |
| `installer_title.c`: `apply`; `installer_fixture.c`: `pages` | Acceptance/calibration automation explicitly driving installer windows; not normal desktop notices. |

Message and indirect window-creation paths:

| Path | Policy |
| --- | --- |
| `desk_shell_lowres_present` | Low space, full disk and memory: service notice plus nonactivating balloon. Fullscreen/busy deferral retained. |
| `autoplay.c`: `desk_autoplay_service`, launch/save failure paths | Prompt and errors use service notices. Windowed DOS focus permits prompt presentation; automatic launches wait. Both DOS fullscreen and an exclusive display lease defer service/automatic launch with the action retained, including the AP_READY to AP_LAUNCH_PENDING interval. |
| `desktop.c`: media-check, self-test, shortcut-edit/launch completions | Service notices; delayed service results do not activate. |
| `client.c`: `desk_display_start_recover`, `desk_launch_completed`, `desk_w32_fault_dialog`, CRASH/RESTART dispatch | Service notices; unrelated programs retain input. The Run result helper keeps a modal error when Run itself is still foreground. |
| `win32_native.c`: restart request, restart progress, launch errors | Service notices. The request no longer releases an unrelated foreground pointer/lease. Confirmed restart retains its existing shutdown behavior. |
| `shell.c`: battery alarms; `recovery.c`: queued dialogs | Service notices. Recovery balloons remain nonactivating. |
| `folder.c`: worker transfer/completion/error/kept-file reports | Service notices. Synchronous command errors, delete/empty confirmations and shortcut wizard retain their user-action modal behavior. |
| `run_ui.inc`: browse completion, late Run result | Background results preserve focus; the current Run command's modal error retains activation. |
| `desk_shell_message[_class]`, `desk_shell_confirm` other than Cleanup | Retained for direct menu, keyboard, icon, accessibility-hotkey, shutdown and DOS-mode commands. They create an owned modal dialog because the user requested the interaction. |
| `desk_shell_notify`, program balloons, notification timers | Only paint/damage/sound; never focus. Clicking balloon/tray details invokes the corresponding user-action dialog. |
| `desktop.c`: `links_thread`; `win32_launch.c`: `ciuki_win32_shell_launch_origin`; `win32_native.c`: `launch_execute`, `desk_w32_poll` | The worker's explicit request origin travels to ELF/DOS handoff and PE PID binding. Win32 transport admission waits for an in-flight AutoPlay report; a transport accepted at that boundary waits before parsing until its origin resolves. fx-areafix: every other origin-recording PE launch (the self-test's included) does not delay admission, but a transport of a PID without a record accepted while one is in flight also waits before parsing until that launch has recorded its origin. CREATE cannot race ahead of provenance. Direct-child exit clears bindings; the next AutoPlay launch also checks the process directory off-thread, reclaiming exited helper/broker children that the desktop cannot reap with waitpid. |
| `win32_console_impl.h`: `desk_console_poll` | Console enumeration retains ordinary launch behavior but waits during DOS fullscreen or an exclusive display lease. The server keeps the pending console; it is not opened and activated over the exclusive session. |
| Other internal windows: About, Run, Programs, game data, shortcut properties/wizard, Shutdown, End Task, shutdown progress | Explicit user command or its session-management continuation; retain activation. |

Service-triggered destruction and callbacks:

| Path | Effect on foreground ownership |
| --- | --- |
| `shell.c`: `message_class`, `desk_shell_notice_dialog`, `service_notice_next`, `desk_internal_closed` | Service arrivals enqueue without destruction, callback execution, shared-state mutation or successor selection. FIFO delivery occurs on a later shell turn after the user closes/answers the existing message. Ordinary user-action replacement runs the old close callbacks before installing the new data. Optional crash/restart action and details belong to each queued entry. |
| `win32_native.c`: `restart_closing_pending`, `restart_notice` kind 3 | Restart progress is created only when no message or queued notice exists; its stable window ID is recorded only after actual creation. Cancellation closes only that ID and clears the pending request. It cannot bind to or destroy a user's Delete confirmation or leave queued progress after cancellation. |
| `autoplay.c`: media update/eject, Shift cancellation | Removes only the AutoPlay prompt. An inactive prompt's removal preserves foreground input through `desk_drop_client`; an explicitly activated prompt may select its successor on closure. |
| `folder.c`: transfer completion, shortcut-picker closure | Completion drops only the operation's own progress window. Background progress removal preserves focus; closing an explicitly active progress window selects a successor. User confirmation/message windows are not reused as progress. Wizard closure is the continuation of the user's wizard command. |
| `run_ui.inc`: successful Run completion | Closes only the matching Run window, checked against its command text; a different message/confirmation is untouched. |
| `desktop.c`: launch failure/early exit; `win32_console_impl.h`: console removal | Drops the reserved transport or the exited process's own window. Background removal preserves input; destruction of the foreground application's own window may choose a successor. |
