# fx-settings-save round 2: the remaining per-user writers under /system

- **Written:** 2026-11-10 14:40 by the lead.
- **Base:** `wt/beta-img34it` at `04dd50828` or later (worktree `../CiukiOS-wt-fx-settings-save-2`).
- **Round 1:** `docs/validation/fx-settings-save.md`, `apps/desktop/personal_dir.h` (single rule for the user's
  settings folder).

## Round-1 follow-ups to close

- **Files, WordPad, Paint:** they still write per-user settings files under `/system/settings`. Move them to
  the personal root through `personal_dir.h`, with migration on first read.
- **Scheduled Tasks:** its state and the **wallpaper cache** are written under `/System` by the session
  desktop. A per-user state belongs in the profile. The wallpaper cache is machine-wide (Windows keeps it
  under the user's profile, `TranscodedWallpaper`). Decide from the Microsoft documentation and record the
  decision. Either way, a standard session must never fail or lose work because of it.
- **Audit again:** list every native program and service that writes under `/system` or `/System` from a user
  session (file:line, what, Windows class) and convert what is per user.

## Tests and limits

- Host tests: a standard session with read-only machine folders, the round trip after logoff and logon, and
  the desktop, security and l10n suites green (run discover with `-t .` so relative imports load).
- No QEMU, no image builds, no commits, no helper agents. Report `build/codex/fx-settings-save-2.md`.
