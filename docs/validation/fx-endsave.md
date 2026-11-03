# fx-endsave: settings save at log-off (EISDIR), notify record quoting, "Disc ejected" for a quarantined drive

- **Directive:** `docs/directives/fx-endsave.md` (2026-11-03).
- **Evidence:** the beta-img13 trial on real hardware, image `e53ffd38`. The private
  boot log under `legacy/local/` was read in place; nothing is copied from it here
  beyond record shapes.

## A. "Settings not saved: Is a directory (21)" at every log-off

### Root cause

The kernel generates `CIUKI_PROFILE_SETTINGS` for a profile session as a **file**
name: `<profile>/Settings/desktop.cfg` (`src/kernel/proc/spawn.c`, contract
`docs/design/user-security-kernel.md` "generated as profile/Settings/desktop.cfg").
The desktop uses it that way: `desk_logon_profile` makes it `profile.settings`, and
the settings writer (`apps/desktop/settings_io.c` `cfg_write_at`) writes
`<profile>/Settings/desktop.new` and renames it over `desktop.cfg`.

sec-user-05 used the same variable as a **directory** in two places:

1. `apps/desktop/master_storage.c` `personal_settings()` passed it to
   `reg_open_root_at("Desktop", ...)` for the per-user mixer levels;
2. `sdk/libreg/registry.c` redirected every native `Desktop` root opened at
   `REG_DIRECTORY` (sounds, startup policy, AutoPlay) to it on CiukiOS.

`reg_commit` runs `mkdir(r->directory)` and writes `<directory>/Desktop.reg`. The first
volume change of a fresh profile (the trial user changed the volume several times
before logging off) therefore created a **directory** `<profile>/Settings/desktop.cfg`
holding `Desktop.reg`. From then on, every desktop settings save renamed
`desktop.new` over a directory, which POSIX refuses with `EISDIR`, "newpath is an
existing directory, but oldpath is not a directory" ([rename(2)][rename]). The
end-session save (`want_power` → `settings_save`) reported it as the trial's
`notify icon=error title="Settings not saved..." text="Is a directory (21)"`. The next
session would also have failed to read its settings (`cfg_read_at` on a directory).

The host test encoded the mistaken layout: `tests/host/security/identity_preferences_test.c`
created `profile/desktop.cfg` with `mkdir` before setting the variable.

### Decision and fix

- The personal Desktop root is the directory **holding** the settings file:
  `<profile>/Settings/Desktop.reg`. `<profile>/Settings` is the per-profile settings
  folder (beside `Joystick`, `Spool`, `DOS`, `Win32`, `Registry`); its children are
  owned by the profile's user (`src/kernel/fs/security_policy.c`: only `Registry` and
  `Restart` are secret under the anchored `Settings`, and `Desktop.reg` is no hive
  backing name). On FAT the 8.3 aliases `DESKTOP.REG` and `DESKTOP.CFG` do not
  collide.
- `sdk/libreg/registry.c`: new `reg_settings_directory()` derives that directory;
  the CiukiOS `Desktop` redirect uses it (prefix check unchanged).
  `master_storage.c` (which compiles `registry.c` into its private instance) uses
  the same helper.
- **Repair of existing profiles:** `personal_root_repair()` (`master_storage.c`),
  called by `desk_logon_profile` before the settings reader, the mixer restore and
  the settings writer. When `desktop.cfg` is a directory, libreg first recovers the
  stray root (`reg_load` → `reg_recover` completes or rolls back an interrupted
  commit), then `Desktop.reg` moves beside `desktop.cfg` unless one is already
  there, and the emptied directory is removed. A directory that still holds
  anything else is renamed to `desktop.cfg.old`, never deleted. Record:
  `[desktop] profile settings repair path=... result=0`.

### Audit of the path class (settings targets resolving to a directory)

| Consumer | Path | Status |
| --- | --- | --- |
| Desktop settings writer | `profile.settings` (= `CIUKI_PROFILE_SETTINGS`), temp `desktop.new` | file; fixed by the root cause |
| Control Panel writer, Setup persist, retry list | `CIUKI_SETTINGS` (= the same file), temps `.cpl`, `.cp-setup`, `.components` | file; same failure before the fix, fixed by it |
| Wallpaper accessory, NetSurf, Files | `profile_settings()` | file; unchanged |
| Mixer levels (`master_storage.c`) | was the file name used as a directory | **fixed** |
| Native `Desktop` root at `REG_DIRECTORY` (sounds, startup, AutoPlay, any app) | was the file name used as a directory | **fixed** in libreg |
| `Settings/Spool`, `Settings/DOS`, `Settings/Registry`, `Settings/Win32`, `Settings/Joystick` | own subdirectories | no name collision |
| Machine writers (`users_io.c`, `shortcut_io.h`, `wallpaper_io.c`, `libsetup`, Control Panel HW/performance) | fixed machine paths | not derived from the variable |

