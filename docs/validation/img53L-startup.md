# img53L: logon startup snapshot on the native layout

Date: 2026-11-15. Branch `wt/beta-img53L` (layout 1, `image_layout=1`).

## Symptom

On the first layout-1 image the session reaches the desktop, but
`acc-desktop-cd` never sees `startup: snapshot ready entries=N`; the desktop
logs `startup: snapshot failed: 13` (EACCES) at `apps/desktop/startup.c:158`,
right after `[desktop] logon session 1 profile=/CiukiOS/Users/CiukiUser
settings=/CiukiOS/Users/CiukiUser/Settings/desktop.cfg`.

## Cause

`desk_startup_list_folders_at` reads the All Users StartUp folder, the
personal StartUp folder and then opens the personal `Desktop` registry root
with `reg_open_root_at("Desktop", REG_DIRECTORY)`. On CiukiOS that call
redirects to the session's own root beside `desktop.cfg`
(`sdk/libreg/registry.c`, fx-endsave / fx-settings-save) and accepted only a
settings file spelled `/Windows/Profiles/...`. A layout-1 session's
`CIUKI_PROFILE_SETTINGS` is `/CiukiOS/Users/<login>/Settings/desktop.cfg`
(contract folder 29, `config/native-layout-folders.json`), so the library
failed with `EACCES` before any file access. The kernel policy was not
involved: the folders themselves are readable (host test below).

The same refusal also hid the Welcome screen (`desk_welcome_wanted_at`
returns 0 when the root cannot be opened) and broke every other personal
`Desktop` root user on layout 1 (startup selections, desktop preferences
stored there by the session's programs).

## Fix

- `sdk/libreg/registry.c`: `reg_profile_settings_path()` accepts the settings
  file of a committed profile of either layout: `/Windows/Profiles/<x>/...`
  as before, or `/CiukiOS/Users/<login>/...` whose root passes
  `nl_location_native_root` (`src/shared/native_locations.h`, the same shape
  test the registry broker and w32srv use). A shape check only; the kernel
  still authorizes the file.
- Same class (layout-0-only profile prefix checks), fixed:
  - `apps/desktop/desktop.c`: the shortcut worker looked for the personal
    `Settings/Shell Links` records only under `/Windows/Profiles`; on layout 1
    it read the machine folder while `builtin_link.h` writes the profile's.
    It now uses `profile_path_tail` (either layout).
  - `sdk/netsurf/port/trust_store.h`: the per-user trusted roots refused a
    native `USERPROFILE` with `EACCES`.
  - `sdk/netsurf/port/chrome.c`: NetSurf's per-user profile and log folders
    were never selected on a native session; they now follow contract folders
    16 (Roaming) and 19 (user logs).

## Audit (kernel policy and views)

`tests/host/security/native_namespace_test.c` `test_logon_paths` runs the
production resolvers with the native policy table (`native_policy.inc`) and
views: a Standard user, an administrator and Guest read the All Users
StartUp by its native and its layout-0 spelling, Start Menu, Programs,
common Desktop, Favorites, Templates, wallpapers, fonts, icons, sounds,
cursors, locale, assets and machine settings; administrators add to the All
Users StartUp, others get `EACCES` (Windows XP: All Users Start Menu
readable by everyone, writable by administrators); each profile's Desktop,
Start Menu, Programs, StartUp, Recent, SendTo, Favorites, Templates, Settings,
Documents and AppData are readable by the owner, and `Settings/Desktop.reg`
is read and written by its owner and refused to another Standard user; Guest is refused another profile's StartUp. Guest's own native profile is not in this fixture (no committed Guest session).

Remaining `/Windows/Profiles` literals outside the logon path (not changed):
`apps/sshd/shell/paths.c`, `apps/sshd/port/ciuki_auth.c` (SSH home is the
fixed `u<uid>` root), `apps/accounts/allocation_store.inc` `acfr_legacy`
(intentionally layout 0), `apps/systools/sectest_profile.h` (test tool).

## Sources

- Microsoft, "User Profile Structure" (Windows Server 2003 Technical
  Reference): All Users and per-user Start Menu\Programs\Startup.
- Microsoft Learn, CSIDL: `CSIDL_COMMON_STARTUP`, `CSIDL_STARTUP`,
  `CSIDL_COMMON_STARTMENU` (shared, read by all users, administrators write).
- `config/native-layout-folders.json` folders 14, 29, 37 and
  `docs/validation/fx-layout.md` (contract table).
