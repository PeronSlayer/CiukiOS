# fx-endsave: "Settings not saved: Is a directory (21)" at every log-off, and "Disc ejected" for a quarantined drive

- **Written:** 2026-11-03 01:25 by the lead. Implementer: `fx-implementer` (Claude Opus), because Codex is out of usage until 4 November.
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-endsave`, branch `wt/fx-endsave` from `wt/beta-img14` (`791a16feb`).

## Evidence

**Trial.** The trial ran on real hardware with beta-img13: hardware image `e53ffd38`. The private log is read in place: `legacy/local/physical/e53ffd38/disk/LOGS/BOOT.LOG`. Use `/usr/bin/grep -a`.

**A. The settings save fails at log-off.** At both end-sessions of the trial (about lines 13940–13957 and 14020–14031), right after `[console] [desktop] end-session agreed … win32=committed` and the "Shutting down..." window, the desktop shows:
```
[desktop] notify icon=error title="Settings not saved' text='Is a directory (21)'
```
- The desktop's end-session settings save opens or renames a path that is a directory (EISDIR).
- The notify record also mixes `"` and `'` quotes, so its format string is wrong.
- Before the first one, `[win32] syscall-slow pid=6 … name=Service op=512 action=7 ms=3379 wait=server` delayed the end-session by 3.4 s.

**B. The desktop says "Disc ejected" for a quarantined drive.** fx-hlautorun (`build/codex/fx-hlautorun-report.md`, "Left for your decision") notes this: the message appears when the drive is quarantined, not ejected.

## Scope

1. **A.**
   - Find which settings file the end-session save writes and why its target or temporary path resolves to a directory. Look at the profile layout and any `rename()` over an existing directory with the same name.
   - Fix it, so that log-off saves the settings without an error.
   - Audit every desktop and app settings writer for the same path class.
   - Fix the notify record's quoting.
   - Find what Service op 512 action 7 waits 3.4 s for during end-session. Fix it if it is a CiukiOS defect.
2. **B.** Name the real state ("Drive not ready" or "Drive error", following the Windows 98 wording) instead of "Disc ejected" when the optical drive is quarantined or reports an error. Keep "Disc ejected" for a real eject.
3. **Tests** (`nice -n 19`):
   - desktop host tests reproducing A (a profile where the target name exists as a directory) and B;
   - the desktop, win32 and security suites;
   - `scripts/test/host_kernel_tests.sh`, if kernel files change.

## Rules

Those of the `fx-implementer` agent. The report goes to `build/codex/fx-endsave-report.md`.
