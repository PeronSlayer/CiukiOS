# fx-smallfix — three owner-reported defects of 2026-11-17

1. CiukiOS Update window: "Restart now" (apps/accessories/update_view.c restart() -> update_gui.c update_restart sends
   DESK_LAUNCH "restart") only closes the window and does not restart, while the update notification's "Restart now"
   (apps/desktop/shell_notify.h SH_NOTIFY_UPDATE -> d->sh.want_power=1) works. Desktop admission: apps/desktop/client.c
   ~line 1554 `desk_update_restart(c->application, ...)`. Find the real reason (application name, admission chain, the
   TASK_RESULT ignored by the window), make both paths the same orderly restart, and make the window report a refusal.
2. `ciuki-stop <pid>` from an administrator SSH session on a process of the same user in the console session answers
   "Not owner": an administrator must be able to end any user process (Windows XP taskkill /F semantics; keep SYSTEM and
   protected processes protected). Find the kernel/tool check and fix it with the security model (apps/accounts,
   kernel roles, docs/design user-security-contract).
3. Alt+F4 on a full-screen Win32 game (Quake III, lease active) did nothing: check that Alt+F4 reaches the foreground
   leased window as WM_SYSKEYDOWN/WM_SYSCOMMAND SC_CLOSE as on Windows, and that the window manager's close works while
   a full-screen lease is active.
Host tests for each (fail on old code). No QEMU, no image builds, no commits. Report: build/codex/fx-smallfix-report.md.
