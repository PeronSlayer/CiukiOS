# Desktop service notices (fx-lowdisk)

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
continue to wait for DOS input ownership to end. Menu, drag, shell-dialog
and in-flight launch deferral remain intact.

An activated service notice is still unowned. The existing renderer therefore
offers its normal minimize button. Six v3 crash/restart visual pins reflect
that change only: a host-fixture control restoring old ownership reproduced
all old hashes, and pixel comparison isolates 221 (Ciuki Blue) or 290
(Platinum) changed pixels to the minimize button. No other visual is changed.

## Activation audit

All production `desk_focus()` callers under `apps/desktop/` are classified
below by enclosing function. Native/Win32 clients' own CREATE/ACTIVATE
requests are recorded separately: this change governs desktop service
windows, not a new foreground-lock implementation for the public USER API.

| File / caller(s) | Foreground policy and reason |
| --- | --- |
| `input.c`: `desk_geometry_begin`, `input` (modal redirection, right button, left button) | Explicit move/resize or pointer activation; may focus. |
| `client.c`: `desk_drop_client` (clear, successor) | Selects a successor if the destroyed window held focus, or no window has focus. Removing an unactivated service notice preserves even desktop/menu input; never replaces another window's focus. |
| `client.c`: `desk_receive` / CREATE_WINDOW | Application-created native window; existing application launch behavior. |
| `client.c`: `desk_minimize` (modal target, restore, successor), `desk_minimize_all`, `desk_arrange_undo` | User window-management commands; may restore/change focus. |
| `client.c`: `session_escalate`, `desk_user_close`, `session_step` | End Task / user-requested close or session shutdown; existing modal save/end-task interaction. |
| `client.c`: `desk_task_switch` | Explicit task-switch request; may focus. |
| `client.c`: `desk_power_cancel` | Restores the focus saved before the shutdown/session interaction. |
| `client.c`: `desk_v3_receive` (CREATE, hide successor, owned-modal redirect, ACTIVATE, deactivate successor) | Win32/native v3 application window requests; existing USER behavior, outside service-notice scope. CRASH/RESTART messages now use service notices. |
| `shell.c`: `desk_menu_open`, `desk_menu_close` | User menu owns input temporarily, then restores the saved focus. |
| `shell.c`: `act` (address, task focus/zoom/close/properties) | Explicit menu commands; may focus. |
| `shell.c`: `desktop_icon_rename_begin` | User renaming a desktop item; desktop takes input. |
| `shell.c`: `dnd_finish`, `dnd_commit`, `dnd_tick` | User drag/drop, menu restoration, hover-to-raise during a drag; may focus. |
| `shell.c`: `switcher_finish` | Explicit Alt+Tab selection; may focus. |
| `shell.c`: `internal_open` (existing window, new window) | Explicit `desk_internal_open` retains activation. `desk_internal_notice` never activates over an existing foreground window; unowned, lower stack band and timed taskbar attention. |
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
| `autoplay.c`: `desk_autoplay_service`, launch/save failure paths | Prompt and errors use service notices. Windowed DOS focus no longer suppresses prompt presentation; it still prevents an automatic launch. |
| `desktop.c`: media-check, self-test, shortcut-edit/launch completions | Service notices; delayed service results do not activate. |
| `client.c`: `desk_display_start_recover`, `desk_launch_completed`, `desk_w32_fault_dialog`, CRASH/RESTART dispatch | Service notices; unrelated programs retain input. The Run result helper keeps a modal error when Run itself is still foreground. |
| `win32_native.c`: restart request, restart progress, launch errors | Service notices. The request no longer releases an unrelated foreground pointer/lease. Confirmed restart retains its existing shutdown behavior. |
| `shell.c`: battery alarms; `recovery.c`: queued dialogs | Service notices. Recovery balloons remain nonactivating. |
| `folder.c`: worker transfer/completion/error/kept-file reports | Service notices. Synchronous command errors, delete/empty confirmations and shortcut wizard retain their user-action modal behavior. |
| `run_ui.inc`: browse completion, late Run result | Background results preserve focus; the current Run command's modal error retains activation. |
| `desk_shell_message[_class]`, `desk_shell_confirm` other than Cleanup | Retained for direct menu, keyboard, icon, accessibility-hotkey, shutdown and DOS-mode commands. They create an owned modal dialog because the user requested the interaction. |
| `desk_shell_notify`, program balloons, notification timers | Only paint/damage/sound; never focus. Clicking balloon/tray details invokes the corresponding user-action dialog. |
| `win32_console_impl.h`: `dc_sync` | Presents a launched Win32 console application, not a system notice; retains application launch behavior. |
| Other internal windows: About, Run, Programs, game data, shortcut properties/wizard, Shutdown, End Task, shutdown progress | Explicit user command or its session-management continuation; retain activation. |
