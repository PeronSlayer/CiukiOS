# fx-settingsdir: "Settings not saved: Is a directory (21)" at end of session

- **Written:** 2026-11-03 20:55 by the lead. Implementer: Codex `gpt-6.1-sol`, effort `high`.
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-settingsdir`, branch `wt/fx-settingsdir` from `wt/beta-img16` (`dbc67398e`).

## Evidence

**The record.** On two real-hardware trials, the desktop showed this error notice three times in all, at the end of the sessions:

```
[desktop] notify icon=error title="Settings not saved' text='Is a directory (21)'
```

The logs are private, read in place, never copied into tracked files:
- `legacy/local/physical/93d20d3f/disk/LOGS/BOOT.LOG`
- `legacy/local/physical/e53ffd38/disk/LOGS/BOOT.LOG`

The fx-hlautorun report (`build/codex/fx-hlautorun-report.md` in the main tree) also notes it as uninvestigated.

**Where the message comes from.** The sites that report it:
- `apps/desktop/desktop.c` line 2372 (`save_error`);
- `apps/desktop/desktop.c` line 2517 (`errno`);
- `apps/control/app.c` line 297.

**Also note the mismatched quotes** in the record (`title="…' text='…'`): the notify record's formatting is wrong too.

## Scope

1. **Find which settings file gets `EISDIR`** at end-session.
   - Candidates: a path that resolves to a directory, such as a profile folder created where a file is expected, or the profile repair of `personal_root_repair` / `master_storage.c`; a rename-over that targets a directory; a missing file name component.
   - Use the BOOT.LOG records around each notice. Add the path and the operation to the record where it is missing.
2. **Fix it.**
   - The settings must save at end-session for every account type (administrator, user, guest).
   - A directory found where the file belongs is repaired following the profile repair rules already in `master_storage.c`, or reported once with the path. Never repeat the notice at every session end.
   - Fix the notify record's quoting.
3. **Audit** every desktop and Control Panel settings writer for the same path class.
4. **Tests** (`nice -n 19`):
   - a host test where the target is a directory, plus each account type at end-session;
   - the desktop, control and storage host suites.

## Rules

Those of `launch-codex.sh`. The report goes to `build/codex/fx-settingsdir-report.md`. The `legacy/local` logs are private: quote only the record lines needed, never whole files.
