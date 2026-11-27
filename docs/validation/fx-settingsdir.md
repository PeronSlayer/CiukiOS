# fx-settingsdir: settings file and directory collisions

Directive: `docs/directives/fx-settingsdir.md`. Investigation: 2026-11-03.

The three private hardware records occur just after end-session agreement.
The session-start records identify the profile's `Settings/desktop.cfg` as the
snapshot destination. The notices themselves omit the failing operation and
path. The cause is inferred from the reproduced failure and the existing
`fx-endsave` investigation: the former personal registry layout created
`<profile>/Settings/desktop.cfg/Desktop.reg`. The end-session writer then
renamed `desktop.new` onto the directory `desktop.cfg`.

The base revision already contains the root-cause fix, profile-start repair,
and corrected notification delimiters. Keep those fixes. Extend their failure
coverage: identify the actual failing filesystem operation and path, include
the settings path in directory-error notices, avoid repeating that notice for
the same unresolved path, and preserve existing repair backups.

## Sources and implementation decision

- Linux upstream [`fs/namei.c`](https://github.com/torvalds/linux/blob/master/fs/namei.c),
  `may_delete_dentry`, `may_open` and `vfs_rename`: a directory cannot be
  replaced by a regular file; opening a directory for writing also fails with
  `EISDIR`. This agrees with CiukiOS `src/kernel/fs/vfs.c` and the production
  `cfg_write_at` rename failure reproduced by the existing host regression.
- The Open Group [rename specification](https://pubs.opengroup.org/onlinepubs/9799919799/functions/rename.html)
  was requested, but the research service returned HTTP 403. No new behavior
  is inferred from inaccessible text.
- Microsoft Windows 98 Resource Kit, Chapter 7, *Overview of User Profiles*
  and *How User Profiles Work*, read in place at
  `/home/peronslayer/Desktop/CiukiOS/build/rskt/wrkc07_1.htm` and
  `wrkc07_3.htm`: profiles retain individual settings; logoff saves the latest
  profile. Keep CiukiOS's committed per-account settings paths and the same
  save sequence for administrator, user and guest. This is Windows 98 profile
  behavior; no Windows NT temporary-profile semantics are introduced.

Repair remains specific to the existing profile migration in
`personal_root_repair`. General file writers must report directory collisions
and preserve contents, rather than recursively deleting arbitrary directories.
Unknown profile contents are set aside using the established `.old` convention;
occupied names are skipped with bounded numbered alternatives. Recovery and
settings errors remain ordinary errno results, with no new panic paths.

## Writer audit

Exact searches for `cfg_write_at`, writable `open`/`fopen`, `rename`, and
`reg_open_root_at` in `apps/desktop` and `apps/control` were followed through
their path constructors. No additional use of a settings filename as a
registry directory was found.

| Writer family | File/directory boundary and collision handling |
| --- | --- |
| Desktop snapshot, Control Panel Display/Appearance/input/taskbar/regional/power preferences | `profile.settings` / `profile_settings()` name `desktop.cfg`; the shared writer stages `desktop.new` / `.cpl`. Errors now record the operation and actual failing path. Desktop failures name the destination; repeated unresolved `EISDIR` notices are suppressed until a successful save. An end-session retry does not resubmit an unreadable directory indefinitely. |
| Personal mixer master/source/recording; sounds, startup and AutoPlay registry | The existing fix derives the parent of `CIUKI_PROFILE_SETTINGS`; `Desktop.reg` is beside `desktop.cfg`. Preserve migration through `personal_root_repair`. The discovery-stage profile load already repairs before mixer restoration; preserve that ordering. |
| Profile migration backups | Empty target directories are removed; unknown contents remain in `.old`, `.old.1` through `.old.99`. Existing backups are skipped, including empty directories. Exhaustion returns `EEXIST` with the original directory intact. The profile-start record identifies `operation=profile-repair` and the path. |
| Legacy Users profiles/default copies, shortcut index | `users_io.c` and `shortcut_io.h` name explicit files and use `cfg_write_at`; they receive the same operation/path diagnostics. |
| Wallpaper cache/thumbnails, exported sound schemes, shortcut/customization files | Dedicated cache/scheme/link directories with explicit leaf files. Atomic rename refuses a directory target; cleanup removes only staging files. None treats the snapshot filename as a parent directory. |
| Control Panel window size, hardware profiles, performance, BOOT.CFG, acceleration retry | Fixed machine files (`control.size`, `HWPROF.CFG`, `performance.cfg`, `BOOT.CFG`, acceleration request). Hardware/performance use the shared writer; the other writers return or retain their existing error handling. No profile snapshot path is used as a directory. |
| Internet policy/proxy/history | Explicit Internet preference file; profile proxy/history paths append leaf filenames below `Application Data/NetSurf`. Separate directory lock. Rename/unlink failures preserve directory contents. |
| Setup components/retry state and program/driver installation | File targets append explicit leaves to the target volume/profile; package directory renames are intentional directory operations. Existing regular-file checks and errno results reject misplaced directories. |
| Scheduled task service and first-boot state | Explicit scheduler file and append-only `SETUP.STATE`; no `desktop.cfg` derivation. |

Non-settings file operations (desktop folder renames, rendering helpers, crash
logs, installer fixture executables and audio device opens) do not construct
profile preference locations and are outside the migration.

The notification delimiter fix is already present in `shell_notice_record`:
literal double-quote delimiters use `shell_notice_raw`; only title/text content
is escaped. The existing media-notification regression exercises this emitter.
No replacement quoting implementation is introduced.

## Host verification

Exact commands, results and the source citations are recorded in
`build/codex/fx-settingsdir-report.md` (worktree-local handoff report).
All host suites ran sequentially under `nice -n 19`.

- Filesystem runner: 72 expanded groups, zero failures; production account/file
  enforcement and all 3,220 conversion crash-injection points pass.
- Desktop suite: 37 tests, three payload-dependent checks skipped; all runnable
  tests pass. The final launcher/end-session retest also passes after the final
  startup-notice refinement.
- Control Panel: five of six checks pass. Event-driven jobs complete their
  assertions and then fail at LeakSanitizer shutdown in the sandbox.
- Settings/wallpaper/sound/notification storage: 13 of 14 checks pass. The
  personal-profile test completes 183 assertions, including all account types
  and directory repair/backups, then fails at LeakSanitizer shutdown.
- Leak detection stays enabled in both blocked runners; both require a rerun
  where LeakSanitizer can inspect threads. Their exit status is not green.
- `nm` comparison: the private settings-worker libreg instance has 42 external
  exports, normal libreg has 43; the sets have no duplicate symbol.
- `git diff --check` passes. No public ABI/SDK header changed. No QEMU, OS image
  build, systemd scope, commit/push or development-diary edit was performed.
