# fx-smallfix: three owner-reported defects (2026-11-17)

## 1. CiukiOS Update window: "Restart now" only closed the window

Cause. `update_restart()` (apps/accessories/update_gui.c) built its DESK_LAUNCH
request with an empty argument field (u32 length 0). The desktop parser
(`desk_parse`, apps/desktop/protocol.c, case DESK_LAUNCH) refuses a zero-length
argument field (`!a` returns 0), so the message never reached the admission code
(`desk_update_restart`, client.c) and nothing restarted. The window ignored
the TASK_RESULT, so a refusal was also silent. The application name
("update") and the admission chain were correct; the notification path
(shell_notify.h) sets `want_power` directly and never used the wire.

Fix. `desk_launch_message()` (protocol.c/h) builds a LAUNCH request and omits an
empty argument, the form Files and the Help launcher already used; the Update
window uses it. The window records the request serial and a `message` hook
reports a non-zero DESK_TASK_RESULT (for example -EBUSY while the desktop is
busy) through `upd_restart_refused()` instead of staying silent. Both paths end
in the same `want_power = 1` orderly restart (programs are asked first).

Test. tests/host/desktop/update_restart_transport_test.c (run by
test_deskui.py `test_update_restart_transport`): the real request parses with
`desk_parse`, passes `desk_update_restart`, and a refusal reaches the window.

## 2. `ciuki-stop` of a console-session program: "Not owner"

Cause. `proc_terminate` (src/kernel/proc/syscalls_proc.c) refused every target in
the desktop's process group unless the caller was the desktop (EPERM, printed as
"Not owner"), even for an administrator. Programs launched in the console
session belong to that group.

Fix. An administrator caller (`security_device_admin`) may end any member of the
desktop group except the desktop itself, with Windows XP `taskkill /F`
semantics. SYSTEM targets stay refused for non-SYSTEM callers by the existing
check, PID 1 and the desktop stay protected, standard users keep needing
the same credential, and the authority-descriptor rule (a delegate never ends
its owner's group) is unchanged.

Test. tests/host/proc/proc_test.c: an administrator ends a desktop-group program
without an authority descriptor and is refused for the desktop itself.

## 3. Alt+F4 on a full-screen Win32 game (lease active)

Findings. With the lease holder focused, Alt+F4 already reaches the program:
`desk_shell_key` consumes the chord, `desk_user_close` sends CLOSE_REQUEST and
user32 (desktop.c) posts WM_SYSCOMMAND SC_CLOSE, which DefWindowProc turns into
WM_CLOSE (as Windows does for a program that does not handle F4 itself). Two
defects were found in the lease case and fixed.

* If the focus is not on the lease holder, Alt+F4 opened the desktop's Shut Down
  dialog instead, invisible under the lease. It now targets the lease holder
  window (apps/desktop/shell.c, DU_KEY_F4 branch).
* The second Alt+F4 (program prompt or hang) opens End Task; the test pins that
  the dialog opens above a released lease.

Test. tests/host/desktop/v3_test.c (fx-smallfix block): lease held, focus on the
holder and focus lost; one CLOSE_REQUEST, and the second Alt+F4 shows End Task
with the lease released. The focus-lost variant fails on the old code.

Not verifiable on the host: the game's own handling of WM_CLOSE and the real
lease timing; see the report.

Sources: Windows XP taskkill /F; Windows 9x/NT DefWindowProc WM_SYSCOMMAND
SC_CLOSE (Wine win32u/defwnd.c); repository code cited above.
