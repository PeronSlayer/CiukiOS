# fx-sshfix — review findings on the remote logon session and the console bridge (2026-11-21)

Independent review (lead, 12:27) of commit 3a933fe23 (fx-sshcmd: CIUKI_SESSION_REMOTE, console bridge), merged in
wt/beta-img53L at 2952f725d. No blocking defect and no privilege escalation; fix every finding below completely
(owner rule: nothing half-done; owner 2026-11-21 "via ssh bisogna poter fare tutto"). Model claude-opus-5-5, effort
xhigh (kernel security). Base wt/beta-img53L (2952f725d). Worktree ~/Desktop/CiukiDEV/CiukiOS-wt-sshfix. No commits,
no QEMU, no image builds. Design: docs/design/ssh-admin.md section 5 (update it where the contract changes).
Sibling lane fx-q3stab touches src/kernel/fs/vfs.c and process exhaustion/End Task; coordinate through the report if
you meet the same code.

- **M1** `src/kernel/proc/security.c:383-390`: the remote SIGKILL sweep runs once and skips members in PROC_STOPPING;
  unlike the console path (`session_overdue` ~1281-1298: re-interrupt and forced phase) a member blocked in a kernel
  call keeps the session CLOSING forever; four such sessions make every SSH login EAGAIN until reboot, and
  `ciuki_spawn.c` does not fall back. Also a CLOSING slot outlives Dropbear's own count (both caps 4): a reconnect
  during the 5 s grace can get EAGAIN with nothing stuck. Give the remote path the console path's escalation, and
  never let a closing slot refuse a new login (Windows: a disconnected session never blocks new logons).
- **M2** contract 5.2 launch records were never built: add them (the console `launch` list, session kind/id per
  process) and a Session column in TASKLIST and Task Manager (Windows' Session Name: Console / RDP-Tcp# style →
  Console / SSH#n).
- **L1** `security.c:146` `security_subject_live` ignores remote members: they keep full rights during the closing
  grace; make them lose rights when their session starts closing, as console members do.
- **L2** race between the sshd's session check and the spawn (`apps/sshd/port/ciuki_spawn.c:134`, `spawn.c:683`):
  ESRCH with no retry fails the channel; retry with a fresh session.
- **L3** `ciuki_spawn.c:147` fallback on EINVAL hides kernel validation refusals by dropping silently to the
  sessionless model; fall back only for "operation unknown" (old kernel) and report every other error to the client.
- **L4** audit: LOGON ending a remote id through op 6 logs `system shut down` (`security.c:678`) — log the real
  reason; refusals of op 20 must be audited; rate-limit the klog lines anyone can trigger through op 19/service 7.
- **L5** `apps/desktop/console_bridge_desktop.c:72`: the fonts request is served before the lock/logon-screen
  check; every bridge request must be refused while the console is locked or at the logon screen.
- **L6** the bridge LAUNCH accepts only registered program names: it must open anything the desktop's own shell
  opens — Start menu shortcuts (.lnk, CiukiOS and Microsoft format), Win32 executables, DOS programs/PIF, documents
  by association — through the same shell-open path as a double-click (the self-test's `shell-open`), so games
  started with `START` over SSH behave exactly as from the desktop. Same-user/ACTIVE-console rule and audit unchanged.
- **L7** "last process exited" fires only after a poll saw a member: a short command leaves the session ACTIVE until
  the connection closes; track membership at spawn.
- Tests for each, plus the gaps the review listed: a member stuck in STOPPING, rights during the grace, SECRET/SEALED
  with a credential carrying a session id, the sshd fallback and race, kernel admission of console-session members
  to service 7. Suites green (tests/host/security, test_sshd, desktop/test_terminal, abi layout). Report
  build/codex/fx-sshfix-report.md.

## Lead decisions on round 1 (2026-11-21 15:10) — round 2

Round 1 is committed (855a7c12d) and merged in wt/beta-img53L (ee9210bcf).
1. 6.9 accepted: `Services` is the session name Windows has used for session 0 since Vista; keep it.
2. 6.10: an administrator's stand-by and hibernate over SSH (SHUTDOWN /H, standby, POWERCFG actions) must work in
   EVERY console state — same user unlocked, locked, another user logged on, nobody logged on — as on Windows, where
   power transitions belong to the system power manager, not to the interactive desktop. Implement the system power
   path: the kernel (or the logon service) broadcasts the suspend to the running console desktop whatever its user
   and lock state (Windows WM_POWERBROADCAST PBT_APMQUERYSUSPEND/PBT_APMSUSPEND; record the Microsoft links), the
   desktop prepares exactly as for its own Stand By (session save, 3D/display leases, audio) without serving any
   other bridge request while locked, the machine suspends, and it resumes to the lock screen when a session exists
   (Windows "prompt for password when computer resumes from standby"), to the logon screen otherwise. The
   same-user unlocked case keeps the bridge path only if it is the same code underneath. Audit every action,
   refusals for non-administrators unchanged. Host tests for each console state.
3. 6.3/TASKLIST without PPID accepted; L3 SSH-level refusal message accepted (no helper process as SYSTEM).
4. Update ssh-admin.md (close 6.9/6.10), run the classification pass for the files you touch, suites green
   (tests/host/security, test_sshd, desktop/test_terminal, test_tasks, abi). Report build/codex/fx-sshfix-report.md.
