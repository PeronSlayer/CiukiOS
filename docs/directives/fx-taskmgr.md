# fx-taskmgr: Task Manager does not open on the hardware

- **Lead:** Claude.
- **Implementer:** Codex gpt-6.1-sol.
- **Date:** 2026-11-13 16:40.
- **Base:** wt/beta-img44, the build installed on the owner's trial machine as one update (identity 2d552371).
- **Evidence:** the live netlog of the owner's session on that build, `/home/peronslayer/Desktop/CiukiOS/build/lead-scratch/reports/q3lease-boot6.log`. It is private: read it in place and never copy it into tracked files.
- **Rules:**
  - follow AGENTS.md (driver method, research first, sources in docs/validation/fx-taskmgr.md);
  - add host tests that fail on the old code;
  - no commit, no QEMU, no image builds;
  - report in build/codex/fx-taskmgr.md, including what the lead must check on the hardware.
- **Deadline:** 18:30 CET.

## Problem

The owner reports, in Italian: "Task manager does not work".

In the log, the program `tasks` was launched three times:
- **pid 36** (line ~22547): `[deskui] startup ... total_us=13000`, then no `[desktop] window` or first-frame record. No window ever appears.
- **pid 37** (line 22588): `tasks: desktop connection failed: Broken pipe`.
- **pid 38** (line 22786): starts like pid 36 and again shows no window.

## Task

1. Find why Task Manager never creates or shows its window on this build. Check `apps/desktop` tasks, the deskui client and the desktop protocol. Also check the fx-themes, fx-deskicons and fx-userr7 changes merged into img44: a protocol or style change could make the window be refused, or leave the client waiting.
2. Find why a second launch gets EPIPE: is it single-instance handling, or the first instance hanging?
3. Fix it so that Task Manager opens, lists and ends tasks, and that a second launch focuses the existing window, as Windows' Ctrl+Alt+Del Task Manager does.
4. Add host tests through the desktop harness.