`CIUKI_PROFILE_SETTINGS` has no other reader (`rg` over `apps`, `sdk`, `src`).

### The notify record's quoting

`shell_notice_record` passed its own delimiters (`" text="` and the closing `"`)
through the escaping that turns a `"` inside a title or text into `'`, so every
record read `title="X' text='Y'`. Patterns anchored on `title="X" ` in
`tests/suites/acc-t23.json` (for example the Display Settings message) could never
match. The delimiters are now copied verbatim; the escaping still applies to the
title and the text. This is the only emitter of `notify`/`message` records.

### Service op 512 action 7 during the end-session

Op 512 (`0x200`, `W32_SERVICE`) action 7 is `W32_SVC_WAIT`
(`src/kernel/include/ciuki/w32_transport.h`), the session w32srv's idle wait for
work with a deadline (`apps/w32srv/main.c` `wait_work`). The trial record started
before the end-session began and ended about 70 ms after the desktop's
`end-session begin`: the end-session request was the work that woke it. The desktop
then recorded `end-session agreed ... win32=committed` and `power win32 end-session
ended after 48 ms`, so this wait did not delay the end-session. It is flagged slow
because `w32_latency_slow` charges the time the task was runnable but not running
(elapsed 3379 ms, blocked 2725 ms): `w32_changed_wake()` wakes every waiter with
`kwait_wake_all`, and the waiter re-checks `service_work_ready`. The trial has 23
such records, mostly with a game running. **Not a CiukiOS end-session defect; not
changed here.** Waking only waiters whose predicate is true (`kwait_wake_ready`)
would evaluate every Win32 wait predicate with interrupts off, which needs its own
review.

## B. "Disc ejected" for a quarantined CD-ROM drive

### Root cause

An ATA `failure()` (for example the trial's TEST UNIT READY timeout) stops the
channel and sets `block.quarantined` on its devices. `MEDIA_GET_STATE` then drops the
drive's bit from `removable_mask` exactly as for an eject (`media_dev.c`), and the
desktop named every optical removal "Disc ejected".

### Wording

Windows reports a device that has stopped working with `ERROR_GEN_FAILURE` (31),
"A device attached to the system is not functioning."; a drive with no ready
medium is `ERROR_NOT_READY` (21), "The device is not ready." ([System Error Codes
0-499][errors]). A quarantined drive has stopped working and stays that way for the
boot (nothing clears an ATA quarantine), so the balloon reads
`D: Drive error. A device attached to the system is not functioning.` with the
warning icon. A real eject keeps `D: Disc ejected` (information icon).

### Fix

- ABI: `struct ciuki_media_cd_state` gains `fault` and `letter` in what were
  `reserved[0..1]` (size 48 unchanged; `tests/host/abi_layout_test.c` rows added).
  `fault` is the drive's `block.quarantined`; `letter` is the letter the binding
  owns from its first service pass (`optical_binding.drive`, fx-emptydrive), mounted
  or not, else 26. The mounted `drive` field keeps its meaning.
- Kernel: `src/kernel/drivers/media_cd.c` `cd_state` fills them.
- Desktop: `media_poll` computes `sh.media_fault` (`desk_media_fault_mask`) from the
  CD states of the same snapshot, which the worker reads after the media state,
  before `desk_shell_media_update`; the removal of a faulted letter is a drive error.
- **Residual:** a quarantined USB stick still reads "Removed without safe removal":
  `ciuki_media_state` has no free field, and `ciuki_media_volume.flags != 0` means
  "mounted" to Files, the file dialogs and the hardware report, so a fault flag
  there would mislead them. Naming it needs a media-state ABI revision.

## Tests (host, `nice -n 19`)

- `tests/host/security/identity_preferences_test.c` (via `test_identity_facades`):
  the kernel layout `<profile>/Settings/desktop.cfg`; after mixer saves
  `Desktop.reg` is in `Settings` and `desktop.cfg` is no directory, and `cfg_write_at`
  replaces it twice. A profile with the sec-user-05 layout fails with `EISDIR` (the
  trial's error), is repaired, saves, and keeps its levels; a stray directory with
  other content is set aside. With the old derivation the test fails at
  `exists(folder, "Desktop.reg")`.
- `tests/host/desktop/media_notification_test.c`: a faulted drive's removal shows
  the drive error with the warning icon and its record is
  `notify icon=warning title="Removable media" text="D: Drive error. ..."` with no
  `'`; the next disc's real eject shows `D: Disc ejected`. Fails on the old
  `shell.c`. Goldens unchanged.
- `tests/host/atapi_test.inc`: `fault`/`letter` for a healthy, a lettered and a
  quarantined drive.

[rename]: https://man7.org/linux/man-pages/man2/rename.2.html
[errors]: https://learn.microsoft.com/en-us/windows/win32/debug/system-error-codes--0-499-
